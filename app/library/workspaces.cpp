#include "workspaces.h"
#include <QPainter>
#include <memory>
#include <QUrl>
#include <cstdlib>
#include "app.h"
#include "grade.h"
#include "graph.h"

QVariantMap toVariant(const Settings& s) {
    QVariantMap m;
    for (const auto& [k, v] : s.numbers()) m.insert(QString::fromStdString(k), v);
    for (const auto& [k, v] : s.texts()) m.insert(QString::fromStdString(k), QString::fromStdString(v));
    return m;
}

Settings fromVariant(const QVariantMap& m) {
    std::map<std::string, double> numbers;
    std::map<std::string, std::string> texts;
    for (auto it = m.begin(); it != m.end(); ++it) {
        if (it.value().typeId() == QMetaType::QString) texts[it.key().toStdString()] = it.value().toString().toStdString();
        else numbers[it.key().toStdString()] = it.value().toDouble();
    }
    return Settings(numbers, texts);
}

std::filesystem::path localPath(const QString& pathOrUrl) {
    const QUrl url(pathOrUrl);
    return (url.isLocalFile() ? url.toLocalFile() : pathOrUrl).toStdString();
}

static std::vector<Stock> stocks() { return appStocks(); }  // the registry GradeModel indexes

void ThumbItem::paint(QPainter* p) {
    if (image_.isNull()) return;
    const QSizeF s = QSizeF(image_.size()).scaled(size(), Qt::KeepAspectRatio);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    p->drawImage(QRectF(QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), s), image_);
}

// ---- Library (1.0 library.Library) ----

LibraryModel::LibraryModel(QObject* parent) : QAbstractListModel(parent), lib_(Library::defaultHome()) { refresh(); }

LibraryModel::~LibraryModel() {
    stop_ = true;
    if (worker_) worker_->wait();
}

QHash<int, QByteArray> LibraryModel::roleNames() const {
    return {{PathRole, "path"}, {NameRole, "name"}, {KindRole, "kind"}, {InfoRole, "info"},
            {ThumbRole, "thumb"}, {MissingRole, "missing"}, {MediaRole, "media"}};
}

QVariant LibraryModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= rowCount()) return {};
    const LibraryItem& r = items_[size_t(index.row())];
    std::error_code ignored;
    switch (role) {
    case PathRole: return QString::fromStdString(r.path);
    case NameRole: return QString::fromStdString(r.name);
    case KindRole: return QString::fromStdString(r.kind);
    case InfoRole: {  // 1.0 Library.refresh
        if (r.missing) return QStringLiteral("MISSING");
        if (r.kind == "project") return QStringLiteral("Project");
        QString s = r.width && r.height ? QStringLiteral("%1 × %2").arg(*r.width).arg(*r.height) : QStringLiteral("—");
        if (r.duration.value_or(0)) s += QStringLiteral("  %1 s").arg(*r.duration, 0, 'f', 1);
        return s;
    }
    case ThumbRole: return r.thumb && std::filesystem::is_regular_file(*r.thumb, ignored)
                               ? QUrl::fromLocalFile(QString::fromStdString(*r.thumb)) : QUrl();
    case MissingRole: return r.missing;
    case MediaRole: return QString::fromStdString(r.media.value_or(""));
    }
    return {};
}

void LibraryModel::setQuery(const QString& q) {
    if (q == query_) return;
    query_ = q;
    emit queryChanged();
    refresh();
}

void LibraryModel::setFolder(const QString& f) {
    if (f == folder_) return;
    folder_ = f;
    emit folderChanged();
    refresh();
}

QStringList LibraryModel::folders() const {
    QStringList out;
    try {
        for (const auto& f : lib_.folders()) out << QString::fromStdString(f);
    } catch (const std::exception&) {  // a broken library.json: Import/Rescan report it (1.0 reads it only there)
    }
    return out;
}

void LibraryModel::setNote(const QString& n) {
    note_ = n;
    emit noteChanged();
}

void LibraryModel::refresh() {
    beginResetModel();
    try {
        items_ = lib_.search(query_.toStdString());
    } catch (const std::exception& e) {
        items_.clear();
        setNote(QString::fromUtf8(e.what()));
    }
    if (!folder_.isEmpty()) {
        const std::string prefix = (folder_ + '/').toStdString();
        std::erase_if(items_, [&](const LibraryItem& r) { return !r.path.starts_with(prefix); });
    }
    endResetModel();
}

void LibraryModel::importPath(const QString& pathOrUrl) {
    try {
        lib_.add(localPath(pathOrUrl));
    } catch (const std::exception& e) {
        return emit warning(QString::fromUtf8(e.what()));
    }
    emit foldersChanged();
    rescan();
}

void LibraryModel::rescan() {
    if (worker_) {  // 1.0: one scan at a time, one more queued
        again_ = true;
        return;
    }
    setNote(QStringLiteral("Scanning…"));
    worker_ = QThread::create([this] {
        std::vector<std::string> errors;
        try {
            errors = lib_.scan([this] { return stop_.load(); });
        } catch (const std::exception& e) {
            errors = {e.what()};
        }
        if (!stop_) QMetaObject::invokeMethod(this, [this, errors] { finishScan(errors); }, Qt::QueuedConnection);
    });
    worker_->start();
    emit busyChanged();
}

void LibraryModel::finishScan(const std::vector<std::string>& errors) {
    worker_->wait();
    delete worker_;
    worker_ = nullptr;
    refresh();
    setNote(errors.empty() ? QStringLiteral("%1 items").arg(rowCount())
                           : QStringLiteral("%1 files could not be read").arg(errors.size()));
    emit busyChanged();
    emit scanned();
    if (again_) {
        again_ = false;
        rescan();
    }
}

void LibraryModel::open(int row) {
    if (row < 0 || row >= rowCount()) return;
    const LibraryItem& r = items_[size_t(row)];
    if (r.missing) return emit relinkNeeded(row, QString::fromStdString(std::filesystem::path(r.kind == "project" ? r.media.value_or(r.path) : r.path).filename().string()));
    emit openMedia(QString::fromStdString(r.path));
}

bool LibraryModel::relink(int row, const QString& pathOrUrl) {
    if (row < 0 || row >= rowCount() || !items_[size_t(row)].missing) {
        setNote(QStringLiteral("Select a missing item to relink"));
        return false;
    }
    const LibraryItem& r = items_[size_t(row)];
    try {
        const int n = lib_.relink(r.kind == "project" ? r.media.value_or(r.path) : r.path, localPath(pathOrUrl));
        setNote(QStringLiteral("Relinked %1 project(s)").arg(n));
    } catch (const std::exception& e) {
        emit warning(QString::fromUtf8(e.what()));
        return false;
    }
    rescan();
    return true;
}

// ---- Recipes (1.0 recipe_dialog.RecipeBrowser) ----

RecipeModel::RecipeModel(QObject* parent) : QAbstractListModel(parent), stocks_(appStocks()) {
    for (const QString& m : modules())
        if (m != "Tube") saveModules_ << m;  // 1.0: every module checked but Tube
    reload();
}

RecipeModel::~RecipeModel() {
    if (worker_) {
        worker_->requestInterruption();
        worker_->wait();
    }
}

QHash<int, QByteArray> RecipeModel::roleNames() const {
    return {{NameRole, "name"}, {LabelRole, "label"}, {ProblemsRole, "problems"},
            {InfoRole, "info"}, {TipRole, "tip"}, {ThumbRole, "thumb"}};
}

static QStringList qlist(const std::vector<std::string>& v) {
    QStringList out;
    for (const auto& s : v) out << QString::fromStdString(s);
    return out;
}

QVariant RecipeModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= rowCount()) return {};
    const Row& row = rows_[size_t(index.row())];
    const QString name = QString::fromStdString(row.recipe.name);
    struct { const Recipe& recipe; std::vector<std::string> problems; } r{
        row.recipe, row.problems.empty() && !row.error.empty() ? std::vector{row.error} : row.problems};
    switch (role) {
    case NameRole: return name;
    case LabelRole: return r.problems.empty() ? name : name + " ⚠ " + QString::fromStdString(r.problems[0]);
    case ProblemsRole: return qlist(r.problems);
    case InfoRole: {  // RecipeBrowser.select
        QStringList mods;
        for (const auto& [m, keys] : r.recipe.modules) mods << QString::fromStdString(m);
        QString s = name + "   ·   " + mods.join(", ");
        if (!r.problems.empty()) s += "\nNeeds: " + qlist(r.problems).join("; ");
        return s;
    }
    case TipRole: return r.problems.empty() ? QString::fromStdString(r.recipe.path.string()) : qlist(r.problems).join('\n');
    case ThumbRole: return row.thumb;
    }
    return {};
}

void RecipeModel::setGrade(const QVariantMap& g) {
    const Settings s = fromVariant(g);
    if (s.numbers() == grade_.numbers() && s.texts() == grade_.texts()) return;
    grade_ = s;
    emit gradeChanged();
    render();
}

void RecipeModel::setPreserve(bool p) {
    if (p == preserve_) return;
    preserve_ = p;
    emit preserveChanged();
    render();
}

void RecipeModel::setImage(const QImage& i) {
    image_ = i;
    emit imageChanged();
    render();
}

QStringList RecipeModel::modules() const {
    QStringList out;
    for (const auto& [m, keys] : recipeModules()) out << QString::fromStdString(m);
    return out;
}

void RecipeModel::setSaveModules(const QStringList& m) {
    saveModules_ = m;
    emit saveModulesChanged();
}

void RecipeModel::reload() {
    beginResetModel();
    rows_.clear();
    try {
        for (Recipe& r : availableRecipes()) rows_.push_back({r, recipeProblems(r, stocks_), {}, {}});
    } catch (const std::exception& e) {
        emit warning(QString::fromUtf8(e.what()));
    }
    endResetModel();
    render();
}

// RecipeBrowser.populate: each recipe applied to the current grade over a 240 x 180 thumbnail of
// the media (the chart when none), off the UI thread. A recipe that fails to apply shows the plain
// thumbnail and its error as a problem.
void RecipeModel::render() {
    if (worker_) {
        again_ = true;
        return;
    }
    std::vector<Recipe> recipes;
    for (const Row& r : rows_) recipes.push_back(r.recipe);
    QImage src = image_.isNull() ? QImage(QString::fromStdString(shareDir() + "/Test_chart.png")) : image_;
    src = src.scaled(240, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    auto results = std::make_shared<std::vector<std::pair<QImage, std::string>>>();
    worker_ = QThread::create([recipes, src, grade = grade_, preserve = preserve_, stocks = stocks_, results] {
        const Graph graph;  // Tiny thumbnails must never queue behind the interactive GPU preview.
        const Image in = fromQImage(src);
        for (const Recipe& r : recipes) {
            if (QThread::currentThread()->isInterruptionRequested()) return;
            try {
                results->emplace_back(toQImage(graph.run(in, withStock(applyRecipe(grade, r, stocks, preserve), stocks), {})), "");
            } catch (const std::exception& e) {
                results->emplace_back(src, e.what());
            }
        }
    });
    // Receive completed thumbnails without joining a live thread in the GUI event loop.
    worker_->setParent(this);
    connect(worker_, &QThread::finished, this, [this, results] {
        worker_->deleteLater();
        worker_ = nullptr;
        if (again_) {
            again_ = false;
            return render();
        }
        if (results->size() == rows_.size() && !rows_.empty()) {
            for (size_t i = 0; i < rows_.size(); ++i) {
                rows_[i].thumb = (*results)[i].first;
                rows_[i].error = (*results)[i].second;
            }
            emit dataChanged(index(0), index(rowCount() - 1));
        }
        emit renderingChanged();
    }, Qt::QueuedConnection);
    worker_->start();
    emit renderingChanged();
}

bool RecipeModel::apply(int row) {
    if (row < 0 || row >= rowCount()) return false;
    try {
        grade_ = applyRecipe(grade_, rows_[size_t(row)].recipe, stocks_, preserve_);
    } catch (const std::exception& e) {
        emit warning(QString::fromUtf8(e.what()));
        return false;
    }
    emit gradeChanged();
    emit applied();
    render();
    return true;
}

QString RecipeModel::save(const QString& name, bool replace) {
    const std::string n = name.trimmed().toStdString();
    if (n.empty()) return QStringLiteral("Recipe name");
    std::vector<std::string> mods;
    for (const QString& m : saveModules_) mods.push_back(m.toStdString());
    try {
        saveRecipe(captureRecipe(grade_, n, mods, stocks_), replace);
    } catch (const std::filesystem::filesystem_error& e) {
        if (e.code() == std::errc::file_exists) return QStringLiteral("exists");
        return QString::fromUtf8(e.what());
    } catch (const std::exception& e) {
        return *e.what() ? QString::fromUtf8(e.what()) : QStringLiteral("Could not save recipe");
    }
    reload();
    return {};
}

// ---- Export queue ----

ExportQueue::~ExportQueue() {
    cancel_ = true;
    if (worker_) worker_->wait();
}

QHash<int, QByteArray> ExportQueue::roleNames() const {
    return {{NameRole, "name"}, {TargetRole, "target"}, {StateRole, "state"}, {StatusRole, "status"}, {ProgressRole, "progress"}};
}

QVariant ExportQueue::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= rowCount()) return {};
    const Entry& e = jobs_[size_t(index.row())];
    switch (role) {
    case NameRole: return QString::fromStdString(e.job.target.filename().string());
    case TargetRole: return QString::fromStdString(e.job.target.string());
    case StateRole: return int(e.state);
    case StatusRole: return e.status;
    case ProgressRole: return e.progress;
    }
    return {};
}

bool ExportQueue::pending(const fs::path& target) const {
    return std::ranges::any_of(jobs_, [&](const Entry& e) { return e.job.target == target && e.state <= Running; });
}

void ExportQueue::changed(int row) { emit dataChanged(index(row), index(row)); }

void ExportQueue::add(ExportJob job) {
    beginInsertRows({}, rowCount(), rowCount());
    jobs_.push_back({std::move(job), Queued, 0, QStringLiteral("Queued")});
    endInsertRows();
    next();
}

void ExportQueue::cancel(int row) {
    if (row < 0 || row >= rowCount()) return;
    Entry& e = jobs_[size_t(row)];
    if (e.state == Queued) {
        e.state = Cancelled;
        e.status = QStringLiteral("Export cancelled");
        changed(row);
    } else if (e.state == Running) {
        cancel_ = true;  // main.Desk.abort
    }
}

// main.Writer: one export at a time, in queue order.
void ExportQueue::next() {
    if (worker_) return;
    const auto it = std::ranges::find(jobs_, Queued, &Entry::state);
    if (it == jobs_.end()) return;
    const int row = int(it - jobs_.begin());
    it->state = Running;
    it->status = QStringLiteral("Rendering…");
    changed(row);
    cancel_ = false;
    worker_ = QThread::create([this, row, job = it->job] {
        ExportResult r;
        QString error;
        try {
            r = exportMedia(job, [this, row](int p) {
                QMetaObject::invokeMethod(this, [this, row, p] {
                    jobs_[size_t(row)].progress = p;
                    jobs_[size_t(row)].status = QStringLiteral("Export   /   %1%").arg(p);
                    changed(row);
                }, Qt::QueuedConnection);
            }, [this] { return cancel_.load(); });
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, row, r, error] { finish(row, r, error); }, Qt::QueuedConnection);
    });
    worker_->start();
    emit runningChanged();
}

// main.Desk.done
void ExportQueue::finish(int row, const ExportResult& r, const QString& error) {
    worker_->wait();
    delete worker_;
    worker_ = nullptr;
    Entry& e = jobs_[size_t(row)];
    if (!error.isEmpty()) {
        e.state = Failed;
        e.status = "Export failed   /   " + error;
    } else if (!r.output) {
        e.state = Cancelled;
        e.status = QStringLiteral("Export cancelled");
    } else {
        e.state = Done;
        e.progress = 100;
        e.status = "Saved  /  " + QString::fromStdString(r.output->filename().string());
        if (!r.encoder.empty()) e.status += "  /  " + QString::fromStdString(r.encoder);
    }
    changed(row);
    emit finished(row);
    emit runningChanged();
    next();
}

// ---- Deliver (1.0 main.Desk.export, vcodec.dialog) ----

DeliverModel::DeliverModel(QObject* parent) : QObject(parent), queue_(this) {
    const char* env = std::getenv("LUMEN_ENCODER");  // main.Desk: the encoder box starts at LUMEN_ENCODER
    codec_ = env && *env ? QString::fromUtf8(env) : QStringLiteral("auto");
}

DeliverModel::~DeliverModel() {
    if (prober_) prober_->wait();
}

void DeliverModel::setSource(const QString& pathOrUrl) {
    source_ = pathOrUrl;
    sourceError_.clear();
    info_ = {};
    available_.clear();
    if (!source_.isEmpty()) {
        try {
            info_ = ::probe(localPath(source_));
        } catch (const std::exception& e) {
            info_ = {};
            sourceError_ = QString::fromUtf8(e.what());
        }
    }
    start_ = 0;
    end_ = info_.duration;
    format_ = 0;
    audio_ = true;  // vcodec.dialog: the box starts at has_audio for every export
    emit sourceChanged();
    emit audioChanged();
    emit rangeChanged();
    emit formatChanged();
    emit codecsChanged();
    emit summaryChanged();
    if (!source_.isEmpty() && sourceError_.isEmpty() && !info_.still) probe();
}

QString DeliverModel::sourceInfo() const {
    if (source_.isEmpty()) return QStringLiteral("Open media first");
    if (!sourceError_.isEmpty()) return sourceError_;
    QString s = QStringLiteral("%1 × %2").arg(info_.width).arg(info_.height);
    if (!info_.still)
        s += QStringLiteral("   ·   %1 fps   ·   %2 s").arg(info_.fps.value(), 0, 'g', 4).arg(info_.duration, 0, 'f', 2);
    return s;
}

// main.Desk.export kinds: stills.PHOTO for a still, else MP4/MOV and stills.SEQUENCE.
std::vector<DeliverModel::Format> DeliverModel::formatList() const {
    std::vector<Format> out;
    if (source_.isEmpty() || !sourceError_.isEmpty()) return out;
    if (info_.still) {
        for (const StillFormat& f : stillFormats)
            if (stillAvailable(f.ext)) out.push_back({f.ext, f.label, false});
        return out;
    }
    out.push_back({".mp4", "MP4", true});
    out.push_back({".mov", "MOV", true});
    for (const char* ext : sequenceExtensions)
        for (const StillFormat& f : stillFormats)
            if (std::string(f.ext) == ext && stillAvailable(ext)) out.push_back({ext, QString(f.label) + " sequence", false});
    return out;
}

QVariantList DeliverModel::formats() const {
    QVariantList out;
    for (const Format& f : formatList())
        out << QVariantMap{{"ext", QString::fromStdString(f.ext)}, {"label", f.label}, {"movie", f.movie}};
    return out;
}

void DeliverModel::setFormat(int f) {
    format_ = f;
    // Pick the codec before notifying so the Codec box binds to the key that will be used.
    const QVariantList list = codecs();
    if (!list.isEmpty() && !std::ranges::any_of(list, [&](const QVariant& c) { return c.toMap()["key"] == codec_; }))
        codec_ = list[0].toMap()["key"].toString();
    emit formatChanged();
    emit codecsChanged();
    emit summaryChanged();
}

bool DeliverModel::movie() const {
    const auto list = formatList();
    return format_ >= 0 && format_ < int(list.size()) && list[size_t(format_)].movie;
}

// vcodec.available, run once per source off the UI thread: it test-encodes a frame per encoder.
void DeliverModel::probe() {
    const uint64_t generation = ++probeGeneration_;
    if (prober_) {
        prober_->wait();  // ponytail: a source change waits out a running probe (a few seconds at most)
        delete prober_;
        prober_ = nullptr;
    }
    prober_ = QThread::create([this, generation, w = info_.width, h = info_.height, fps = info_.fps] {
        std::vector<std::string> keys;
        try {
            keys = availableCodecs(w, h, fps);
        } catch (const std::exception&) {
        }
        QMetaObject::invokeMethod(this, [this, generation, keys] {
            if (generation != probeGeneration_) return;
            prober_->wait();
            delete prober_;
            prober_ = nullptr;
            available_ = keys;
            emit probingChanged();
            setFormat(format_);  // picks a probed codec for the container
        }, Qt::QueuedConnection);
    });
    prober_->start();
    emit probingChanged();
}

QVariantList DeliverModel::codecs() const {
    QVariantList out;
    if (!movie()) return out;
    const std::string container = formatList()[size_t(format_)].ext.substr(1);
    for (const Codec& c : ::codecs())
        if (container == c.container && std::ranges::find(available_, c.key) != available_.end())
            out << QVariantMap{{"key", c.key}, {"label", c.label}, {"container", c.container}};
    return out;
}

void DeliverModel::setCodec(const QString& c) {
    codec_ = c;
    emit codecsChanged();
    emit summaryChanged();
}

void DeliverModel::setAudio(bool a) {
    audio_ = a;
    emit audioChanged();
    emit summaryChanged();
}

QString DeliverModel::summary() const {
    const auto list = formatList();
    if (format_ < 0 || format_ >= int(list.size())) return {};
    const Format& f = list[size_t(format_)];
    if (f.movie) {
        if (probing()) return QStringLiteral("Testing encoders…");
        if (codecs().isEmpty()) return QStringLiteral("No working video encoder was found. Check FFmpeg.");
        return QString::fromStdString(describeExport(codec_.toStdString(), info_.width, info_.height, info_.fps, info_.audio, audio()));
    }
    // Stills and sequences: what stills.write stores.
    const bool deep = std::ranges::any_of(stillFormats, [&](const StillFormat& s) { return s.deep && f.ext == s.ext; });
    QStringList lines = {QStringLiteral("Format  ") + f.label,
                         f.ext == ".exr" ? QStringLiteral("Bit depth  16-bit half float, scene-linear Rec.709")
                         : deep          ? QStringLiteral("Bit depth  16-bit (float render)")
                                         : QStringLiteral("Bit depth  8-bit")};
    if (!info_.still)
        lines << QStringLiteral("Frame rate  %1 fps").arg(info_.fps.value(), 0, 'f', 3) << QStringLiteral("Audio  None (image sequence)");
    return lines.join('\n');
}

QString DeliverModel::enqueue(const QString& pathOrUrl) {
    if (source_.isEmpty() || !sourceError_.isEmpty()) return QStringLiteral("Open media first");
    if (!info_.still && start_ >= end_) return QStringLiteral("Out must follow In");
    const auto list = formatList();
    if (format_ < 0 || format_ >= int(list.size())) return QStringLiteral("Choose a format");
    fs::path target = localPath(pathOrUrl);
    if (target.empty()) return QStringLiteral("Choose a new file");
    // 1.0: a typed extension among the offered kinds picks that kind; otherwise the selected one's is added.
    const auto typed = std::ranges::find(list, normalExtension(target), &Format::ext);
    if (typed == list.end()) target += list[size_t(format_)].ext;
    const Format& f = typed == list.end() ? list[size_t(format_)] : *typed;
    ExportJob job;
    if (f.movie) {
        if (codecs().isEmpty()) return QStringLiteral("No working video encoder was found. Check FFmpeg.");
        for (const Codec& c : ::codecs())
            if (codec_ == c.key) target.replace_extension(std::string(".") + c.container);
        job.codec = codec_.toStdString();
        job.audio = audio();
    }
    const fs::path out = f.movie || info_.still ? target : fs::path(target).replace_extension();  // a sequence's folder
    if (fs::exists(out) || queue_.pending(target)) return QStringLiteral("Choose a new output name");
    if (auto* g = qobject_cast<GradeModel*>(edit_)) grade_ = g->settings(), keyframes_ = g->keyframes();
    job.source = localPath(source_);
    job.target = target;
    job.grade = withStock(grade_, stocks());
    job.keyframes = keyframes_;
    job.start = info_.still ? 0 : start_;
    if (!info_.still) job.end = end_;
    queue_.add(std::move(job));
    return {};
}
