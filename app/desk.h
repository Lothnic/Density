#pragma once
// Desk: the shell's controller (1.0 main.Desk without its widgets): open media or an edit (dialog,
// drop, command line), relink missing media, save, undo/redo, compare, recovery on launch, autosave,
// and the status texts. Registered on the engine as the context property "desk". The grade, its
// keyframes and undo history live in GradeModel (`grade`), which the panels edit too; compare and
// the picture live in Viewer (`viewer`), which Desk hands each new media.
#include <QObject>
#include <QTimer>
#include <QThreadPool>
#include <QUrl>
#include <optional>
#include "grade.h"
#include "media.h"
#include "project.h"
#include "viewer.h"

class Desk : public QObject {
    Q_OBJECT
    Q_PROPERTY(int workspace READ workspace WRITE setWorkspace NOTIFY changed)  // Library .. Deliver
    Q_PROPERTY(int compare READ compare WRITE setCompare NOTIFY changed)        // 0 graded, 1 original (B), 2 split
    Q_PROPERTY(QString projectName READ projectName NOTIFY changed)
    Q_PROPERTY(QString projectPath READ projectPath NOTIFY changed)
    Q_PROPERTY(QString mediaPath READ mediaPath NOTIFY changed)
    Q_PROPERTY(bool opening READ opening NOTIFY changed)
    Q_PROPERTY(bool hasMedia READ hasMedia NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString colourSpace READ colourSpace NOTIFY changed)
    Q_PROPERTY(QString resolution READ resolution NOTIFY changed)
    Q_PROPERTY(QString playbackRate READ playbackRate NOTIFY changed)
    Q_PROPERTY(QString renderer READ renderer NOTIFY changed)
    Q_PROPERTY(bool recoveryPending READ recoveryPending NOTIFY changed)

public:
    static inline const QStringList workspaces = {"Library", "Develop", "Film Lab", "Motion", "Microscope", "Deliver"};
    static constexpr int previewFps = 12;  // shell.PREVIEW_FPS

    Desk(GradeModel& grade, Viewer& viewer, QObject* parent = nullptr);

    ~Desk() override;
    bool opening() const { return !openingName_.isEmpty(); }
    const MediaInfo& mediaInfo() const { return info_; }
    int workspace() const { return workspace_; }
    void setWorkspace(int w);
    int compare() const { return v_.compare(); }
    void setCompare(int c);
    QString projectName() const;
    QString projectPath() const { return QString::fromStdString(project_.string()); }
    QString mediaPath() const { return QString::fromStdString(info_.path); }
    bool hasMedia() const { return !info_.path.empty(); }
    bool canUndo() const { return g_.canUndo(); }
    bool canRedo() const { return g_.canRedo(); }
    QString status() const { return opening() ? QStringLiteral("Opening  /  ") + openingName_ : status_; }
    QString colourSpace() const;
    QString resolution() const;
    QString playbackRate() const;
    QString renderer() const;
    bool recoveryPending() const { return recovery_.has_value(); }
    std::array<double, 2> range() const { return range_; }  // in and out points, seconds
    void setRange(double in, double out) { if (hasMedia() && !info_.still) range_ = {in, out}; }  // transport trims

    // main.Desk.load: a .lumen edit or a media file. Errors reach QML as warning(); a missing
    // media file asks through relinkNeeded().
    Q_INVOKABLE void open(const QUrl& url);
    Q_INVOKABLE void openMedia(const QUrl& url);
    Q_INVOKABLE void openPath(const QString& path) { enqueue(path.toStdString(), true); }  // a library item
    void load(const fs::path& path);
    // projects.relink: the replacement for the missing media; a fingerprint mismatch asks through
    // confirmMismatch() and comes back with force.
    Q_INVOKABLE void relink(const QUrl& url, bool force = false);
    Q_INVOKABLE void cancelRelink();
    Q_INVOKABLE void save(const QUrl& url);        // main.Desk.save
    Q_INVOKABLE void demo();                        // main.Desk.demo: the test chart with the Gold demo grade
    Q_INVOKABLE void undo() { g_.undo(); }
    Q_INVOKABLE void redo() { g_.redo(); }
    Q_INVOKABLE int value(const QString& key) const { return g_.value(key); }
    Q_INVOKABLE void setValue(const QString& key, int v);  // main.Desk.adjust/choice: one undo step
    Q_INVOKABLE void requestExport();               // Ctrl+E: "Open media first", else Deliver
    Q_INVOKABLE bool requireMedia();                // false and warns "Open media first" without media

    // Launch (main.py __main__): offer recovery first, then open `path` unless the restore loaded media.
    void start(const QString& path);
    Q_INVOKABLE void recover(bool restore);         // projects.offer_recovery's answer

signals:
    void changed();
    void warning(const QString& message);
    void relinkNeeded(const QString& missing);      // "Media is missing: <path>. Locate it?"
    void confirmMismatch(const QUrl& candidate);    // "This file differs from the original media..."
    void exportRequested();
    void opened();  // media or an edit finished loading (also the same media again)

private:
    struct Prepared;
    static Prepared prepare(const Project& d, const fs::path& media);
    void enqueue(const fs::path& media, bool develop);
    void cancelPendingOpen();
    void commit(const Project& d, const fs::path& project, bool relinked, Prepared&& result);
    void finish(const Project& d, const fs::path& project, const fs::path& media, bool relinked);
    Project record(const fs::path& at) const;
    void autosave();
    void restored(bool ok);
    void warn(const std::exception& e) { emit warning(QString::fromUtf8(e.what())); }

    GradeModel& g_;
    Viewer& v_;
    MediaInfo info_;
    QThreadPool loader_;
    quint64 openGeneration_ = 0;
    QString openingName_;
    fs::path project_;
    std::array<double, 2> range_{0, 0};
    Autosave autosave_;
    QTimer autosaveTimer_;
    int workspace_ = 2;  // Film Lab, 1.0's startup view
    QString status_ = QStringLiteral("LOCAL   /   Originals stay untouched");
    struct Pending { Project d; fs::path project; };
    std::optional<Pending> relink_;           // edit waiting for its media
    std::optional<fs::path> recovery_;        // snapshot offered on launch
    std::optional<fs::path> restoring_;       // snapshot being restored (its load may wait for a relink)
    QString deferred_;                        // command-line file held back by the recovery prompt
};
