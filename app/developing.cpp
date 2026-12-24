#include "developing.h"
#include <QLocale>
#include <algorithm>
#include <cmath>
#include "film/gold.h"
#include "graph.h"

QRgb negativeColour(const float* dye) {
    int v[3];
    for (int c = 0; c < 3; ++c) {
        // The lamp makes clear film (no base at all) white.
        const float light = std::pow(10.f, -(gold::base[size_t(c)] + std::max(dye[c], 0.f)));
        v[c] = std::clamp(int(std::lround(255 * gold::encode(light))), 0, 255);
    }
    return qRgb(v[0], v[1], v[2]);
}

QImage microscopeView(const float* dye, int width, int height) {
    const size_t n = size_t(width) * size_t(height);
    std::vector<float> light(n * 3), peak(n);
    for (size_t p = 0; p < n; ++p) {
        for (size_t c = 0; c < 3; ++c) light[p * 3 + c] = std::pow(10.f, -std::max(dye[p * 3 + c], 0.f));
        peak[p] = std::max({light[p * 3], light[p * 3 + 1], light[p * 3 + 2]});
    }
    if (!n) return {};
    const auto bright = peak.begin() + std::ptrdiff_t(n * 98 / 100);
    std::nth_element(peak.begin(), bright, peak.end());
    const float lamp = 1.f / std::max(*bright, 1e-6f);
    QImage out(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const float* l = &light[(size_t(y) * size_t(width) + size_t(x)) * 3];
            int v[3];
            for (int c = 0; c < 3; ++c) v[c] = std::clamp(int(std::lround(255 * gold::encode(std::min(l[c] * lamp, 1.f)))), 0, 255);
            row[x] = qRgb(v[0], v[1], v[2]);
        }
    }
    return out;
}

namespace {
constexpr int shownSide = 1400;                     // long side of the negative on screen, pixels
constexpr QRgb undeveloped = qRgb(0x5b, 0x4b, 0x42);  // emulsion before the bath: opaque, dull brown
struct Stopped {};
}  // namespace

FilmDeveloper::FilmDeveloper(Desk& desk, GradeModel& grade, Viewer& viewer, QObject* parent)
    : QObject(parent), desk_(desk), grade_(grade), viewer_(viewer) {
    pool_.setMaxThreadCount(1);
    connect(&grade_, &GradeModel::changed, this, [this] {
        emit availableChanged();
        if (!running_ || exporting_) return;
        const Settings now = grade_.graded();
        if (now.numbers() == used_.numbers() && now.texts() == used_.texts()) return;
        cancel();
        emit finished(QStringLiteral("The edit changed, so developing stopped"));
    });
    connect(&desk_, &Desk::opened, this, [this] {
        if (!exporting_) cancel();
        result_.reset();
        emit availableChanged();
    });
}

FilmDeveloper::~FilmDeveloper() {
    ++job_;
    pool_.waitForDone();
}

bool FilmDeveloper::available() const {
    return desk_.hasMedia() && desk_.mediaInfo().still;
}

bool FilmDeveloper::otherFilm() const { return !grade_.goldStock() || grade_.value("Bypass Stock") || grade_.value("Renderer") == 2; }

void FilmDeveloper::allocate(QSize size) {
    full_ = size;
    const QSize s = size.scaled(QSize(shownSide, shownSide).boundedTo(size), Qt::KeepAspectRatio).expandedTo({1, 1});
    negative_ = QImage(s, QImage::Format_RGB32);
    negative_.fill(undeveloped);
    sums_.assign(size_t(s.width()) * s.height() * 3, 0.f);
    counted_.assign(size_t(s.width()) * s.height(), 0);
}

void FilmDeveloper::begin(bool exporting) {
    std::lock_guard g(lock_);
    latest_ = shown_ = {};
    loupe_ = {};
    negative_ = {};
    full_ = {};
    running_ = true, exporting_ = exporting;
    stage_ = QStringLiteral("Exposing the film");
    clock_.invalidate();
    ++generation_;
}

void FilmDeveloper::start() {
    if (running_ || !available()) return;
    grade_.toEveryCrystal();  // part of the edit (undoable), so an export gives the same picture
    const auto source = viewer_.frame();
    used_ = grade_.graded();
    const int job = ++job_;
    result_.reset();
    begin(false);
    {
        std::lock_guard g(lock_);
        allocate({source->width, source->height});
    }
    emit changed();
    pool_.start([this, job, source, grade = used_, media = desk_.mediaPath()] {
        std::shared_ptr<const Rgb8> made;
        QString error;
        try {
            const CrystalWatch watch = [&](const CrystalProgress& t) {
                if (job != job_) throw Stopped{};
                see(job, t);
            };
            FrameInfo f;  // as exportMedia renders a photo
            f.crystals = &watch;
            made = std::make_shared<const Rgb8>(Graph(renderBackend()).run8(*source, grade, f));
        } catch (const Stopped&) {
            return;
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, job, made, error, grade, media] {
            if (job != job_) return;
            running_ = false;
            if (made) {
                result_ = made, resultGrade_ = grade, resultMedia_ = media;
                viewer_.setDeveloped(made);
            }
            emit changed();
            emit finished(made ? QStringLiteral("Developed %1 billion crystals").arg(QLocale().toString(crystals() / 1e9, 'f', 1))
                               : "Developing failed   /   " + error);
        }, Qt::QueuedConnection);
    });
}

void FilmDeveloper::cancel() {
    if (!running_ || exporting_) return;
    ++job_;
    running_ = false;
    emit changed();
}

CrystalWatch FilmDeveloper::exportWatch() {
    if (running_) return {};  // one negative on the screen at a time
    const int job = ++job_;
    begin(true);
    emit changed();
    return [this, job](const CrystalProgress& t) { see(job, t); };
}

void FilmDeveloper::ended() {
    if (!exporting_) return;
    ++job_;
    running_ = exporting_ = false;
    emit changed();
}

std::shared_ptr<const Rgb8> FilmDeveloper::result(const QString& media, const Settings& grade) const {
    const bool same = result_ && media == resultMedia_ && grade.numbers() == resultGrade_.numbers() && grade.texts() == resultGrade_.texts();
    return same ? result_ : nullptr;
}

// Adds a tile to the shown negative, on the engine's thread.
void FilmDeveloper::see(int job, const CrystalProgress& t) {
    std::lock_guard g(lock_);
    if (job != job_) return;
    if (const QSize size(t.fullWidth, t.fullHeight); size != full_) allocate(size);
    const int w = negative_.width(), h = negative_.height();
    const auto column = [&](int x) { return int(qint64(x) * w / full_.width()); };
    const auto line = [&](int y) { return int(qint64(y) * h / full_.height()); };
    for (int j = 0; j < t.height; ++j)
        for (int i = 0; i < t.width; ++i) {
            const size_t p = size_t(line(t.y + j)) * w + column(t.x + i);
            const float* d = t.dye + (size_t(j) * t.width + i) * 3;
            for (int c = 0; c < 3; ++c) sums_[p * 3 + c] += d[c];
            ++counted_[p];
        }
    for (int y = line(t.y); y <= line(t.y + t.height - 1); ++y) {
        QRgb* out = reinterpret_cast<QRgb*>(negative_.scanLine(y));
        for (int x = column(t.x); x <= column(t.x + t.width - 1); ++x) {
            const size_t p = size_t(y) * w + x;
            const float k = 1.f / float(std::max(counted_[p], 1));
            const float mean[3] = {sums_[p * 3] * k, sums_[p * 3 + 1] * k, sums_[p * 3 + 2] * k};
            out[x] = negativeColour(mean);
        }
    }
    if (t.loupe) {
        loupe_ = microscopeView(t.loupe, t.loupeWidth, t.loupeHeight);
        latest_.loupe = t.loupeWidth * t.loupePitch;
    }
    latest_.done = t.done, latest_.crystals = t.crystals, latest_.developed = t.developed;
    latest_.tile = QRectF(double(t.x) / full_.width(), double(t.y) / full_.height(), double(t.width) / full_.width(),
                          double(t.height) / full_.height());
    if (posted_) return;  // the screen has not caught up with the last one
    posted_ = true;
    QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection);
}

void FilmDeveloper::refresh() {
    {
        std::lock_guard g(lock_);
        posted_ = false;
        shown_ = latest_;
    }
    if (!running_) return;
    if (!clock_.isValid()) clock_.start();
    stage_ = shown_.done < 1 ? QStringLiteral("Developing the crystals") : QStringLiteral("Scanning the negative");
    ++generation_;
    emit changed();
}

int FilmDeveloper::secondsLeft() const {
    if (!clock_.isValid() || clock_.elapsed() < 1500 || shown_.done <= 0) return -1;
    return int(std::ceil(clock_.elapsed() / 1000. * (1 - shown_.done) / shown_.done));
}

QImage FilmDeveloper::image(bool loupe) const {
    std::lock_guard g(lock_);
    return (loupe ? loupe_ : negative_).copy();  // the engine goes on drawing in it
}
