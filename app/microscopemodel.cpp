#include "microscopemodel.h"
#include <QQuickImageProvider>
#include <algorithm>
#include <cmath>
#include <QQmlContext>
#include "app.h"
#include "desk.h"
#include "lut.h"
#include "resample.h"

namespace {

class Provider : public QQuickImageProvider {
public:
    explicit Provider(MicroscopeBackend* b) : QQuickImageProvider(QQuickImageProvider::Image), backend(b) {}
    QImage requestImage(const QString& id, QSize* size, const QSize&) override {
        QImage q = id.startsWith("frame/") ? backend->frame() : backend->image();
        if (size) *size = q.size();
        return q;
    }

private:
    MicroscopeBackend* backend;
};

// Transmittance of the dye densities as an sRGB picture: each colour layer's dye removes its own
// channel (cyan red, magenta green, yellow blue), silver removes all three. `base` adds the clear
// base under each dye (the negative's orange mask); `only` isolates one layer (-1: all).
Image dyes(const CrystalStock& stock, const std::vector<float>& density, int w, int h, bool base, int only) {
    Image out(w, h);
    const size_t n = size_t(w) * h;
    for (size_t i = 0; i < n; ++i) {
        double d[3] = {0, 0, 0};
        for (int L = 0; L < int(stock.layers.size()); ++L) {
            if (only >= 0 && L != only) continue;
            const double v = density[L * n + i] + (base ? stock.layers[L].base : 0);
            if (stock.mono) for (double& c : d) c += v;
            else d[stock.layers[L].dye] += v;
        }
        for (int c = 0; c < 3; ++c) out.data[i * 3 + c] = display(float(std::pow(10., -d[c])));
    }
    return out;
}

double nice(double x) {  // largest 1, 2 or 5 x 10^k not above x
    const double p = std::pow(10., std::floor(std::log10(x)));
    return x >= 5 * p ? 5 * p : x >= 2 * p ? 2 * p : p;
}

}  // namespace

MicroscopeBackend::MicroscopeBackend(QQmlEngine* engine) : grade(demoGrade()) {
    engine->addImageProvider("microscope", new Provider(this));
    pool.setMaxThreadCount(1);
    setSource(QString::fromStdString(shareDir() + "/Test_chart.png"));
}

MicroscopeBackend::~MicroscopeBackend() {
    pool.clear();
    pool.waitForDone();
}

MicroscopeBackend* MicroscopeBackend::create(QQmlEngine* engine, QJSEngine*) {
    auto* b = new MicroscopeBackend(engine);
    auto* desk = qobject_cast<Desk*>(engine->rootContext()->contextProperty("desk").value<QObject*>());
    auto* grade = qobject_cast<GradeModel*>(engine->rootContext()->contextProperty("grade").value<QObject*>());
    auto* viewer = qobject_cast<Viewer*>(engine->rootContext()->contextProperty("viewer").value<QObject*>());
    if (!desk || !grade || !viewer) return b;  // a bare engine (tests): the chart with the demo grade
    // Until media is opened: the test chart with the demo grade, as the canvas. Then the viewer's
    // frame: new media, or the frame a seek put on screen (the playhead).
    // Queued: Desk::finish raises its signals before it marks the media opened.
    auto graded = [b, desk, grade] {
        if (desk->hasMedia()) b->setGrade(grade->graded());
    };
    auto frame = [b, desk, viewer] {
        if (desk->hasMedia()) b->setImage(viewer->frame(), desk->mediaPath(), viewer->exposure());
    };
    QObject::connect(desk, &Desk::changed, b, graded, Qt::QueuedConnection);
    QObject::connect(grade, &GradeModel::changed, b, graded);
    QObject::connect(viewer, &Viewer::sourceChanged, b, frame, Qt::QueuedConnection);
    graded();
    frame();
    return b;
}

void MicroscopeBackend::setSource(const QString& path) {
    const QImage q(path);
    if (q.isNull()) {
        error_ = "Could not open " + path;
        emit rendered();
        return;
    }
    setImage(std::make_shared<const Rgb8>(bytesOf(q)), path);
}

void MicroscopeBackend::setImage(std::shared_ptr<const Rgb8> display, const QString& path, int exposure) {
    if (!display || !display->width) return;
    exposure_ = exposure;
    const double u = cx >= 0 ? cx / fullWidth() : -1, v = cy >= 0 ? cy / fullHeight() : -1;
    source_ = path;
    {
        QMutexLocker hold(&lock);
        display_ = std::move(display);
    }
    ++sources;
    linear.reset();  // renders in flight keep the old frame
    cx = u >= 0 ? u * fullWidth() : -1;
    cy = v >= 0 ? v * fullHeight() : -1;
    emit sourceChanged();
    emit changed();
    if (cx >= 0) render();
}

QImage MicroscopeBackend::frame() const {
    std::shared_ptr<const Rgb8> x;
    {
        QMutexLocker hold(&lock);
        x = display_;
    }
    return toQImage(Rgb8(*x));
}

void MicroscopeBackend::setGrade(const Settings& g) {
    if (g.numbers() == grade.numbers() && g.texts() == grade.texts()) return;
    grade = g;
    layer_ = std::min(layer_, int(layerNames().size()) - 1);  // a B&W stock has one layer
    emit changed();
    if (cx >= 0) render();
}

QStringList MicroscopeBackend::modes() const {
    return {"Photo", "Statistical", "Crystals", "Dye clouds", "Negative", "Cross-section",
            "Density", "Developed", "Compare", "Difference"};
}

void MicroscopeBackend::setMode(const QString& m) {
    if (m == mode_ || !modes().contains(m)) return;
    mode_ = m;
    emit changed();
    if (cx >= 0) render();
}

QString MicroscopeBackend::sampleKind() const {
    if (threeD()) return "Illustrative geometry: sampled crystal positions, sizes and states; shapes idealised";
    if (mode_ == "Statistical") return "Rendered sample: full-frame statistical model";
    if (mode_ == "Compare" || mode_ == "Difference") return "Rendered sample: full pipeline, grain off | physical grain";
    return "Rendered sample: crystal engine";
}

void MicroscopeBackend::setMagnification(int m) {
    if (m == scale || !magnifications().contains(m)) return;
    scale = m;
    emit changed();
    if (cx >= 0) render();
}

QRect MicroscopeBackend::region() const {
    const int side = std::max(1, view / scale);
    const int w = std::min(side, fullWidth()), h = std::min(side, fullHeight());
    const int x = std::clamp(int(std::lround(cx - w / 2.)), 0, fullWidth() - w);
    const int y = std::clamp(int(std::lround(cy - h / 2.)), 0, fullHeight() - h);
    return {x, y, w, h};
}

QStringList MicroscopeBackend::layerNames() const {
    if (crystalStockFor(grade).mono) return {"Panchromatic silver"};
    return {"Red-sensitive / cyan", "Green-sensitive / magenta", "Blue-sensitive / yellow"};
}

void MicroscopeBackend::setLayer(int l) {
    if (l == layer_ || l < -1 || l >= layerNames().size()) return;
    if (l < 0 && (mode_ == "Density" || mode_ == "Developed")) return;
    layer_ = l;
    emit changed();
    if (mode_ == "Density" || mode_ == "Developed" || mode_ == "Dye clouds") render();
    else emit instancesChanged();
}

void MicroscopeBackend::setPositive(bool p) {
    if (p == positive_) return;
    positive_ = p;
    emit changed();
    if (mode_ == "Negative") render();
}

void MicroscopeBackend::setDeveloped(bool d) {
    if (d == developed_) return;
    developed_ = d;
    emit changed();
    emit instancesChanged();
}

double MicroscopeBackend::umPerPixel() const {
    if (!fullWidth()) return 0;
    return crystalSettings(grade).gate * 1000 / std::max(fullWidth(), fullHeight()) / scale;
}

double MicroscopeBackend::scaleBarUm() const {
    return umPerPixel() > 0 ? nice(umPerPixel() * view / 4) : 0;
}

QVector3D MicroscopeBackend::boxSize() const {
    const float* b = result.inspect.box;
    return {b[3] - b[0], b[4] - b[1], b[5] - b[2]};
}

QString MicroscopeBackend::info() const {
    if (!generation) return {};
    const QRect r = region();
    QString s = QString("X %1  Y %2  /  %3 × %4 px  /  seed %5  frame %6")
                    .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())
                    .arg(3481 + grade.integer("Seed")).arg(exposure_);
    const auto& c = result.inspect.counts;
    for (size_t L = 0; L + 2 < c.size(); L += 3)
        s += QString("\n%1: %2 crystals, %3 latent, %4 developed")
                 .arg(layerNames().value(int(L / 3))).arg(c[L]).arg(c[L + 1]).arg(c[L + 2]);
    return s;
}

void MicroscopeBackend::pick(double u, double v) {
    if (!fullWidth()) return;
    cx = std::clamp(u, 0., 1.) * fullWidth();
    cy = std::clamp(v, 0., 1.) * fullHeight();
    emit changed();
    render();
}

std::vector<const Crystal*> MicroscopeBackend::visible() const {
    std::vector<const Crystal*> out;
    if (!threeD()) return out;
    for (const Crystal& k : result.inspect.crystals)
        if (layer_ < 0 || k.layer == layer_) out.push_back(&k);
    return out;
}

QImage MicroscopeBackend::image() const {
    QMutexLocker hold(&lock);
    return shown;
}

QImage MicroscopeBackend::compose(const MicroscopeResult& r) const {
    const int w = r.image.width, h = r.image.height;
    if (mode_ == "Dye clouds")
        return toQImage(dyes(crystalStockFor(grade), r.inspect.density, w, h, false, layer_));
    if (mode_ == "Negative" && !positive_)
        return toQImage(dyes(crystalStockFor(grade), r.inspect.density, w, h, true, -1));
    return toQImage(r.image);
}

void MicroscopeBackend::setActive(bool a) {
    if (a == active_) return;
    active_ = a;
    emit activeChanged();
    if (active_ && stale) render();
}

void MicroscopeBackend::render() {
    stale = !active_;
    if (stale) return;
    MicroscopeRequest q;
    if (qEnvironmentVariable("LUMEN_BACKEND").toLower() == "cpu") q.device = CrystalDevice::Cpu;
    if (!linear) {
        auto next = std::make_shared<Image>();
        next->width = fullWidth(), next->height = fullHeight();
        next->data.resize(display_->data.size());
        float level[256];
        for (int k = 0; k < 256; ++k) level[k] = ::linear(k / 255.f);
#pragma omp parallel for
        for (size_t k = 0; k < next->data.size(); ++k) next->data[k] = level[display_->data[k]];
        linear = std::move(next);
    }
    q.linear = linear;
    q.fullWidth = fullWidth();
    q.fullHeight = fullHeight();
    const QRect r = region();
    q.region = {r.x(), r.y(), r.width(), r.height(), 0, scale};
    q.grade = grade;
    q.limit = limit;
    q.layer = std::max(0, layer_);
    q.frame = exposure_;
    static const std::map<QString, MicroscopeMode> modeOf = {
        {"Photo", MicroscopeMode::Render},       {"Statistical", MicroscopeMode::Statistical},
        {"Crystals", MicroscopeMode::Crystals},  {"Dye clouds", MicroscopeMode::Render},
        {"Negative", MicroscopeMode::Render},    {"Cross-section", MicroscopeMode::Crystals},
        {"Density", MicroscopeMode::Density},    {"Developed", MicroscopeMode::Developed},
        {"Compare", MicroscopeMode::Compare},    {"Difference", MicroscopeMode::Difference}};
    q.mode = modeOf.at(mode_);
    if (mode_ == "Cross-section") {
        // A 1 um slab through every layer, 24 um wide, at the region centre: the depth view.
        const double px = umPerPixel() * scale;
        const float x = float((r.x() + r.width() / 2.) * px), y = float((r.y() + r.height() / 2.) * px);
        const float b[6] = {x - 12, y - .5f, 0, x + 12, y + .5f, crystalStockFor(grade).layers.back().top};
        std::copy_n(b, 6, q.box);
    }
    const int id = ++generation;
    emit busyChanged();
    pool.clear();  // latest only: drop requests that have not started
    pool.start([this, q, id] {
        MicroscopeResult res;
        QString err;
        try {
            res = inspect(q);
        } catch (const std::exception& e) {
            err = e.what();
        }
        QMetaObject::invokeMethod(this, [this, res = std::move(res), err, id]() mutable {
            if (id == generation) {
                finished = id;
                error_ = err;
                if (err.isEmpty()) {
                    result = std::move(res);
                    QImage img = compose(result);
                    QMutexLocker hold(&lock);
                    shown = img;
                }
                emit rendered();
                emit instancesChanged();
            }
            emit busyChanged();
        }, Qt::QueuedConnection);
    });
}

void CrystalInstances::setBackend(MicroscopeBackend* b) {
    if (b == backend_) return;
    if (backend_) disconnect(backend_, nullptr, this, nullptr);
    backend_ = b;
    if (b) connect(b, &MicroscopeBackend::instancesChanged, this, [this] { markDirty(); });
    emit backendChanged();
    markDirty();
}

QByteArray CrystalInstances::getInstanceBuffer(int* instanceCount) {
    QByteArray out;
    *instanceCount = 0;
    if (!backend_) return out;
    const auto list = backend_->visible();
    const float* b = backend_->box();
    const QVector3D centre((b[0] + b[3]) / 2, (b[2] + b[5]) / 2, (b[1] + b[4]) / 2);
    const bool mono = backend_->layerNames().size() == 1, after = backend_->developed();
    static const QColor dye[3] = {QColor(0, 190, 220), QColor(220, 40, 160), QColor(235, 210, 40)};
    out.resize(qsizetype(list.size() * sizeof(InstanceTableEntry)));
    auto* e = reinterpret_cast<InstanceTableEntry*>(out.data());
    for (const Crystal* k : list) {
        QColor c = mono ? QColor(200, 200, 200) : dye[std::min<int>(k->layer, 2)];
        c.setAlphaF((after ? k->developed : k->latent) ? 1.f : .18f);
        // Film z (height above the base) is scene y; 1 um is 10 scene units, #Cube is 100 units.
        *e++ = calculateTableEntry(QVector3D(k->x, k->z, k->y) * 10 - centre * 10,
                                   QVector3D(k->diameter, k->thickness, k->diameter) / 10,
                                   QVector3D(0, std::fmod(k->x * 997.f, 90.f), 0), c);
    }
    *instanceCount = int(list.size());
    return out;
}
