#include "viewer.h"
#include <QMetaObject>
#include <QThread>
#include <algorithm>
#include <cfenv>
#include <cmath>
#include "app.h"
#include "grade.h"
#include "colour.h"
#include "lut.h"

double fitZoom(QSizeF image, QSizeF viewport) {
    if (image.isEmpty() || viewport.isEmpty()) return 1;
    return std::min(viewport.width() / image.width(), viewport.height() / image.height());
}

QPointF clampCentre(QPointF c, QSizeF image, QSizeF viewport, double zoom) {
    auto axis = [&](double v, double dim, double view) {
        const double half = view / (2 * zoom);
        return dim * zoom <= view ? dim / 2 : std::clamp(v, half, dim - half);
    };
    return {axis(c.x(), image.width(), viewport.width()), axis(c.y(), image.height(), viewport.height())};
}

QPointF zoomAround(QPointF c, QSizeF viewport, double zoom, double next, QPointF anchor) {
    const QPointF off = anchor - QPointF(viewport.width() / 2, viewport.height() / 2);
    return c + off / zoom - off / next;  // the image point under the anchor stays put
}

QRectF placement(QPointF c, QSizeF image, QSizeF viewport, double zoom) {
    return {viewport.width() / 2 - c.x() * zoom, viewport.height() / 2 - c.y() * zoom, image.width() * zoom,
            image.height() * zoom};
}

Histogram histogram(const QImage& image) {
    const QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    Histogram h;
    h.total = qint64(rgb.width()) * rgb.height();
#pragma omp parallel if (h.total > 200000)
    {
        Histogram part;
#pragma omp for nowait
        for (int y = 0; y < rgb.height(); ++y) {
            const uchar* p = rgb.constScanLine(y);  // rows may be padded; read width pixels only
            for (int x = 0; x < rgb.width(); ++x, p += 3) {
                for (int c = 0; c < 3; ++c) ++part.bins[c][p[c]];
                part.low += std::min({p[0], p[1], p[2]}) == 0;
                part.high += std::max({p[0], p[1], p[2]}) == 255;
            }
        }
#pragma omp critical
        {
            for (int c = 0; c < 3; ++c)
                for (int i = 0; i < 256; ++i) h.bins[c][i] += part.bins[c][i];
            h.low += part.low, h.high += part.high;
        }
    }
    return h;
}

static QString grouped(qint64 n) {  // Python f'{n:,}'
    QString s = QString::number(n);
    for (int i = s.size() - 3; i > (n < 0 ? 1 : 0); i -= 3) s.insert(i, ',');
    return s;
}

QString scopeReadout(const Histogram* h, int channel, int level) {
    if (!h) return "Shadows  0                               255  Highlights";
    if (level >= 0)
        return QString("Level %1   R %2   G %3   B %4")
            .arg(level, 3)
            .arg(grouped(h->bins[0][level]), grouped(h->bins[1][level]), grouped(h->bins[2][level]));
    const qint64 low = channel < 0 ? h->low : h->bins[channel][0];
    const qint64 high = channel < 0 ? h->high : h->bins[channel][255];
    const QString label = channel < 0 ? "Any RGB" : QString("RGB"[channel]);
    auto indicator = [&](qint64 value) {
        const double share = double(value) / double(std::max<qint64>(1, h->total));
        const QString percent = 0 < share && share < .0001 ? "&lt;0.01%" : QString::asprintf("%.2f%%", share * 100);
        return QString("<span style=\"color:%1\">%2</span>").arg(value ? "#ffc272" : "#96adb7", percent);
    };
    return QString("%1 &nbsp; • &nbsp; At 0 &nbsp;%2 &nbsp; • &nbsp; At 255 &nbsp;%3")
        .arg(label, indicator(low), indicator(high));
}

QVariantList scopeHeights(const Histogram& h, int channel, bool log) {
    auto value = [&](int c, int i) { return log ? std::log1p(double(h.bins[c][i])) : double(h.bins[c][i]); };
    double top = 0;
    for (int c = 0; c < 3; ++c)
        if (channel < 0 || c == channel)
            for (int i = 0; i < 256; ++i) top = std::max(top, value(c, i));
    QVariantList out;
    for (int c = 0; c < 3; ++c) {
        QVariantList row;
        if ((channel < 0 || c == channel) && top > 0)
            for (int i = 0; i < 256; ++i) row.append(value(c, i) / top);
        out.append(QVariant(row));
    }
    return out;
}

QRect inspectorBox(QSize image, QSizeF pane, double dpr, int zoom, QPointF& centre) {
    const double scale = dpr / zoom;
    int origin[2], extent[2];
    const int dims[2] = {image.width(), image.height()};
    const double view[2] = {pane.width(), pane.height()};
    double* c[2] = {&centre.rx(), &centre.ry()};
    for (int a = 0; a < 2; ++a) {
        const int n = std::min(dims[a], std::max(1, int(view[a] * scale)));
        *c[a] = std::clamp(*c[a], n / 2., dims[a] - n / 2.);
        origin[a] = int(std::nearbyint(*c[a] - n / 2.));  // Python round: half to even (FE_TONEAREST)
        extent[a] = n;
    }
    return {origin[0], origin[1], extent[0], extent[1]};
}

QImage amplifiedDifference(const QImage& a, const QImage& b) {
    const QImage x = a.convertToFormat(QImage::Format_RGB888), y = b.convertToFormat(QImage::Format_RGB888);
    QImage out(x.size(), QImage::Format_RGB888);
    for (int r = 0; r < x.height(); ++r) {
        const uchar *p = x.constScanLine(r), *q = y.constScanLine(r);
        uchar* o = out.scanLine(r);
        for (int i = 0; i < x.width() * 3; ++i) o[i] = uchar(std::clamp(128 + 8 * (q[i] - p[i]), 0, 255));
    }
    return out;
}

double rmsChange(const QImage& a, const QImage& b) {
    const QImage x = a.convertToFormat(QImage::Format_RGB888), y = b.convertToFormat(QImage::Format_RGB888);
    double sum = 0;
    for (int r = 0; r < x.height(); ++r) {
        const uchar *p = x.constScanLine(r), *q = y.constScanLine(r);
        for (int i = 0; i < x.width() * 3; ++i) sum += double(q[i] - p[i]) * (q[i] - p[i]);
    }
    return std::sqrt(sum / std::max<qint64>(1, qint64(x.width()) * x.height() * 3));
}

// --- GrainInspector ---

GrainInspector::GrainInspector(QObject* parent) : QObject(parent) { pool_.setMaxThreadCount(1); }

GrainInspector::~GrainInspector() {
    close();
    pool_.waitForDone();
}

void GrainInspector::start(std::shared_ptr<const Rgb8> source, const Settings& grade, int frame, int span, const QString& kind) {
    close();
    {
        std::lock_guard g(lock_);
        pair_[0] = pair_[1] = shown_[0] = shown_[1] = {};
    }
    centre_ = {source->width / 2., source->height / 2.};
    const int job = job_;
    std::string stock = "Digital base";
    if (const int i = grade.integer("Stock"); i > 0) {
        const auto& stocks = appStocks();
        if (i <= int(stocks.size())) stock = stocks[i - 1].name;
    }
    title_ = QString::fromStdString(stock);
    kind_ = QString("%1   /   %2 × %3").arg(kind).arg(source->width).arg(source->height);
    const int iso = 50 * grade.integer("Grain ISO") ? 50 * grade.integer("Grain ISO") : grade.integer("profile.iso", 200);
    info_ = QString("ISO %1    Grain %2    Scale %3    Color %4    Seed %5")
                .arg(iso)
                .arg(grade.integer("Grain"))
                .arg(grade.integer("Size"))
                .arg(grade.integer("Chroma"))
                .arg(grade.integer("Seed"));
    note_ = grade.integer("Grain") ? "The comparison uses physical grain and leaves your edit unchanged."
                                   : "Grain is zero. Increase Grain in Texture to see the effect.";
    metrics_ = "Rendering both versions…";
    emit changed();
    pool_.start([this, job, source, grade, frame, span] {
        QImage out[2];
        QString error;
        try {
            FrameInfo f;
            f.frame = frame;
            f.span = span;
            const Graph graph(renderBackend());
            const double amounts[2] = {0, grade.number("Grain")};
            for (int i = 0; i < 2; ++i) {
                if (job != job_) return;  // PairRender.cancel
                out[i] = toQImage(graph.run8(*source, grade.with("Physical", 1).with("Grain", amounts[i]), f));
            }
        } catch (const std::exception& e) {
            error = e.what();
        }
        QMetaObject::invokeMethod(this, [this, job, error, a = out[0], b = out[1]] {
            if (job != job_) return;
            if (!error.isEmpty()) {
                metrics_ = "Could not inspect this frame. " + error;
                emit changed();
                return;
            }
            updatePair(a, b);
        }, Qt::QueuedConnection);
    });
}

void GrainInspector::updatePair(const QImage& without, const QImage& with) {
    {
        std::lock_guard g(lock_);
        pair_[0] = without;
        pair_[1] = with;
    }
    redraw();
}

void GrainInspector::close() {
    ++job_;
    pool_.clear();
}

void GrainInspector::setZoomIndex(int i) {
    zoomIndex_ = std::clamp(i, 0, 2);
    redraw();
    emit changed();
}

void GrainInspector::setDifference(bool on) {
    difference_ = on;
    redraw();
    emit changed();
}

void GrainInspector::setDpr(double d) {
    dpr_ = d > 0 ? d : 1;
    redraw();
    emit changed();
}

void GrainInspector::pan(double dx, double dy) {
    const double k = dpr_ / (1 << zoomIndex_);
    centre_ += QPointF(dx, dy) * k;
    redraw();
}

void GrainInspector::recenter() {
    if (!ready()) return;
    centre_ = {pair_[0].width() / 2., pair_[0].height() / 2.};
    redraw();
}

QString GrainInspector::rightTitle() const {
    return difference_ ? "Difference ×8   /   Gray = unchanged" : "Physical grain";
}

QImage GrainInspector::pane(int i) const {
    std::lock_guard g(lock_);
    return shown_[i];
}

void GrainInspector::redraw() {
    if (!ready()) return;
    box_ = inspectorBox(pair_[0].size(), QSizeF(paneWidth, paneHeight), dpr_, 1 << zoomIndex_, centre_);
    const QImage a = pair_[0].copy(box_), b = pair_[1].copy(box_);
    rms_ = rmsChange(a, b);
    {
        std::lock_guard g(lock_);
        shown_[0] = a;
        shown_[1] = difference_ ? amplifiedDifference(a, b) : b;
    }
    metrics_ = QString("Crop %1 × %2   /   X %3   Y %4    •    RMS change %5 RGB levels (0–255)")
                   .arg(box_.width())
                   .arg(box_.height())
                   .arg(box_.x())
                   .arg(box_.y())
                   .arg(QString::asprintf("%.2f", rms_));
    ++generation_;  // new image URLs
    emit changed();
}

// --- Viewer ---

Viewer::Viewer(QObject* parent) : QObject(parent) { pool_.setMaxThreadCount(1); }

Viewer::~Viewer() {
    ++request_;
    pool_.clear();
    pool_.waitForDone();
}

void Viewer::setSource(Rgb8 proxy, const Settings& grade, int frame, int span, Rgb8 full, bool welcome) {
    welcome_ = welcome;
    full_ = full.width ? std::make_shared<const Rgb8>(std::move(full)) : nullptr;
    grade_ = grade;
    compare_ = Graded;  // main.Desk.load unchecks Original
    fit_ = true;
    hasScope_ = false;  // scopes.clear until the new preview arrives
    emit compareChanged();
    emit scopeChanged();
    setFrame(std::move(proxy), frame, span);
}

QImage Viewer::sourceImage() const { return toQImage(Rgb8(*proxy_)); }

void Viewer::setFrame(Rgb8 next, int frame, int span) {
    proxy_ = std::make_shared<const Rgb8>(std::move(next));
    developed_.reset();
    const Rgb8& proxy = *proxy_;
    frame_ = frame;
    span_ = span;
    emit sourceChanged();
    const double longSide = std::max(proxy.width, proxy.height);
    const double k = span > 0 && longSide > 0 ? span / longSide : 1;
    // Rounded proxy dimensions can be several source pixels off on large photos.
    size_ = full_ ? QSize(full_->width, full_->height)
                  : QSize(int(std::lround(proxy.width * k)), int(std::lround(proxy.height * k)));
    place(fit_ ? QPointF(size_.width() / 2., size_.height() / 2.) : centre_, true);
}

void Viewer::setGrade(const Settings& grade) {
    if (proxy_->width && grade.numbers() == grade_.numbers() && grade.texts() == grade_.texts()) return;
    grade_ = grade;
    developed_.reset();
    render(true);
}

void Viewer::setDeveloped(std::shared_ptr<const Rgb8> picture) {
    developed_ = std::move(picture);
    render();
}

void Viewer::render(bool quick) {
    const int job = ++request_;
    pool_.clear();  // latest only: a queued request is replaced, a running one is dropped on arrival
    if (proxy_->width == 0) done_ = job, ++generation_;
    emit imageChanged();
    if (proxy_->width == 0) return;
    FrameInfo f;
    f.frame = frame_;
    f.span = span_;
    pool_.start([this, job, quick = quick && useFull_, proxy = proxy_, source = useFull_ ? full_ : proxy_, developed = developed_, grade = grade_, f, welcome = welcome_] {
        QString error;
        QString label = QString::fromLatin1(cpuLabel);
        const auto show = [&](Pair p, bool last) {
            QMetaObject::invokeMethod(this, [this, job, p = std::move(p), error, label, last] {
                if (job != request_) return;
                if (rendererName_ != label) {
                    rendererName_ = label;
                    emit rendererChanged();
                }
                {
                    std::lock_guard g(lock_);
                    graded_ = p.graded;
                    original_ = p.original;
                }
                std::copy(std::begin(p.scopes), std::end(p.scopes), scopes_);
                ++generation_;
                if (last) done_ = job;
                error_ = error;
                measure();
                emit imageChanged();
            }, Qt::QueuedConnection);
        };
        Pair pair;
        try {
            // GPU discovery takes the render lock and can block behind shader compilation.
            // Keep it on the worker. A cold start only needs the built-in chart.
            const Backend backend = welcome ? Backend::Cpu : renderBackend();
            if (backend == Backend::Vulkan) {
                try { label = QString::fromStdString(backendLabel(backendFromEnv())); }
                catch (const std::exception&) { /* Graph can retry the render on the CPU. */ }
            }
            const Graph graph(backend);
            const auto render = [&](const std::shared_ptr<const Rgb8>& from) {
                Pair p;
                // The original changes only with the photo and its input space.
                auto& kept = kept_[from != proxy];
                const int space = grade.integer("Input space");
                if (kept.source != from || kept.space != space) {
                    kept = {from, space, space ? toQImage(InputSpaceStage().apply(toImage(*from), grade, f)) : toQImage(Rgb8(*from)), {}};
                    kept.scope = ::histogram(kept.image);
                }
                p.original = kept.image, p.scopes[1] = kept.scope;
                p.graded = toQImage(developed ? Rgb8(*developed) : graph.run8(*from, grade, f));
                p.scopes[0] = ::histogram(p.graded);
                return p;
            };
            if (quick) {
                show(render(proxy), false);
                // A photo takes far longer than its proxy: start on it once the slider rests.
                for (int i = 0; i < 24 && job == request_; ++i) QThread::msleep(5);
                if (job != request_) return;
            }
            pair = render(source);
        } catch (const std::exception& e) {
            error = *e.what() ? e.what() : "Could not render preview";
            pair = {};
        }
        show(std::move(pair), true);
    });
}

void Viewer::measure() {
    const bool original = compare_ == Original;
    hasScope_ = !(original ? original_ : graded_).isNull();
    if (hasScope_) histogram_ = scopes_[original];
    emit scopeChanged();
}

QImage Viewer::image(bool original) const {
    std::lock_guard g(lock_);
    return original ? original_ : graded_;
}

void Viewer::place(QPointF centre, bool newFrame) {
    if (fit_) zoom_ = fitZoom(size_, viewport_);
    centre_ = clampCentre(centre, size_, viewport_, zoom_);
    // Keep fit inexpensive. Once zoom reveals details absent from the proxy, develop
    // the original and grade together. Panning reuses the same aligned pair. Apply
    // the inspector's 24 MP memory limit, and keep video on the decoded proxy.
    const bool detail = !fit_ && full_ && qint64(full_->width) * full_->height <= 24000000 &&
                        (full_->width > proxy_->width || full_->height > proxy_->height) &&
                        (full_->width * zoom_ * dpr_ > proxy_->width || full_->height * zoom_ * dpr_ > proxy_->height);
    if (newFrame || detail != useFull_) {
        useFull_ = detail;
        render();
    }
    emit viewChanged();
}

void Viewer::setViewport(QSizeF v) {
    if (v == viewport_) return;
    viewport_ = v;
    place(centre_);
}

void Viewer::setDpr(double d) {
    if (!(d > 0) || !std::isfinite(d) || d == dpr_) return;
    if (!fit_) zoom_ *= dpr_ / d;  // retain physical zoom when moving between displays
    dpr_ = d;
    inspector_.setDpr(dpr_);
    place(centre_);
}

QRectF Viewer::imageRect() const { return placement(centre_, size_, viewport_, zoom_); }

void Viewer::fitView() {
    fit_ = true;
    place({size_.width() / 2., size_.height() / 2.});
}

void Viewer::actualSize() {
    fit_ = false;
    zoom_ = 1 / dpr_;
    place(centre_);
}

void Viewer::zoomBy(double factor, double x, double y) {
    if (size_.isEmpty() || viewport_.isEmpty() || !(factor > 0) || !std::isfinite(factor) ||
        !std::isfinite(x) || !std::isfinite(y)) return;
    const double fit = fitZoom(size_, viewport_);
    const double next = std::clamp(zoom_ * factor, std::min(.02 / dpr_, fit), std::max(32. / dpr_, fit * 2));
    if (next == zoom_) return;
    const QPointF c = zoomAround(centre_, viewport_, zoom_, next, {x, y});
    fit_ = false;
    zoom_ = next;
    place(c);
}

void Viewer::pan(double dx, double dy) {
    const auto c = clampCentre(centre_ - QPointF(dx, dy) / zoom_, size_, viewport_, zoom_);
    if (c == centre_) return;  // a click or a drag on a fitted image should retain Fit
    fit_ = false;
    place(c);
}

void Viewer::setCompare(int c) {
    c = std::clamp(c, 0, 2);
    if (c == compare_) return;
    compare_ = c;
    emit compareChanged();
    measure();  // the scope follows what the canvas shows
}

void Viewer::setSplit(double s) {
    split_ = std::clamp(s, 0., 1.);
    emit compareChanged();
}

void Viewer::setChannel(int c) {
    channel_ = std::clamp(c, -1, 2);
    emit scopeChanged();
}

void Viewer::setLog(bool on) {
    log_ = on;
    emit scopeChanged();
}

void Viewer::setLevel(int l) {
    level_ = std::clamp(l, -1, 255);
    emit scopeChanged();
}

QString Viewer::readout() const { return scopeReadout(histogram(), channel_, level_); }

QVariantList Viewer::scope() const { return hasScope_ ? scopeHeights(histogram_, channel_, log_) : QVariantList(); }

void Viewer::inspectGrain() {
    if (proxy_->width == 0) return;
    if (!full_)  // video: the preview frame at the preview's exposure index and grain scale
        return inspector_.start(proxy_, grade_, frame_, span_, QString("Video preview   /   Frame %1").arg(frame_));
    // 1.0 limit with the native core: above 24 MP the preview stands in for the photo.
    if (qint64(full_->width) * full_->height > 24000000)
        return inspector_.start(proxy_, grade_, 0, span_, "Large photo preview");
    inspector_.start(full_, grade_, 0, std::max(full_->width, full_->height), "Full-resolution photo");
}

QImage ViewerImages::requestImage(const QString& id, QSize* size, const QSize&) {
    const QString kind = id.section('/', 0, 0);
    QImage out = kind == "graded"     ? viewer->image(false)
                 : kind == "original" ? viewer->image(true)
                 : kind == "inspect0" ? viewer->inspector()->pane(0)
                 : kind == "inspect1" ? viewer->inspector()->pane(1)
                                      : QImage();
    if (size) *size = out.size();
    return out;
}
