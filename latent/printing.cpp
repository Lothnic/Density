#include "printing.h"
#include <OpenImageIO/filesystem.h>
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <random>
#include <stdexcept>
#include "colour.h"
#include "disk.h"
#include "emulsion.h"
#include "guest.h"
#include "negativefile.h"

namespace latent {
namespace {
namespace fs = std::filesystem;

constexpr float grey = .18f;
using Four = std::array<float, 4>;  // three colours and padding

// Three values on a grid over three others, between its points along the edges of tetrahedra.
template <int nodes>
struct Grid {
    float low, high;
    std::vector<Four> at = std::vector<Four>(size_t(nodes) * nodes * nodes);

    template <class F>
    void fill(const F& f) {
        const float step = (high - low) / (nodes - 1);
#pragma omp parallel for
        for (int a = 0; a < nodes; ++a)
            for (int b = 0; b < nodes; ++b)
                for (int c = 0; c < nodes; ++c) {
                    const Vec3 v = f(Vec3{low + a * step, low + b * step, low + c * step});
                    at[(size_t(a) * nodes + b) * nodes + c] = {v[0], v[1], v[2], 0};
                }
    }
    bool holds(const Four& v) const {
        return v[0] >= low && v[0] <= high && v[1] >= low && v[1] <= high && v[2] >= low && v[2] <= high;
    }
    Four operator()(const Four& v) const {  // v must be inside
        const float scale = (nodes - 1) / (high - low);
        int i[3];
        float f[3];
        for (int c = 0; c < 3; ++c) {
            const float x = (v[c] - low) * scale;
            i[c] = std::min(int(x), nodes - 2), f[c] = x - i[c];
        }
        // From the near corner to the far one, along the longest way first.
        constexpr int stride[3] = {nodes * nodes, nodes, 1};
        int a = 0, b = 1, c = 2;
        if (f[a] < f[b]) std::swap(a, b);
        if (f[b] < f[c]) std::swap(b, c);
        if (f[a] < f[b]) std::swap(a, b);
        const Four* p = &at[size_t(i[0]) * stride[0] + size_t(i[1]) * stride[1] + size_t(i[2])];
        const Four &p1 = p[stride[a]], &p2 = p[stride[a] + stride[b]], &p3 = p[stride[0] + stride[1] + stride[2]];
        const float w0 = 1 - f[a], w1 = f[a] - f[b], w2 = f[b] - f[c], w3 = f[c];
        Four out;
        for (int k = 0; k < 4; ++k) out[k] = p[0][k] * w0 + p1[k] * w1 + p2[k] * w2 + p3[k] * w3;
        return out;
    }
};

// The two slow steps of one film, made once; every adjustment acts between them. Outside the grids, which is rare,
// the film and the paper are asked directly. test_printing measures the error.
struct Tables {
    Grid<65> light{0, 4};      // density to stops from grey: nearly straight
    Grid<129> paper{-10, 10};  // stops from grey to display sRGB
};
Vec3 stops(Film film, const Vec3& density) {
    Vec3 l = printLight(film, density);
    for (float& v : l) v = std::log2(std::max(v, 1e-12f) / grey);
    return l;
}
Vec3 display(Film film, const Vec3& stops) {
    Vec3 l;
    for (int c = 0; c < 3; ++c) l[c] = grey * std::exp2(stops[c]);
    l = paper(film, l);
    for (float& v : l) v = encode(v);
    return l;
}
std::shared_ptr<const Tables> tables(Film film) {
    static std::mutex lock;
    static std::array<std::shared_ptr<const Tables>, 2> made;
    const std::lock_guard hold(lock);
    auto& mine = made.at(size_t(film));
    if (mine) return mine;
    display(film, stops(film, {}));  // a film that cannot be printed says so here, not inside a parallel loop
    auto t = std::make_shared<Tables>();
    t->light.fill([&](const Vec3& d) { return stops(film, d); });
    t->paper.fill([&](const Vec3& s) { return display(film, s); });
    return mine = t;
}

// How far the ends of each adjustment go.
constexpr float opening = 1.5f;                   // brightness: stops of printing light
constexpr float grade = .75f, reach = 2.5f;       // contrast: 2^grade times the slope at grey, fading over `reach` stops
constexpr float filter[3] = {.45f, 0, -.55f};     // warmth: stops of each colour

// Between the light and the paper, in stops from grey.
struct Darkroom {
    float light[3];  // added to each colour
    float slope;     // at grey
    // A harder grade is steeper around grey and as steep as before far from it, so highlights and shadows are moved
    // but never pressed flat; the paper's own shoulder does the rest.
    float operator()(int c, float s) const {
        s += light[c];
        return s + (slope - 1) * reach * std::tanh(s / reach);
    }
};
Darkroom darkroom(Film film, const Adjust& a) {
    const float b = float(a.brightness) * opening;
    Darkroom d{{b, b, b}, std::exp2(float(a.contrast) * grade)};
    if (a.warmth == 0) return d;
    // Filters take light away: open up until grey is as bright on the paper as without them.
    const auto bright = [&](const Darkroom& x) {
        const Vec3 v = display(film, {x(0, 0), x(1, 0), x(2, 0)});
        return .2126f * decode(v[0]) + .7152f * decode(v[1]) + .0722f * decode(v[2]);
    };
    const float wanted = bright(d);
    float low = -1, high = 1;
    for (int i = 0; i < 20; ++i) {
        const float more = (low + high) / 2;
        for (int c = 0; c < 3; ++c) d.light[c] = b + more + float(a.warmth) * filter[c];
        (bright(d) < wanted ? low : high) = more;
    }
    return d;
}

// A film that hands over a finished picture: printed straight it is that picture, value for value. The adjustments act on its
// light as they do on real film's, without a paper to round the ends.
template <class Put>
void printGuest(const Image& density, Film film, const Adjust& a, const Put& put) {
    const bool straight = a.brightness == 0 && a.contrast == 0 && a.warmth == 0;
    const float b = float(a.brightness) * opening, w = float(a.warmth);
    const float grey = -std::log2(.2126f * std::exp2(w * filter[0]) + .7152f + .0722f * std::exp2(w * filter[2]));  // keeps its brightness
    const Darkroom d{{b + grey + w * filter[0], b + grey, b + grey + w * filter[2]}, std::exp2(float(a.contrast) * grade)};
    // 8-bit values, and what lies between them in smaller sizes: a table for each colour.
    constexpr int steps = 4096;
    std::vector<float> table(straight ? 0 : size_t(steps + 1) * 3);
    for (size_t i = 0; i < table.size(); ++i) {
        const float light = through(film, float(i / 3) / steps);
        table[i] = light <= 0 ? 0 : std::clamp(encode(latent::grey * std::exp2(d(int(i % 3), std::log2(light / latent::grey)))), 0.f, 1.f);
    }
    const int64_t n = int64_t(density.data.size());
#pragma omp parallel for schedule(static)
    for (int64_t i = 0; i < n; ++i) {
        const float v = density.data[size_t(i)] > 0 ? std::min(density.data[size_t(i)], 1.f) : 0;  // NaN: 0
        if (straight) {
            put(size_t(i), std::min(v * (256.f / 255), 1.f));
            continue;
        }
        const float x = v * steps;
        const int k = std::min(int(x), steps - 1);
        const float *t = &table[size_t(k) * 3 + size_t(i % 3)];
        put(size_t(i), t[0] + (t[3] - t[0]) * (x - k));
    }
}

// put(index of the value, display sRGB 0..1) for every value of the picture.
template <class Put>
void print(const Image& density, Film film, const Adjust& a, const Put& put) {
    check(a);
    if (guest(film)) return printGuest(density, film, a, put);
    const std::shared_ptr<const Tables> t = tables(film);
    const Darkroom d = darkroom(film, a);
    // tanh is slow: the bend that contrast adds, by stops from `first`.
    constexpr int steps = 2048;
    constexpr float first = -24, perStop = steps / 48.f;
    std::array<float, steps + 1> bend;
    for (int i = 0; i <= steps; ++i) bend[i] = Darkroom{{}, d.slope}(0, first + i / perStop) - (first + i / perStop);
    const int64_t n = int64_t(density.data.size() / 3);
#pragma omp parallel for schedule(static)
    for (int64_t p = 0; p < n; ++p) {
        const float* v = &density.data[size_t(p) * 3];
        Four s;
        for (int c = 0; c < 3; ++c) s[c] = v[c] > 0 ? v[c] : 0;  // NaN: 0
        s[3] = 0;
        if (t->light.holds(s)) {
            s = t->light(s);
        } else {
            const Vec3 l = stops(film, {s[0], s[1], s[2]});
            s = {l[0], l[1], l[2], 0};
        }
        for (int c = 0; c < 3; ++c) {
            s[c] += d.light[c];
            const float x = std::clamp((s[c] - first) * perStop, 0.f, steps - .01f);
            const int i = int(x);
            s[c] += bend[i] + (bend[i + 1] - bend[i]) * (x - i);
        }
        if (t->paper.holds(s)) {
            s = t->paper(s);
        } else {
            const Vec3 l = display(film, {s[0], s[1], s[2]});
            s = {l[0], l[1], l[2], 0};
        }
        for (int c = 0; c < 3; ++c) put(size_t(p) * 3 + c, s[c]);
    }
}

std::FILE* create(const fs::path& path) {  // only a file that is not there yet
#ifdef _WIN32
    return _wfopen(path.c_str(), L"w+bx");
#else
    return std::fopen(path.c_str(), "w+bx");
#endif
}
[[noreturn]] void refuse(int error, const fs::path& target) {
    const fs::path folder = target.parent_path();
    if (error == EEXIST) throw std::runtime_error(disk::name(target) + " already exists.");
    if (error == ENOSPC
#ifdef EDQUOT
        || error == EDQUOT
#endif
    ) throw std::runtime_error("The disk is full: " + disk::name(target) + " could not be saved.");
    if (error == ENOENT || error == ENOTDIR) throw std::runtime_error("The folder for " + disk::name(target) + " is not there any more.");
    if (error == EACCES || error == EPERM || error == EROFS)
        throw std::runtime_error("Density may not save files in the folder " + disk::name(folder.has_filename() ? folder : folder.parent_path()) + ".");
    throw std::runtime_error(disk::name(target) + " could not be saved.");
}

// The file being written, beside its target under another name until it is whole; gone if it never is. The encoders see
// every write succeed, because libjpeg ends the program when one does not: finish() is where a full disk shows.
class Draft : public OIIO::Filesystem::IOProxy {
public:
    Draft(const fs::path& target, bool replace) : IOProxy("", Write), target_(target), replace_(replace) {
        if (std::error_code ec; !replace && fs::exists(fs::symlink_status(target, ec))) refuse(EEXIST, target);
        std::random_device random;
        for (int i = 0; i < 100 && !file_; ++i) {
            path_ = target.parent_path() / (".latent-" + std::to_string(random()) + ".part");
            file_ = create(path_);
            if (!file_ && errno != EEXIST) break;
        }
        if (!file_) refuse(errno, target);
    }
    ~Draft() override {
        if (file_) std::fclose(file_);
        std::error_code ec;
        fs::remove(path_, ec);
    }
    const char* proxytype() const override { return "latent"; }
    bool opened() const override { return true; }
    void close() override {}
    int64_t tell() override { return at_; }
    bool seek(int64_t to) override { return at_ = to, true; }
    size_t size() const override { return size_t(size_); }
    size_t read(void* to, size_t n) override {
        if (!go()) return 0;
        n = std::fread(to, 1, n, file_);
        at_ += int64_t(n), place_ = -1;  // C wants a seek between a read and a write
        return n;
    }
    size_t write(const void* from, size_t n) override {
        if (!error_ && go() && std::fwrite(from, 1, n, file_) != n) fail();
        at_ += int64_t(n), place_ = at_, size_ = std::max(size_, at_);
        return n;
    }
    bool failed() const { return error_ != 0; }
    void finish() {
        if (std::fclose(file_) != 0) fail();
        file_ = nullptr;
        if (error_) refuse(error_, target_);
        disk::flush(path_);
        std::error_code ec;
        if (!replace_) disk::moveNew(path_, target_);
        else if (fs::rename(path_, target_, ec); ec) throw std::runtime_error(disk::name(target_) + " could not be replaced. Another program may have it open.");
        disk::flushFolder(target_.parent_path());
    }

private:
    void fail() { if (!error_) error_ = errno ? errno : EIO; }
    bool go() {
        if (at_ == place_) return true;
#ifdef _WIN32
        const bool ok = _fseeki64(file_, at_, SEEK_SET) == 0;
#else
        const bool ok = fseeko(file_, off_t(at_), SEEK_SET) == 0;
#endif
        if (ok) place_ = at_;
        else fail();
        return ok;
    }
    fs::path target_, path_;
    const bool replace_;
    std::FILE* file_ = nullptr;
    int64_t at_ = 0, place_ = 0, size_ = 0;
    int error_ = 0;
};

// Row by row into `target`: rows(y, count) gives `count` rows from y on as Rgb8 or Image.
template <class Rows>
void write(const fs::path& target, SaveAs as, int width, int height, int quality, int strip, bool replace, const Rows& rows) {
    if (width <= 0 || height <= 0) throw std::invalid_argument("The picture is empty");
    const bool jpeg = as == SaveAs::Jpeg;
    if (jpeg && std::max(width, height) > 65500)  // libjpeg's own limit; past it, it crashes
        throw std::runtime_error("This picture is too large for a JPEG; a TIFF can hold it.");
    static const std::vector<uint8_t> profile = iccProfile("sRGB");
    Draft file(target, replace);
    {
        const auto out = OIIO::ImageOutput::create(jpeg ? "jpeg" : "tiff");
        if (!out) throw std::runtime_error("This copy of Density cannot write that kind of picture.");
        const auto type = jpeg ? OIIO::TypeDesc::UINT8 : OIIO::TypeDesc::UINT16;
        OIIO::ImageSpec spec(width, height, 3, type);
        spec.attribute("ICCProfile", OIIO::TypeDesc(OIIO::TypeDesc::UINT8, int(profile.size())), profile.data());
        spec.attribute("Compression", jpeg ? "jpeg:" + std::to_string(quality) : "none");
        if (jpeg) spec.attribute("jpeg:subsampling", "4:4:4");
        else spec.attribute("DateTime", "");  // left out, OpenImageIO writes the time
        bool ok = out->set_ioproxy(&file) && out->open(jpeg ? "print.jpg" : "print.tif", spec);
        for (int y = 0; ok && !file.failed() && y < height;) {
            const int count = std::min(strip, height - y);
            const auto part = rows(y, count);
            using Value = typename std::decay_t<decltype(part.data)>::value_type;
            ok = out->write_scanlines(y, y + count, 0, OIIO::BaseTypeFromC<Value>::value, part.data.data());
            y += count;
        }
        ok = out->close() && ok;
        if (!ok && !file.failed()) throw std::runtime_error(disk::name(target) + " could not be saved: " + out->geterror());
    }
    file.finish();
}
}  // namespace

void check(const Adjust& a) {
    for (double v : {a.brightness, a.contrast, a.warmth})
        if (!(v >= -1 && v <= 1)) throw std::invalid_argument("Brightness, contrast and warmth must be between -1 and 1");
    const Crop& c = a.crop;
    constexpr double slack = 1e-6;  // sums of rounded fractions
    if (!(c.x >= -slack && c.y >= -slack && c.width > 0 && c.height > 0 && c.x + c.width <= 1 + slack && c.y + c.height <= 1 + slack))
        throw std::invalid_argument("The crop must lie inside the picture");
}

Rgb8 printPicture(const Image& density, Film film, const Adjust& a) {
    Rgb8 out(density.width, density.height);
    print(density, film, a, [&](size_t i, float v) { out.data[i] = uint8_t(v * 255 + .5f); });
    return out;
}

Image printPicture16(const Image& density, Film film, const Adjust& a) {
    Image out(density.width, density.height);
    print(density, film, a, [&](size_t i, float v) { out.data[i] = v; });
    return out;
}

namespace {
// Mean of each value over `size` x `size` points around it, counting only points with weight.
void soften(Image& x, const std::vector<float>& weight, int size) {
    const int w = x.width, h = x.height, before = size / 2;
    std::vector<float> all = weight;
#pragma omp parallel for
    for (int64_t p = 0; p < int64_t(all.size()); ++p)
        for (int c = 0; c < 3; ++c) x.data[size_t(p) * 3 + c] *= all[size_t(p)];
    const auto along = [&](std::vector<float>& v, int channels, bool rows) {
        const int n = rows ? w : h, lines = rows ? h : w;
#pragma omp parallel for
        for (int l = 0; l < lines; ++l) {
            std::vector<double> sum(size_t(n) + 1);
            for (int c = 0; c < channels; ++c) {
                const auto at = [&](int i) -> float& { return v[(rows ? size_t(l) * w + i : size_t(i) * w + l) * channels + c]; };
                for (int i = 0; i < n; ++i) sum[size_t(i) + 1] = sum[size_t(i)] + at(i);
                for (int i = 0; i < n; ++i) at(i) = float(sum[size_t(std::min(i - before + size, n))] - sum[size_t(std::max(i - before, 0))]);
            }
        }
    };
    for (bool rows : {true, false}) along(x.data, 3, rows), along(all, 1, rows);
#pragma omp parallel for
    for (int64_t p = 0; p < int64_t(all.size()); ++p)
        for (int c = 0; c < 3; ++c) x.data[size_t(p) * 3 + c] /= std::max(all[size_t(p)], 1e-3f);
}
}  // namespace

Rgb8 printCloseUp(const Image& density, Film film, const Adjust& a, double points, const std::vector<uint8_t>& seen) {
    const int size = int(std::lround(std::min(points, 1e6)));
    if (size <= 1) return printPicture(density, film, a);
    const int64_t n = int64_t(density.data.size());
    std::vector<float> weight(size_t(n / 3), 1.f);
    for (size_t p = 0; p < seen.size() && p < weight.size(); ++p) weight[p] = seen[p] ? 1.f : 0.f;
    Image pixels = density, fine = printPicture16(density, film, a);
#pragma omp parallel for
    for (int64_t i = 0; i < n; ++i) pixels.data[size_t(i)] = std::pow(10.f, -pixels.data[size_t(i)]), fine.data[size_t(i)] = decode(fine.data[size_t(i)]);
    soften(pixels, weight, size);  // what the negative's pixels hold: light, averaged
#pragma omp parallel for
    for (int64_t i = 0; i < n; ++i) pixels.data[size_t(i)] = -std::log10(std::max(pixels.data[size_t(i)], 1e-9f));
    const Image wanted = printPicture16(pixels, film, a);
    Image reads = fine;
    soften(reads, weight, size);
    Rgb8 out(density.width, density.height);
#pragma omp parallel for
    for (int64_t i = 0; i < n; ++i) {
        const float gain = (decode(wanted.data[size_t(i)]) + 1e-5f) / (reads.data[size_t(i)] + 1e-5f);
        out.data[size_t(i)] = uint8_t(encode(fine.data[size_t(i)] * gain) * 255 + .5f);
    }
    return out;
}

Rgb8 negativePicture(const Image& density, Film film, bool grey) {
    lightTable(film, {});  // throws here if it must
    Rgb8 out(density.width, density.height);
    const int64_t n = int64_t(density.data.size() / 3);
#pragma omp parallel for schedule(static)
    for (int64_t p = 0; p < n; ++p) {
        const float* d = &density.data[size_t(p) * 3];
        const Vec3 v = lightTable(film, {d[0], d[1], d[2]}, grey);
        for (int c = 0; c < 3; ++c) out.data[size_t(p) * 3 + c] = uint8_t(encode(v[c]) * 255 + .5f);
    }
    return out;
}

Pixels cropped(const Crop& c, int width, int height) {
    Pixels p;
    const auto side = [](double from, double size, int all, int& start, int& count) {
        start = std::clamp(int(std::lround(from * all)), 0, std::max(all - 1, 0));
        count = std::max(std::clamp(int(std::lround((from + size) * all)), 0, all) - start, 1);
    };
    side(c.x, c.width, width, p.x, p.width);
    side(c.y, c.height, height, p.y, p.height);
    return p;
}

void savePrint(const fs::path& negative, const Adjust& a, SaveAs as, const fs::path& target, bool replace) {
    check(a);
    const NegativeInfo info = readInfo(negative);
    const Pixels crop = cropped(a.crop, info.width, info.height);
    const auto part = [&](int y, int count) { return readNegative(negative, 0, crop.x, crop.y + y, crop.width, count); };
    constexpr int strip = 512;  // two rows of the file's tiles
    if (as == SaveAs::Jpeg)
        write(target, as, crop.width, crop.height, 96, strip, replace, [&](int y, int count) { return printPicture(part(y, count), info.shot.recipe.film, a); });
    else
        write(target, as, crop.width, crop.height, 0, strip, replace, [&](int y, int count) { return printPicture16(part(y, count), info.shot.recipe.film, a); });
}

void writeJpeg(const fs::path& target, const Rgb8& picture, int quality) {
    if (quality < 1 || quality > 100) throw std::invalid_argument("JPEG quality must be 1 to 100");
    write(target, SaveAs::Jpeg, picture.width, picture.height, quality, picture.height, false, [&](int, int) -> const Rgb8& { return picture; });
}

}  // namespace latent
