#include "desk.h"
#include "app.h"
#include "colour.h"
#include "scheduler.h"

static fs::path localPath(const QUrl& url) {
    return (url.isLocalFile() ? url.toLocalFile() : url.toString()).toStdString();
}

Desk::Desk(GradeModel& grade, Viewer& viewer, QObject* parent) : QObject(parent), g_(grade), v_(viewer) {
    loader_.setMaxThreadCount(1);
    connect(&v_, &Viewer::rendererChanged, this, &Desk::changed);
    connect(&v_, &Viewer::compareChanged, this, &Desk::changed);
    connect(&g_, &GradeModel::changed, this, &Desk::changed);  // canUndo, colour space, renderer
    connect(&autosaveTimer_, &QTimer::timeout, this, &Desk::autosave);
    if (Autosave::interval() > 0) autosaveTimer_.start(int(Autosave::interval() * 1000));
}

Desk::~Desk() {
    loader_.clear();
    loader_.waitForDone();
}

void Desk::setWorkspace(int w) {
    if (w == workspace_ || w < 0 || w >= workspaces.size()) return;
    workspace_ = w;
    emit changed();
}

void Desk::setCompare(int c) {
    if (c >= 0 && c <= 2) v_.setCompare(c);
}

QString Desk::projectName() const {
    if (!project_.empty()) return QString::fromStdString(project_.stem().string());
    return hasMedia() ? QString::fromStdString(fs::path(info_.path).filename().string()) : QStringLiteral("Untitled");
}

QString Desk::colourSpace() const { return QString::fromStdString(describeColour(g_.settings())); }

// shell.refresh
QString Desk::resolution() const {
    return hasMedia() ? QStringLiteral("%1 × %2").arg(info_.width).arg(info_.height) : QStringLiteral("—");
}

QString Desk::playbackRate() const {
    if (!info_.duration) return QStringLiteral("Still");
    return QStringLiteral("Playback %1 fps  /  source %2 fps").arg(previewFps).arg(QString::number(info_.fps.value(), 'g', 3));
}

QString Desk::renderer() const {
    // This getter runs during QML binding evaluation. Never probe the GPU here.
    const Settings& grade = g_.settings();
    if (grade.integer("Renderer") == 2) return "Tube · " + v_.rendererName();
    if (grade.integer("Renderer") == 1) {
        if (grade.integer("Discrete sites") && grade.integer("Grain")) return "Physical · CPU";
        return "Physical · " + v_.rendererName();
    }
    return v_.rendererName();
}

void Desk::open(const QUrl& url) { load(localPath(url)); }

void Desk::load(const fs::path& path) {
    if (path.empty()) return;
    cancelPendingOpen();
    relink_.reset();
    try {
        if (path.extension() == ".lumen") {
            const Project d = readProject(path);
            if (const auto media = locate(d, path)) return finish(d, path, *media, false);
            relink_ = Pending{d, path};
            const auto& m = d.media;
            emit relinkNeeded(QString::fromStdString(m.absolute ? *m.absolute : m.relative.value_or("")));
            return;
        }
        finish(Project{}, {}, path, false);
    } catch (const std::exception& e) {
        warn(e);
        if (restoring_) restored(false);
    }
}

void Desk::relink(const QUrl& url, bool force) {
    if (!relink_) return;
    const fs::path path = localPath(url);
    if (path.empty()) return cancelRelink();
    try {
        if (!force && !matches(relink_->d.media, path)) return emit confirmMismatch(url);
        const Pending p = *relink_;
        relink_.reset();
        finish(p.d, p.project, path, true);
    } catch (const std::exception& e) {
        relink_.reset();
        warn(e);
        if (restoring_) restored(false);
    }
}

void Desk::cancelRelink() {
    relink_.reset();
    if (restoring_) restored(false);
}

struct Desk::Prepared {
    MediaInfo info;
    std::array<double, 2> range;
    Image full, preview;
};

// No QObject access here. RAW development, probing and first-frame decode can
// all take seconds, especially with large originals or a cold disk cache.
Desk::Prepared Desk::prepare(const Project& d, const fs::path& media) {
    Prepared result;
    auto& [info, range, full, preview] = result;
    info = probe(media);
    range = resolveRange(d, info.duration);
    if (info.still) {
        full = decodeStill(media);
        preview = proxy(full, 1300, 950);
    } else {
        VideoDecoder v(media, 1100);
        v.open(range[0], info.duration);
        if (!v.next(preview)) throw std::runtime_error("Video decoding failed");
    }
    return result;
}

void Desk::cancelPendingOpen() {
    ++openGeneration_;
    loader_.clear();
    if (opening()) {
        openingName_.clear();
        emit changed();
    }
}

void Desk::openMedia(const QUrl& url) { enqueue(localPath(url), false); }

void Desk::enqueue(const fs::path& media, bool develop) {
    if (media.empty()) return;
    if (media.extension() == ".lumen") return load(media);  // keep project recovery and relink prompts
    relink_.reset();
    loader_.clear();
    const auto id = ++openGeneration_;
    openingName_ = QString::fromStdString(media.filename().string());
    emit changed();
    loader_.start([this, id, media, develop] {
        try {
            auto data = prepare(Project{}, media);
            QMetaObject::invokeMethod(this, [this, id, develop, data = std::move(data)]() mutable {
                if (id != openGeneration_) return;
                openingName_.clear();
                try {
                    commit(Project{}, {}, false, std::move(data));
                    if (develop) setWorkspace(1);
                } catch (const std::exception& e) {
                    emit changed();
                    warn(e);
                }
            }, Qt::QueuedConnection);
        } catch (const std::exception& e) {
            QMetaObject::invokeMethod(this, [this, id, error = QString::fromUtf8(e.what())] {
                if (id != openGeneration_) return;
                openingName_.clear();
                emit changed();
                emit warning(error);
            }, Qt::QueuedConnection);
        }
    });
}

void Desk::finish(const Project& d, const fs::path& project, const fs::path& media, bool relinked) {
    commit(d, project, relinked, prepare(d, media));
}

void Desk::commit(const Project& d, const fs::path& project, bool relinked, Prepared&& result) {
    auto& [info, range, full, preview] = result;
    const Keyframes kf = cleanKeyframes(d.keyframes);
    const Settings grade = resolveGrade(d, g_.stocks());
    const int frame = info.still ? 0 : int(std::nearbyint(range[0] * info.fps.value()));  // round half to even
    info_ = info;
    range_ = range;
    g_.setRaw(info.raw);
    g_.setVideo(info.duration > 0);
    g_.setTime(range_[0]);
    g_.load(grade, kf);  // keyframes evaluated at the trim start, history cleared
    v_.setSource(preview, g_.graded(), frame, std::max(info.width, info.height), std::move(full));  // compare off, fit
    project_ = project;
    if (restoring_) project_ = d.project.value_or("");  // the edit the snapshot came from
    const Project clean = record(project_.empty() ? fs::path(info_.path) : project_);
    autosave_.mark(relinked || restoring_ ? nullptr : &clean);
    emit opened();
    emit changed();
    if (restoring_) restored(true);
}

// projects.offer_recovery, after the answer: a failed restore sets the snapshot aside.
void Desk::restored(bool ok) {
    const fs::path snapshot = *restoring_;
    restoring_.reset();
    if (!ok) {
        try {
            const fs::path kept = keepSnapshot(snapshot);
            emit warning(QStringLiteral("The unsaved edit was kept at\n%1\nOpen it with Open edit once its media is available.")
                             .arg(QString::fromStdString(kept.string())));
        } catch (const std::exception& e) {
            warn(e);
        }
    }
    if (!hasMedia() && !deferred_.isEmpty()) load(deferred_.toStdString());
    deferred_.clear();
}

void Desk::start(const QString& path) {
    recovery_ = pendingSnapshot();
    if (recovery_) {
        deferred_ = path;
        emit changed();
    } else if (!path.isEmpty()) {
        load(path.toStdString());
    }
}

void Desk::recover(bool restore) {
    if (!recovery_) return;
    const fs::path snapshot = *recovery_;
    recovery_.reset();
    emit changed();
    try {
        markHandled(std::stoll(snapshot.stem().string()));
    } catch (const std::exception& e) {
        warn(e);
    }
    if (!restore) {
        if (!deferred_.isEmpty()) load(deferred_.toStdString());
        deferred_.clear();
        return;
    }
    restoring_ = snapshot;
    load(snapshot);
}

bool Desk::requireMedia() {
    if (!hasMedia()) emit warning(QStringLiteral("Open media first"));
    return hasMedia();
}

void Desk::save(const QUrl& url) {
    if (!requireMedia()) return;
    fs::path path = localPath(url);
    if (path.empty()) return;
    if (path.extension() != ".lumen") path += ".lumen";
    try {
        if (fs::weakly_canonical(path) == fs::weakly_canonical(info_.path))
            throw std::invalid_argument("Choose a separate edit file");
        const Project p = record(path);
        saveProject(path, p);
        project_ = path;
        autosave_.mark(&p);
        markHandled();
        status_ = QStringLiteral("Saved edit  /  ") + QString::fromStdString(path.filename().string());
        emit changed();
    } catch (const std::exception& e) {
        warn(e);
    }
}

// Autosave.record: the edit as a v5 project written at `at`.
Project Desk::record(const fs::path& at) const {
    Project p;
    const Settings grade = g_.settings();
    const auto& stocks = g_.stocks();
    const int stock = grade.integer("Stock");
    if (stock > 0 && stock <= int(stocks.size())) p.stockId = stocks[stock - 1].key;
    for (const Control& c : controls()) p.settings[c.name] = grade.integer(c.name);
    p.range = range_;
    p.media = mediaRef(info_.path, at);
    p.keyframes = g_.keyframes();
    return p;
}

void Desk::autosave() {
    if (!hasMedia()) return;
    try {  // nothing may escape the timer slot
        Project now = record(project_.empty() ? fs::path(info_.path) : project_);
        if (!project_.empty()) now.project = project_.string();
        autosave_.tick(now);
    } catch (const std::exception& e) {
        status_ = QStringLiteral("Autosave failed  /  ") + QString::fromUtf8(e.what());
        emit changed();
    }
}

void Desk::demo() {
    load(shareDir() + "/Test_chart.png");
    if (!hasMedia()) return;
    Settings g;
    const Settings d = demoGrade();
    for (const Control& c : controls()) g = g.with(c.name, d.integer(c.name));  // controls only, not profile.*
    g_.apply(g);
    workspace_ = 2;
    emit changed();
}

void Desk::setValue(const QString& key, int v) {
    const Control* c = findControl(key.toStdString());
    if (!c || v < c->min || v > c->max) return;
    g_.adjust(key, v);
}

void Desk::requestExport() {
    if (!requireMedia()) return;
    setWorkspace(workspaces.indexOf("Deliver"));
    emit exportRequested();
}
