#pragma once
// "Develop film": the photo on the canvas developed crystal by crystal while you watch. It shows what
// the engine really does: every finished tile of the negative, the crystals counted so far and, twice a
// second, a loupe on the crystals of the tile at hand. The finished picture goes to the Viewer, and an
// export of the same photo and grade writes it instead of developing again. Exports that do develop
// show themselves here too. Registered on the engine as `developer`.
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QQuickImageProvider>
#include <QRectF>
#include <QThreadPool>
#include <atomic>
#include <memory>
#include <mutex>
#include "desk.h"
#include "stage.h"

// A colour negative on a light table: transmitted light of the orange base and `dye` (net density).
QRgb negativeColour(const float* dye);
// The same dye under a microscope: the lamp is balanced for the orange base and turned up until the
// clearest spots are white, so the dye clouds show in dense parts of the negative too.
QImage microscopeView(const float* dye, int width, int height);

class FilmDeveloper : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool exporting READ exporting NOTIFY changed)     // what is running is an export
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)  // a photo is open
    Q_PROPERTY(bool otherFilm READ otherFilm NOTIFY availableChanged)  // not on Harvest 200: `start` puts it there
    Q_PROPERTY(QString stage READ stage NOTIFY changed)          // what the engine is doing now
    Q_PROPERTY(double progress READ progress NOTIFY changed)     // 0..1 of the negative
    Q_PROPERTY(double crystals READ crystals NOTIFY changed)     // developed or not, so far
    Q_PROPERTY(double developed READ developed NOTIFY changed)   // turned into dye, so far
    Q_PROPERTY(double total READ total NOTIFY changed)           // crystals in the whole negative, estimated
    Q_PROPERTY(int secondsLeft READ secondsLeft NOTIFY changed)  // -1 until there is something to go by
    Q_PROPERTY(QRectF tile READ tile NOTIFY changed)             // the last tile, 0..1 of the picture
    Q_PROPERTY(int generation READ generation NOTIFY changed)    // image://developer/{negative,loupe}/<generation>
    Q_PROPERTY(double loupeWidth READ loupeWidth NOTIFY changed) // um on film, 0 without a loupe
public:
    FilmDeveloper(Desk& desk, GradeModel& grade, Viewer& viewer, QObject* parent = nullptr);
    ~FilmDeveloper() override;

    // Develops the open photo with its grade, every crystal. Only Harvest 200 has a crystal model: any other
    // film, and the quick stock profile, change to physical Harvest 200 first, in one undo step.
    Q_INVOKABLE void start();
    Q_INVOKABLE void cancel();  // also what an edit or another photo does

    // An export about to develop a photo: the watch for its job (empty while something else is on the screen).
    // Call `ended` when the job is over.
    CrystalWatch exportWatch();
    void ended();
    // The finished picture when it is exactly `media` with `grade`, else null.
    std::shared_ptr<const Rgb8> result(const QString& media, const Settings& grade) const;

    bool running() const { return running_; }
    bool exporting() const { return exporting_; }
    bool available() const;
    bool otherFilm() const;
    QString stage() const { return stage_; }
    double progress() const { return shown_.done; }
    double crystals() const { return double(shown_.crystals); }
    double developed() const { return double(shown_.developed); }
    double total() const { return shown_.done > 0 ? double(shown_.crystals) / shown_.done : 0; }
    int secondsLeft() const;
    QRectF tile() const { return shown_.tile; }
    int generation() const { return generation_; }
    double loupeWidth() const { return shown_.loupe; }
    QImage image(bool loupe) const;

signals:
    void changed();
    void availableChanged();
    void finished(const QString& text);  // one line saying how it went

private:
    struct Shown { double done = 0; uint64_t crystals = 0, developed = 0; QRectF tile; double loupe = 0; };
    void begin(bool exporting);
    void allocate(QSize size);  // a blank negative; lock_ held
    void see(int job, const CrystalProgress& t);  // any thread
    void refresh();

    Desk& desk_;
    GradeModel& grade_;
    Viewer& viewer_;
    QThreadPool pool_;
    std::atomic<int> job_{0};  // a newer job, or a cancel, retires the running one
    bool running_ = false, exporting_ = false;
    int generation_ = 0;
    QString stage_;
    QElapsedTimer clock_;
    Shown shown_;
    Settings used_;  // the grade being developed

    std::shared_ptr<const Rgb8> result_;  // the last finished picture, its photo and grade
    QString resultMedia_;
    Settings resultGrade_;

    mutable std::mutex lock_;  // below: written by the engine's thread
    QSize full_;
    std::vector<float> sums_;    // dye summed per pixel of the shown negative
    std::vector<int> counted_;   // photo pixels in each sum
    QImage negative_, loupe_;
    Shown latest_;
    bool posted_ = false;
};

// image://developer/{negative,loupe}/<generation>
class DeveloperImages : public QQuickImageProvider {
public:
    explicit DeveloperImages(FilmDeveloper* d) : QQuickImageProvider(QQuickImageProvider::Image), developer(d) {}
    QImage requestImage(const QString& id, QSize* size, const QSize&) override {
        QImage out = developer->image(id.startsWith("loupe"));
        if (size) *size = out.size();
        return out;
    }

private:
    FilmDeveloper* developer;
};
