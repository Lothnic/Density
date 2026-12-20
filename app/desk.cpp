#include "desk.h"
#include "app.h"
#include "colour.h"
#include "scheduler.h"

static fs::path localPath(const QUrl& url) {
    return (url.isLocalFile() ? url.toLocalFile() : url.toString()).toStdString();
}

Desk::Desk(QObject* parent) : QObject(parent), stocks_(loadStocks(LUMEN_SOURCE_DIR, profileDir())) {
    connect(&autosaveTimer_, &QTimer::timeout, this, &Desk::autosave);
    if (Autosave::interval() > 0) autosaveTimer_.start(int(Autosave::interval() * 1000));
}

void Desk::setWorkspace(int w) {
    if (w == workspace_ || w < 0 || w >= workspaces.size()) return;
    workspace_ = w;
    emit changed();
}

void Desk::setCompare(int c) {
    if (c == compare_ || c < 0 || c > 2) return;
    compare_ = c;
    emit changed();
}

QString Desk::projectName() const {
    if (!project_.empty()) return QString::fromStdString(project_.stem().string());
    return hasMedia() ? QString::fromStdString(fs::path(info_.path).filename().string()) : QStringLiteral("Untitled");
}

QString Desk::colourSpace() const { return QString::fromStdString(describeColour(grade_)); }

// shell.refresh
QString Desk::resolution() const {
    return hasMedia() ? QStringLiteral("%1 × %2").arg(info_.width).arg(info_.height) : QStringLiteral("—");
}

QString Desk::playbackRate() const {
    if (!info_.duration) return QStringLiteral("Still");
    return QStringLiteral("Playback %1 fps  /  source %2 fps").arg(previewFps).arg(QString::number(info_.fps.value(), 'g', 3));
}

QString Desk::renderer() const {
    try {
        return QString::fromStdString(deviceLabel(backendFromEnv(), grade_));
    } catch (const std::exception& e) {
        return QString::fromUtf8(e.what());
    }
}

void Desk::open(const QUrl& url) { load(localPath(url)); }

void Desk::load(const fs::path& path) {
    if (path.empty()) return;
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

// The rest of main.Desk.load once the media is known. Throws before changing any state.
void Desk::finish(const Project& d, const fs::path& project, const fs::path& media, bool relinked) {
    const MediaInfo info = probe(media);
    const Keyframes kf = cleanKeyframes(d.keyframes);
    const Settings grade = resolveGrade(d, stocks_);
    const auto range = resolveRange(d, info.duration);
    info_ = info;
    kf_ = kf;
    range_ = range;
    grade_ = evaluate(grade, kf_, range_[0]);
    history_.clear();
    compare_ = 0;
    project_ = project;
    if (restoring_) project_ = d.project.value_or("");  // the edit the snapshot came from
    const Project clean = record(project_.empty() ? media : project_);
    autosave_.mark(relinked || restoring_ ? nullptr : &clean);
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
    const int stock = grade_.integer("Stock");
    if (stock > 0 && stock <= int(stocks_.size())) p.stockId = stocks_[stock - 1].key;
    for (const Control& c : controls()) p.settings[c.name] = grade_.integer(c.name);
    p.range = range_;
    p.media = mediaRef(info_.path, at);
    p.keyframes = kf_;
    return p;
}

void Desk::autosave() {
    if (!hasMedia()) return;
    Project now = record(project_.empty() ? fs::path(info_.path) : project_);
    if (!project_.empty()) now.project = project_.string();
    try {
        autosave_.tick(now);
    } catch (const std::exception& e) {
        status_ = QStringLiteral("Autosave failed  /  ") + QString::fromUtf8(e.what());
        emit changed();
    }
}

void Desk::demo() {
    load(LUMEN_SOURCE_DIR "/Test_chart.png");
    if (!hasMedia()) return;
    history_.remember({grade_, kf_});
    Settings g;
    const Settings d = demoGrade();
    for (const Control& c : controls()) g = g.with(c.name, d.integer(c.name));  // controls only, not profile.*
    grade_ = g;
    workspace_ = 2;
    emit changed();
}

// main.Desk.undo: the restored grade follows the keyframes at the current time.
void Desk::step(bool redo) {
    const Edit now{grade_, kf_};
    const auto e = redo ? history_.redo(now) : history_.undo(now);
    if (!e) return;
    kf_ = e->keyframes;
    grade_ = evaluate(e->settings, kf_, range_[0]);
    emit changed();
}

void Desk::setValue(const QString& key, int v) {
    const Control* c = findControl(key.toStdString());
    if (!c || v < c->min || v > c->max || grade_.integer(key.toStdString()) == v) return;
    history_.remember({grade_, kf_});
    grade_ = grade_.with(key.toStdString(), v);
    emit changed();
}

void Desk::requestExport() {
    if (!requireMedia()) return;
    setWorkspace(workspaces.indexOf("Deliver"));
    emit exportRequested();
}
