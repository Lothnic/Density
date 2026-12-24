#include "workspaces.h"
#include <QPainter>
#include <QSettings>
#include <memory>
#include <QRegularExpression>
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
    const QSizeF s = QSizeF(image_.size()).scaled(size(), Qt::KeepAspectRatioByExpanding);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    p->setClipRect(boundingRect());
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
void RecipeModel::setActive(bool on) {
    if (on == active_) return;
    active_ = on;
    emit activeChanged();
    if (on && stale_) render();
}

void RecipeModel::render() {
    stale_ = !active_;
    if (!active_) return;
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
        const Rgb8 in = bytesOf(src);
        std::vector<std::pair<QImage, std::string>> made(recipes.size());
        const QThread* self = QThread::currentThread();
#pragma omp parallel for schedule(dynamic)
        for (size_t i = 0; i < recipes.size(); ++i) {
            if (self->isInterruptionRequested()) continue;
            try {
                made[i] = {toQImage(graph.run8(in, withStock(applyRecipe(grade, recipes[i], stocks, preserve), stocks), {})), ""};
            } catch (const std::exception& e) {
                made[i] = {src, e.what()};
            }
        }
        if (!self->isInterruptionRequested()) *results = std::move(made);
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

// ---- Films ----

FilmModel::FilmModel(QObject* parent) : QAbstractListModel(parent) {
    const QSettings saved;
    starred_ = saved.value("films/starred").toStringList();
    recent_ = saved.value("films/recent").toStringList();
    timer_.setSingleShot(true);
    timer_.setInterval(100);
    connect(&timer_, &QTimer::timeout, this, &FilmModel::render);
    list();
}

FilmModel::~FilmModel() {
    cancel_ = true;
    if (worker_) worker_->wait();
}

QHash<int, QByteArray> FilmModel::roleNames() const {
    return {{NameRole, "name"}, {NoteRole, "note"}, {InfoRole, "info"},
            {StarredRole, "starred"}, {CurrentRole, "current"}, {ThumbRole, "thumb"}};
}

// "Color Negative · portrait" -> colour. User profiles carry "Positive" or "Monochrome".
static QString filmKind(const Stock& s) {
    const QString c = QString::fromStdString(s.category).toLower();
    return s.bw || c.contains("monochrome") ? "mono" : c.contains("reversal") || c.contains("positive") ? "slide" : "colour";
}

QVariant FilmModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= rowCount()) return {};
    const int film = rows_[size_t(index.row())];
    if (role == CurrentRole) return edit_ && edit_->value("Stock") == film;
    if (role == ThumbRole) {
        const auto it = thumbs_.find(film);
        return it == thumbs_.end() ? QImage() : it->second.image;
    }
    if (!film) {
        if (role == NameRole) return QStringLiteral("No film");
        if (role == NoteRole) return QStringLiteral("Your edit alone");
        if (role == InfoRole) return QStringLiteral("Your photo and edit without a film");
        return false;
    }
    const Stock& s = appStocks()[size_t(film) - 1];
    const QString category = QString::fromStdString(s.category);
    switch (role) {
    case NameRole: return QString::fromStdString(s.name);
    case NoteRole: {  // the character after the kind: "portrait" -> "Portrait"
        const QString note = category.section(QStringLiteral(" · "), 1);
        return note.left(1).toUpper() + note.mid(1);
    }
    case InfoRole: return QStringLiteral("%1\n%2\nISO %3").arg(QString::fromStdString(s.name), category).arg(s.iso);
    case StarredRole: return starred_.contains(QString::fromStdString(s.key));
    }
    return {};
}

void FilmModel::list() {
    const auto& stocks = appStocks();
    known_ = stocks.size();
    std::vector<int> rows;
    const auto words = query_.simplified().toLower().split(' ', Qt::SkipEmptyParts);
    if (words.isEmpty() && filter_.isEmpty()) rows.push_back(0);
    for (size_t i = 0; i < stocks.size(); ++i) {
        const Stock& s = stocks[i];
        const QString key = QString::fromStdString(s.key), kind = filmKind(s);
        if (filter_ == "starred" ? !starred_.contains(key) : filter_ == "recent" ? !recent_.contains(key)
                                                                                 : !filter_.isEmpty() && kind != filter_) continue;
        const QString text = QString::fromStdString(s.name + " " + s.category + " " + std::to_string(s.iso)).toLower() +
                             (kind == "mono" ? " black and white monochrome" : kind == "slide" ? " slide" : " colour");
        if (std::ranges::all_of(words, [&](const QString& w) { return text.contains(w); })) rows.push_back(int(i) + 1);
    }
    if (filter_ == "recent")
        std::ranges::stable_sort(rows, {}, [&](int f) { return recent_.indexOf(QString::fromStdString(stocks[size_t(f) - 1].key)); });
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
    schedule();
}

void FilmModel::setEdit(QObject* g) {
    if (g == edit_) return;
    if (edit_) disconnect(edit_, nullptr, this, nullptr);
    edit_ = qobject_cast<GradeModel*>(g);
    if (edit_) connect(edit_, &GradeModel::changed, this, &FilmModel::edited);
    emit editChanged();
    schedule();
}

void FilmModel::edited() {
    if (appStocks().size() != known_) return list();
    if (!rows_.empty()) emit dataChanged(index(0), index(rowCount() - 1), {CurrentRole});
    schedule();
}

void FilmModel::setImage(const QImage& i) {
    image_ = i;
    ++picture_;
    emit imageChanged();
    schedule();
}

void FilmModel::setActive(bool on) {
    if (on == active_) return;
    active_ = on;
    emit activeChanged();
    schedule();
}

void FilmModel::setHold(bool on) {
    if (on == hold_) return;
    hold_ = on;  // a running worker waits between films
    emit holdChanged();
    if (!on && !worker_) schedule();
}

void FilmModel::setQuery(const QString& q) {
    if (q == query_) return;
    query_ = q;
    emit filterChanged();
    list();
}

void FilmModel::setFilter(const QString& f) {
    if (f == filter_) return;
    filter_ = f;
    emit filterChanged();
    list();
}

void FilmModel::schedule() {
    cancel_ = true;
    if (active_ && edit_) timer_.start();
    else timer_.stop();
    emit renderingChanged();
}

void FilmModel::render() {
    if (worker_ || hold_ || !active_ || !edit_) {  // the worker's end, or hold's, schedules again
        emit renderingChanged();
        return;
    }
    struct Job { int film; std::vector<int> settings; Settings grade; };
    std::vector<Job> jobs;
    for (int film : rows_) {
        // Grain is per output pixel: at this size it would only be noise.
        const Settings g = edit_->withFilm(film).with("Grain", 0);
        std::vector<int> values;
        for (const Control& c : controls()) values.push_back(g.integer(c.name));
        const Thumb& have = thumbs_[film];
        if (have.picture != picture_ || have.settings != values) jobs.push_back({film, std::move(values), withStock(g, appStocks())});
    }
    if (jobs.empty()) {
        emit renderingChanged();
        return;
    }
    cancel_ = false;
    worker_ = QThread::create([this, jobs = std::move(jobs), picture = picture_, image = image_] {
        QImage src = image.isNull() ? QImage(QString::fromStdString(shareDir() + "/Test_chart.png")) : image;
        src = src.scaled(src.size().scaled(224, 168, Qt::KeepAspectRatioByExpanding).boundedTo({448, 448}),
                         Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const Graph graph;  // CPU: never queued on the GPU behind or ahead of the main preview
        const Rgb8 in = bytesOf(src);
#pragma omp parallel for schedule(dynamic)  // a film per core: too small to split a picture
        for (size_t n = 0; n < jobs.size(); ++n) {
            const Job& j = jobs[n];
            while (hold_ && !cancel_) QThread::msleep(10);
            if (cancel_) continue;
            QImage out = src;
            try {
                out = toQImage(graph.run8(in, j.grade, {}));
            } catch (const std::exception& e) {
                qWarning("film thumbnail: %s", e.what());  // the photo without the film
            }
            QMetaObject::invokeMethod(this, [this, picture, out, film = j.film, settings = j.settings] {
                thumbs_[film] = {settings, picture, out};
                ++renders_;
                const auto at = std::ranges::find(rows_, film);
                if (at != rows_.end()) {
                    const auto i = index(int(at - rows_.begin()));
                    emit dataChanged(i, i, {ThumbRole});
                }
            }, Qt::QueuedConnection);
        }
    });
    worker_->setParent(this);
    connect(worker_, &QThread::finished, this, [this] {
        worker_->deleteLater();
        worker_ = nullptr;
        if (cancel_ && !timer_.isActive()) schedule();  // a cancelled round whose restart found this one running
        emit renderingChanged();
    }, Qt::QueuedConnection);
    worker_->start(QThread::IdlePriority);
    emit renderingChanged();
}

void FilmModel::apply(int row) {
    if (row < 0 || row >= rowCount() || !edit_) return;
    const int film = rows_[size_t(row)];
    if (film) {
        const QString key = QString::fromStdString(appStocks()[size_t(film) - 1].key);
        recent_.removeAll(key);
        recent_.prepend(key);
        recent_ = recent_.mid(0, 6);
        QSettings().setValue("films/recent", recent_);  // the Recent list itself reorders when next opened
    }
    edit_->film(film);
}

int FilmModel::current() const {
    const auto at = std::ranges::find(rows_, edit_ ? edit_->value("Stock") : -1);
    return at == rows_.end() ? -1 : int(at - rows_.begin());
}

void FilmModel::star(int row) {
    if (row < 0 || row >= rowCount() || !rows_[size_t(row)]) return;
    const QString key = QString::fromStdString(appStocks()[size_t(rows_[size_t(row)]) - 1].key);
    if (!starred_.removeAll(key)) starred_ << key;
    QSettings().setValue("films/starred", starred_);
    emit dataChanged(index(row), index(row), {StarredRole});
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
    ExportJob& running = it->job;
    const Settings film = running.grade.effective();
    if (developer_ && !running.developed && film.integer("Renderer") == 1 && film.integer("Discrete sites") == 3 && film.integer("Grain") > 0 &&
        running.codec.empty() && !running.end)
        running.watch = developer_->exportWatch();
    worker_ = QThread::create([this, row, job = it->job] {
        ExportResult r;
        QString error;
        try {
            r = exportMedia(job, [this, row](int p) {
                QMetaObject::invokeMethod(this, [this, row, p] {
                    jobs_[size_t(row)].progress = p;
                    jobs_[size_t(row)].status = QStringLiteral("Exporting  %1%").arg(p);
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
    if (e.job.watch && developer_) developer_->ended();
    e.job.watch = {}, e.job.developed = {};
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

QObject* DeliverModel::developer() const { return developer_; }

void DeliverModel::setDeveloper(QObject* d) {
    developer_ = qobject_cast<FilmDeveloper*>(d);
    queue_.setDeveloper(developer_);
    emit gradeChanged();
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
    // The last format chosen for a photo or a clip; first, JPEG for a photo and MP4 for a clip.
    format_ = 0;
    const auto kinds = formatList();
    const std::string last = QSettings().value(remembered(), info_.still ? ".jpg" : ".mp4").toString().toStdString();
    if (const auto it = std::ranges::find(kinds, last, &Format::ext); it != kinds.end()) format_ = int(it - kinds.begin());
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

QString DeliverModel::remembered() const { return info_.still ? "export/photo" : "export/clip"; }

QUrl DeliverModel::suggestion() const {
    const auto list = formatList();
    if (format_ < 0 || format_ >= int(list.size())) return {};
    const Format& f = list[size_t(format_)];
    const fs::path source = localPath(source_);
    fs::path folder = QSettings().value("export/folder").toString().toStdString();
    std::error_code ignored;
    if (folder.empty() || !fs::is_directory(folder, ignored)) folder = source.parent_path();
    int film = int(grade_.number("Stock"));
    if (auto* g = qobject_cast<GradeModel*>(edit_)) film = g->value("Stock");
    const auto& all = appStocks();
    QString name = film > 0 && film <= int(all.size()) ? QString::fromStdString(all[size_t(film) - 1].name) : QStringLiteral("edit");
    name.replace(QRegularExpression(R"([/\\:*?"<>|])"), "-");  // an imported profile's name may hold anything
    const std::string stem = source.stem().string() + " - " + name.toStdString();
    for (int n = 1;; ++n) {
        const fs::path base = folder / (n > 1 ? stem + " " + std::to_string(n) : stem);
        const fs::path file = base.string() + f.ext;
        const bool sequence = !f.movie && !info_.still;  // written into a folder of that name
        if (!fs::exists(sequence ? base : file, ignored) && !queue_.pending(file)) return QUrl::fromLocalFile(QString::fromStdString(file.string()));
    }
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
    const bool deep = std::ranges::any_of(stillFormats, [&](const StillFormat& s) { return s.deep && f.ext == s.ext; });
    if (developer_ && info_.still && !deep) job.developed = developer_->result(source_, job.grade);  // already on the canvas
    job.start = info_.still ? 0 : start_;
    if (!info_.still) job.end = end_;
    QSettings saved;
    saved.setValue("export/folder", QString::fromStdString(target.parent_path().string()));
    saved.setValue(remembered(), QString::fromStdString(f.ext));
    queue_.add(std::move(job));
    return {};
}
