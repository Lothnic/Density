#pragma once
// Library, Recipes and Deliver workspaces: in QML module Lumen (docs/2.0.md "UI binding").
// LibraryModel is 1.0 library.Library, RecipeModel recipe_dialog.RecipeBrowser, DeliverModel
// main.Desk.export with vcodec.dialog plus an export queue. QML holds no logic; long work (scan,
// thumbnails, encoder probing, export) runs on worker threads and lands through queued calls.
#include <QAbstractListModel>
#include <QImage>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QThread>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <atomic>
#include "developing.h"
#include "export.h"
#include "grade.h"
#include "library.h"
#include "lut.h"
#include "recipes.h"

// Grade <-> QML: numbers (bools as 0/1) and strings, keyed by 1.0 grade keys.
QVariantMap toVariant(const Settings& s);
Settings fromVariant(const QVariantMap& m);
// A QML path: a file URL from a dialog or a plain path.
std::filesystem::path localPath(const QString& pathOrUrl);

// Paints a QImage held in a model role (recipe and film thumbnails), centred and filling the item.
class ThumbItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QImage image READ image WRITE setImage NOTIFY imageChanged)
public:
    using QQuickPaintedItem::QQuickPaintedItem;
    QImage image() const { return image_; }
    void setImage(const QImage& i) { image_ = i; update(); emit imageChanged(); }
    void paint(QPainter* p) override;
signals:
    void imageChanged();
private:
    QImage image_;
};

// library.Library: items of Library::search(query), optionally inside one imported folder.
class LibraryModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)  // "" = everything
    Q_PROPERTY(QStringList folders READ folders NOTIFY foldersChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString note READ note NOTIFY noteChanged)
public:
    enum Role { PathRole = Qt::UserRole + 1, NameRole, KindRole, InfoRole, ThumbRole, MissingRole, MediaRole };
    explicit LibraryModel(QObject* parent = nullptr);
    ~LibraryModel() override;
    int rowCount(const QModelIndex& = {}) const override { return int(items_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString query() const { return query_; }
    void setQuery(const QString& q);
    QString folder() const { return folder_; }
    void setFolder(const QString& f);
    QStringList folders() const;
    bool busy() const { return worker_ != nullptr; }
    QString note() const { return note_; }

    Q_INVOKABLE void importPath(const QString& pathOrUrl);  // library.add, then rescan
    Q_INVOKABLE void rescan();                              // background library.scan
    Q_INVOKABLE void refresh();                             // re-run the search
    Q_INVOKABLE void open(int row);                         // openMedia, or relinkNeeded when missing
    Q_INVOKABLE bool relink(int row, const QString& pathOrUrl);

signals:
    void queryChanged();
    void folderChanged();
    void foldersChanged();
    void busyChanged();
    void noteChanged();
    void openMedia(const QString& path);
    void relinkNeeded(int row, const QString& name);
    void warning(const QString& message);
    void scanned();

private:
    void setNote(const QString& n);
    void finishScan(const std::vector<std::string>& errors);
    Library lib_;
    std::vector<LibraryItem> items_;
    QString query_, folder_, note_;
    QThread* worker_ = nullptr;
    std::atomic<bool> stop_ = false;
    bool again_ = false;
};

// recipe_dialog.RecipeBrowser: available recipes with live thumbnails of the current grade.
class RecipeModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantMap grade READ grade WRITE setGrade NOTIFY gradeChanged)
    Q_PROPERTY(bool preserve READ preserve WRITE setPreserve NOTIFY preserveChanged)
    // RecipeBrowser.source: the current picture (desk.raw: decoded frame or RAW proof); null = chart
    Q_PROPERTY(QImage image READ image WRITE setImage NOTIFY imageChanged)
    Q_PROPERTY(QStringList modules READ modules CONSTANT)
    Q_PROPERTY(QStringList saveModules READ saveModules WRITE setSaveModules NOTIFY saveModulesChanged)
    Q_PROPERTY(bool rendering READ rendering NOTIFY renderingChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)  // off: thumbnails wait until shown
public:
    enum Role { NameRole = Qt::UserRole + 1, LabelRole, ProblemsRole, InfoRole, TipRole, ThumbRole };
    explicit RecipeModel(QObject* parent = nullptr);
    ~RecipeModel() override;
    int rowCount(const QModelIndex& = {}) const override { return int(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QVariantMap grade() const { return toVariant(grade_); }
    void setGrade(const QVariantMap& g);  // unchanged: nothing
    bool preserve() const { return preserve_; }
    void setPreserve(bool p);
    QImage image() const { return image_; }
    void setImage(const QImage& i);
    QStringList modules() const;
    QStringList saveModules() const { return saveModules_; }
    void setSaveModules(const QStringList& m);
    bool rendering() const { return worker_ != nullptr; }
    bool active() const { return active_; }
    void setActive(bool on);

    Q_INVOKABLE void reload();             // re-read recipes and re-render thumbnails
    Q_INVOKABLE bool apply(int row);       // recipes.apply into grade; warning on a problem
    // recipes.capture + save of saveModules. "" when saved, "exists" when a recipe of that name
    // exists and replace is false, else the error message.
    Q_INVOKABLE QString save(const QString& name, bool replace = false);

signals:
    void gradeChanged();
    void preserveChanged();
    void imageChanged();
    void saveModulesChanged();
    void renderingChanged();
    void activeChanged();
    void applied();  // grade replaced by a recipe: the project records an undo step
    void warning(const QString& message);

private:
    struct Row {
        Recipe recipe;
        std::vector<std::string> problems;  // recipes.missing, else the render's error
        QImage thumb;
        std::string error;
    };
    void render();
    const std::vector<Stock>& stocks_;  // appStocks(): sees profiles imported this session
    std::vector<Row> rows_;
    Settings grade_;
    bool preserve_ = false, again_ = false, active_ = true, stale_ = false;
    QImage image_;
    QStringList saveModules_;
    QThread* worker_ = nullptr;
};

// The films (appStocks()) to choose from by eye: each shows the current photo and edit on that film.
// Thumbnails are small, rendered one at a time on an idle-priority CPU worker, only while `active`,
// after the edit has been still for a moment, and never while `hold` (the main preview is rendering).
// They are cached by the exact settings and picture, so choosing a film renders nothing new.
class FilmModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QObject* edit READ edit WRITE setEdit NOTIFY editChanged)  // the GradeModel
    Q_PROPERTY(QImage image READ image WRITE setImage NOTIFY imageChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool hold READ hold WRITE setHold NOTIFY holdChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY filterChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)  // "", colour, slide, mono, starred, recent
    Q_PROPERTY(bool rendering READ rendering NOTIFY renderingChanged)
public:
    enum Role { NameRole = Qt::UserRole + 1, NoteRole, InfoRole, StarredRole, CurrentRole, ThumbRole };
    explicit FilmModel(QObject* parent = nullptr);
    ~FilmModel() override;
    int rowCount(const QModelIndex& = {}) const override { return int(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QObject* edit() const { return edit_; }
    void setEdit(QObject* g);
    QImage image() const { return image_; }
    void setImage(const QImage& i);
    bool active() const { return active_; }
    void setActive(bool on);
    bool hold() const { return hold_; }
    void setHold(bool on);
    QString query() const { return query_; }
    void setQuery(const QString& q);
    QString filter() const { return filter_; }
    void setFilter(const QString& f);
    bool rendering() const { return worker_ != nullptr || timer_.isActive(); }
    int renders() const { return renders_; }  // thumbnails rendered so far (tests)

    Q_INVOKABLE void apply(int row);  // GradeModel::film: one undo step; remembered under Recent
    Q_INVOKABLE void star(int row);   // toggle; saved between runs
    Q_INVOKABLE int current() const;  // row of the film in use, -1 when not listed

signals:
    void editChanged();
    void imageChanged();
    void activeChanged();
    void holdChanged();
    void filterChanged();
    void renderingChanged();

private:
    struct Thumb { std::vector<int> settings; quint64 picture = 0; QImage image; };
    void list();      // rows_ from the filter and the search
    void edited();    // the grade changed
    void schedule();  // cancel what is running and render again once things are still
    void render();
    QPointer<GradeModel> edit_;
    std::vector<int> rows_;  // Stock values, 0 = no film
    std::map<int, Thumb> thumbs_;
    QImage image_;
    quint64 picture_ = 1;
    size_t known_ = 0;  // stocks listed: an imported profile adds one
    QString query_, filter_;
    QStringList starred_, recent_;  // stock keys
    bool active_ = true;
    int renders_ = 0;
    QTimer timer_;
    QThread* worker_ = nullptr;
    std::atomic<bool> hold_ = false, cancel_ = false;
};

// One export of the queue.
class ExportQueue : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("owned by DeliverModel")
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
public:
    enum Role { NameRole = Qt::UserRole + 1, TargetRole, StateRole, StatusRole, ProgressRole };
    enum State { Queued, Running, Done, Failed, Cancelled };
    Q_ENUM(State)
    using QAbstractListModel::QAbstractListModel;
    ~ExportQueue() override;
    int rowCount(const QModelIndex& = {}) const override { return int(jobs_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool running() const { return worker_ != nullptr; }
    bool pending(const fs::path& target) const;  // queued or running for this target

    void add(ExportJob job);
    Q_INVOKABLE void cancel(int row);  // queued: never runs; running: cancel requested
    void setDeveloper(FilmDeveloper* d) { developer_ = d; }  // shows photos that develop every crystal

signals:
    void runningChanged();
    void finished(int row);

private:
    struct Entry { ExportJob job; State state = Queued; int progress = 0; QString status; };
    void next();
    void finish(int row, const ExportResult& r, const QString& error);
    void changed(int row);
    std::vector<Entry> jobs_;
    QPointer<FilmDeveloper> developer_;
    QThread* worker_ = nullptr;
    std::atomic<bool> cancel_ = false;
};

// main.Desk.export + vcodec.dialog: formats for the source, codecs offered only once probed,
// the vcodec.describe summary, and the queue.
class DeliverModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)  // media path
    Q_PROPERTY(QString sourceError READ sourceError NOTIFY sourceChanged)
    Q_PROPERTY(bool still READ still NOTIFY sourceChanged)
    Q_PROPERTY(bool hasAudio READ hasAudio NOTIFY sourceChanged)
    Q_PROPERTY(QString sourceInfo READ sourceInfo NOTIFY sourceChanged)
    Q_PROPERTY(QVariantList formats READ formats NOTIFY sourceChanged)  // [{ext, label, movie}]
    Q_PROPERTY(int format READ format WRITE setFormat NOTIFY formatChanged)
    Q_PROPERTY(bool movie READ movie NOTIFY formatChanged)
    Q_PROPERTY(bool probing READ probing NOTIFY probingChanged)
    Q_PROPERTY(QVariantList codecs READ codecs NOTIFY codecsChanged)  // [{key, label, container}]
    Q_PROPERTY(QString codec READ codec WRITE setCodec NOTIFY codecsChanged)
    Q_PROPERTY(bool audio READ audio WRITE setAudio NOTIFY audioChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY summaryChanged)
    Q_PROPERTY(QVariantMap grade READ grade WRITE setGrade NOTIFY gradeChanged)
    Q_PROPERTY(double start READ start WRITE setStart NOTIFY rangeChanged)
    Q_PROPERTY(double end READ end WRITE setEnd NOTIFY rangeChanged)
    Q_PROPERTY(ExportQueue* queue READ queue CONSTANT)
    Q_PROPERTY(QObject* edit MEMBER edit_ NOTIFY gradeChanged)  // a GradeModel: overrides grade and keyframes
    Q_PROPERTY(QObject* developer READ developer WRITE setDeveloper NOTIFY gradeChanged)  // a FilmDeveloper
public:
    explicit DeliverModel(QObject* parent = nullptr);
    ~DeliverModel() override;

    QString source() const { return source_; }
    void setSource(const QString& pathOrUrl);
    QString sourceError() const { return sourceError_; }
    bool still() const { return info_.still; }
    bool hasAudio() const { return info_.audio; }
    QString sourceInfo() const;
    QVariantList formats() const;
    int format() const { return format_; }
    void setFormat(int f);
    bool movie() const;
    bool probing() const { return prober_ != nullptr; }
    QVariantList codecs() const;
    QString codec() const { return codec_; }
    void setCodec(const QString& c);
    bool audio() const { return audio_ && info_.audio; }
    void setAudio(bool a);
    QString summary() const;
    QVariantMap grade() const { return toVariant(grade_); }
    void setGrade(const QVariantMap& g) { grade_ = fromVariant(g); emit gradeChanged(); }
    void setKeyframes(Keyframes kf) { keyframes_ = std::move(kf); }  // from the project, C++ side
    double start() const { return start_; }
    void setStart(double s) { start_ = s; emit rangeChanged(); }
    double end() const { return end_; }
    void setEnd(double e) { end_ = e; emit rangeChanged(); }
    ExportQueue* queue() { return &queue_; }
    QObject* developer() const;
    void setDeveloper(QObject* d);

    // Where the save dialog starts: the last export's folder (else the source's), and a free name made
    // from the source and its film, so repeated exports never collide.
    Q_INVOKABLE QUrl suggestion() const;
    // Adds an export of the current source and grade to `target` (the format's extension is added
    // when missing, a movie takes its codec's container). "" when queued, else 1.0's message.
    Q_INVOKABLE QString enqueue(const QString& pathOrUrl);

signals:
    void sourceChanged();
    void formatChanged();
    void probingChanged();
    void codecsChanged();
    void audioChanged();
    void summaryChanged();
    void gradeChanged();
    void rangeChanged();

private:
    struct Format { std::string ext; QString label; bool movie; };
    std::vector<Format> formatList() const;
    void probe();
    QString remembered() const;  // settings key of the last format chosen for this kind of source
    QString source_, sourceError_, codec_;
    MediaInfo info_;
    int format_ = 0;
    bool audio_ = true;
    std::vector<std::string> available_;  // probed codec keys (vcodec.available)
    QThread* prober_ = nullptr;
    uint64_t probeGeneration_ = 0;
    Settings grade_;
    Keyframes keyframes_;
    QPointer<QObject> edit_;
    QPointer<FilmDeveloper> developer_;
    double start_ = 0, end_ = 0;
    ExportQueue queue_;
};
