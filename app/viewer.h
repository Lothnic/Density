#pragma once
// Canvas viewer (1.0 main.Desk preview/compare, scopes.py, inspector.py) for the QML app: the graded
// preview and the original (input colour transform only), zoom/pan with fit and 100 %, split and
// B-original compare, the RGB histogram, and the grain inspector. Pixels reach QML through the
// image://viewer provider; the pure maths below is what the tests check against 1.0.
#include <QImage>
#include <QObject>
#include <QPointF>
#include <QQuickImageProvider>
#include <QRectF>
#include <QThreadPool>
#include <QVariantList>
#include <array>
#include <atomic>
#include <mutex>
#include <memory>
#include "export.h"
#include "graph.h"

// Zoom maths. zoom = viewport px per image px; centre = the image point at the viewport centre.
double fitZoom(QSizeF image, QSizeF viewport);
// Keeps the image covering the viewport on each axis where it is larger, centred where it is smaller.
QPointF clampCentre(QPointF centre, QSizeF image, QSizeF viewport, double zoom);
// New centre after zooming from `zoom` to `next` with the image point under `anchor` held still.
QPointF zoomAround(QPointF centre, QSizeF viewport, double zoom, double next, QPointF anchor);
// Where the image sits in the viewport.
QRectF placement(QPointF centre, QSizeF image, QSizeF viewport, double zoom);

// scopes.histogram: 256 bins per channel, and pixels with any channel at 0 / at 255.
struct Histogram {
    std::array<std::array<qint64, 256>, 3> bins{};
    qint64 low = 0, high = 0, total = 0;
};
Histogram histogram(const QImage& image);
// scopes.Scope.readout (rich text): hovered level counts, else the share of pixels at the limits.
QString scopeReadout(const Histogram* h, int channel, int level);
// scopes.Plot.paintEvent heights, 0..1 per bin (log1p when `log`), scaled by the shown channels' max.
QVariantList scopeHeights(const Histogram& h, int channel, bool log);

// inspector.Inspector.redraw crop: `centre` is clamped in place, as 1.0 does. zoom is 1, 2 or 4.
QRect inspectorBox(QSize image, QSizeF pane, double dpr, int zoom, QPointF& centre);
// 128 + 8 x (b - a), clipped (inspector difference ×8), and the RMS change in 8-bit levels.
QImage amplifiedDifference(const QImage& a, const QImage& b);
double rmsChange(const QImage& a, const QImage& b);

class Viewer;

// inspector.Inspector: the grade rendered without and with physical grain on the full-size still
// (the preview for video and very large photos), cropped after the render so the film gate and grain
// coordinates match an export. Panes are 352 x 276 at 100/200/400 %.
class GrainInspector : public QObject {
    Q_OBJECT
    Q_PROPERTY(int zoomIndex READ zoomIndex WRITE setZoomIndex NOTIFY changed)
    Q_PROPERTY(bool difference READ difference WRITE setDifference NOTIFY changed)
    Q_PROPERTY(double dpr MEMBER dpr_ WRITE setDpr NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(int generation READ generation NOTIFY changed)
    Q_PROPERTY(QRect box READ box NOTIFY changed)
    Q_PROPERTY(double rms READ rms NOTIFY changed)
    Q_PROPERTY(QString title MEMBER title_ NOTIFY changed)
    Q_PROPERTY(QString kind MEMBER kind_ NOTIFY changed)
    Q_PROPERTY(QString info MEMBER info_ NOTIFY changed)
    Q_PROPERTY(QString note MEMBER note_ NOTIFY changed)
    Q_PROPERTY(QString rightTitle READ rightTitle NOTIFY changed)
    Q_PROPERTY(QString metrics READ metrics NOTIFY changed)
public:
    static constexpr int paneWidth = 352, paneHeight = 276;
    explicit GrainInspector(QObject* parent = nullptr);
    ~GrainInspector() override;
    // Renders the pair in the background (PairRender). frame: film exposure index; span: full long side.
    void start(std::shared_ptr<const Rgb8> source, const Settings& grade, int frame, int span, const QString& kind);
    void updatePair(const QImage& without, const QImage& with);  // update_pair: the two 8-bit renders
    Q_INVOKABLE void pan(double dx, double dy);  // move_crop: pane pixels, both panes move
    Q_INVOKABLE void recenter();
    Q_INVOKABLE void close();                    // cancels a running render

    int zoomIndex() const { return zoomIndex_; }
    void setZoomIndex(int i);
    bool difference() const { return difference_; }
    void setDifference(bool on);
    void setDpr(double d);
    bool ready() const { return !pair_[0].isNull(); }
    int generation() const { return generation_; }
    QRect box() const { return box_; }
    double rms() const { return rms_; }
    QString rightTitle() const;
    QString metrics() const { return metrics_; }
    QImage pane(int i) const;  // the crop shown in pane i (0 grain off, 1 grain or difference)
    const QImage& full(int i) const { return pair_[i]; }

signals:
    void changed();

private:
    void redraw();
    QThreadPool pool_;
    QImage pair_[2], shown_[2];
    QPointF centre_;
    QRect box_;
    int zoomIndex_ = 1, generation_ = 0;
    std::atomic<int> job_{0};  // PairRender.cancel: a newer start or close retires the running pair
    bool difference_ = false;
    double dpr_ = 1, rms_ = 0;
    QString title_, kind_, info_, note_, metrics_;
    mutable std::mutex lock_;
};

class Viewer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QSizeF viewport READ viewport WRITE setViewport NOTIFY viewChanged)
    Q_PROPERTY(double dpr MEMBER dpr_ WRITE setDpr NOTIFY viewChanged)
    Q_PROPERTY(double zoom READ zoom NOTIFY viewChanged)
    Q_PROPERTY(bool proxyPreview READ proxyPreview NOTIFY imageChanged)
    Q_PROPERTY(bool fit READ fit NOTIFY viewChanged)
    Q_PROPERTY(QRectF imageRect READ imageRect NOTIFY viewChanged)
    Q_PROPERTY(QSize imageSize READ imageSize NOTIFY imageChanged)
    Q_PROPERTY(int compare READ compare WRITE setCompare NOTIFY compareChanged)
    Q_PROPERTY(double split READ split WRITE setSplit NOTIFY compareChanged)
    Q_PROPERTY(int generation READ generation NOTIFY imageChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY imageChanged)
    Q_PROPERTY(bool developed READ developed NOTIFY imageChanged)
    Q_PROPERTY(QString error READ error NOTIFY imageChanged)
    Q_PROPERTY(int channel READ channel WRITE setChannel NOTIFY scopeChanged)
    Q_PROPERTY(bool log READ log WRITE setLog NOTIFY scopeChanged)
    Q_PROPERTY(int level READ level WRITE setLevel NOTIFY scopeChanged)
    Q_PROPERTY(QString readout READ readout NOTIFY scopeChanged)
    Q_PROPERTY(QVariantList scope READ scope NOTIFY scopeChanged)
    Q_PROPERTY(GrainInspector* inspector READ inspector CONSTANT)
    Q_PROPERTY(QImage sourceImage READ sourceImage NOTIFY sourceChanged)  // bounded proxy for Looks thumbnails
public:
    enum Compare { Graded, Original, Split };  // Desk.compare: B = Original
    Q_ENUM(Compare)
    explicit Viewer(QObject* parent = nullptr);
    ~Viewer() override;

    // New media or frame: proxy (display RGB), grade (stock resolved, keyframes evaluated), film
    // exposure index, full-resolution long side, and the full-size still (empty for video).
    // ponytail: renders through Graph on one worker with latest-only coalescing (preview.Latest);
    // switch to Renderer::submit (api/scheduler.h) when the scheduler lane lands.
    void setSource(Rgb8 proxy, const Settings& grade, int frame, int span, Rgb8 full = {}, bool welcome = false);
    QString rendererName() const { return rendererName_; }
    void setFrame(Rgb8 proxy, int frame, int span);  // seek/playback: same media, view kept
    void setGrade(const Settings& grade);  // an edit: re-render the same source (unchanged: nothing)
    // The photo developed in full with the grade as it is: shown instead of the preview until an edit.
    void setDeveloped(std::shared_ptr<const Rgb8> picture);
    bool developed() const { return developed_ != nullptr; }
    std::shared_ptr<const Rgb8> frame() const { return full_ ? full_ : proxy_; }  // the source: full still, else the frame
    int exposure() const { return frame_; }  // film exposure index of frame()
    QImage sourceImage() const;

    Q_INVOKABLE void fitView();
    Q_INVOKABLE void actualSize();                           // 100 %: one device pixel per image pixel
    Q_INVOKABLE void zoomBy(double factor, double x, double y);  // anchored at viewport point x, y
    Q_INVOKABLE void pan(double dx, double dy);              // viewport pixels
    Q_INVOKABLE void inspectGrain();                         // inspector.inspect_grain

    QSizeF viewport() const { return viewport_; }
    void setViewport(QSizeF v);
    void setDpr(double d);
    double zoom() const { return zoom_; }
    bool proxyPreview() const { return !graded_.isNull() && graded_.size() != size_; }
    bool fit() const { return fit_; }
    QRectF imageRect() const;
    QSize imageSize() const { return size_; }
    int compare() const { return compare_; }
    void setCompare(int c);
    double split() const { return split_; }
    void setSplit(double s);
    int generation() const { return generation_; }
    bool busy() const { return request_ != done_; }
    QString error() const { return error_; }
    int channel() const { return channel_; }
    void setChannel(int c);
    bool log() const { return log_; }
    void setLog(bool on);
    int level() const { return level_; }
    void setLevel(int l);
    QString readout() const;
    QVariantList scope() const;
    const Histogram* histogram() const { return hasScope_ ? &histogram_ : nullptr; }
    GrainInspector* inspector() { return &inspector_; }
    QImage image(bool original) const;  // what image://viewer/graded and /original serve

signals:
    void viewChanged();
    void sourceChanged();  // setFrame: new media or a new frame
    void imageChanged();
    void rendererChanged();
    void compareChanged();
    void scopeChanged();

private:
    // `quick`: while the source is the full photo, show the proxy first and wait for the edits to pause.
    void render(bool quick = false);
    void place(QPointF centre, bool newFrame = false);
    void measure();
    // What the worker made: the pair and its histograms.
    struct Pair { QImage graded, original; Histogram scopes[2]; };
    struct { std::shared_ptr<const Rgb8> source; int space = -1; QImage image; Histogram scope; } kept_[2];  // worker: originals
    QThreadPool pool_;
    std::shared_ptr<const Rgb8> proxy_ = std::make_shared<Rgb8>();
    std::shared_ptr<const Rgb8> full_;  // keep a running detail job alive across media changes
    std::shared_ptr<const Rgb8> developed_;
    bool useFull_ = false, welcome_ = false;
    QString rendererName_ = QStringLiteral("CPU / C++20");
    Settings grade_;
    int frame_ = 0, span_ = 0;
    QImage graded_, original_;
    QSize size_;  // full-resolution size: zoom 1 = one image pixel per viewport pixel
    QSizeF viewport_;
    QPointF centre_;
    double zoom_ = 1, dpr_ = 1, split_ = .5;
    bool fit_ = true, log_ = false, hasScope_ = false;
    int compare_ = Graded, channel_ = -1, level_ = -1, generation_ = 0, done_ = 0;  // images shown, last request finished
    std::atomic<int> request_{0};
    QString error_;
    Histogram histogram_, scopes_[2];  // the shown one; of graded_ and original_
    GrainInspector inspector_;
    mutable std::mutex lock_;
};

// image://viewer/{graded,original,inspect0,inspect1}/<generation>
class ViewerImages : public QQuickImageProvider {
public:
    explicit ViewerImages(Viewer* v) : QQuickImageProvider(QQuickImageProvider::Image), viewer(v) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override;

private:
    Viewer* viewer;
};
