#include <OpenImageIO/imageio.h>
#include <fstream>
#include <random>
#include <string>
#include "check.h"
#include "emulsion.h"
#include "negativefile.h"
#include "printing.h"
#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#include <unistd.h>
#endif
using namespace latent;
namespace fs = std::filesystem;

template <class F>
static std::string refused(const F& f) {
    try { f(); } catch (const std::exception& e) { return e.what(); }
    return {};
}
static std::string utf8(const fs::path& p) { const auto s = p.u8string(); return {s.begin(), s.end()}; }
static Image flat(const Vec3& light, int w = 1, int h = 1) {  // a negative that prints as `light`, by bisection on each dye
    Vec3 d{1, 1, 1};
    for (int turn = 0; turn < 40; ++turn)
        for (int c = 0; c < 3; ++c) {
            float low = 0, high = 4;
            for (int i = 0; i < 24; ++i) d[c] = (low + high) / 2, (printLight(Film::Gold, d)[c] < light[c] ? low : high) = d[c];
        }
    Image x(w, h);
    for (size_t i = 0; i < x.data.size(); ++i) x.data[i] = d[i % 3];
    return x;
}
static Vec3 printed(const Image& negative, const Adjust& a) {
    const Image p = printPicture16(negative, Film::Gold, a);
    return {p.data[0], p.data[1], p.data[2]};
}
static float bright(const Vec3& v) { return .2126f * decode(v[0]) + .7152f * decode(v[1]) + .0722f * decode(v[2]); }

static void straight() {  // no adjustment: the film and the paper themselves
    Image d(400, 300);
    std::mt19937 random(5);
    std::uniform_real_distribution<float> any(0, 3.5f), near(-.3f, .3f);
    for (size_t p = 0; p < d.data.size() / 3; ++p) {
        const float grey = any(random);
        for (int c = 0; c < 3; ++c) d.data[p * 3 + c] = p % 2 ? any(random) : std::max(grey + near(random), 0.f);
    }
    d.data[0] = NAN, d.data[3] = -1, d.data[6] = 6;  // outside the tables
    const Image p = printPicture16(d, Film::Gold, {});
    std::vector<float> off(d.data.size());
    for (size_t i = 0; i < off.size() / 3; ++i) {
        Vec3 v{d.data[i * 3], d.data[i * 3 + 1], d.data[i * 3 + 2]};
        for (float& x : v) x = x > 0 ? x : 0;
        const Vec3 l = paper(Film::Gold, printLight(Film::Gold, v));
        for (int c = 0; c < 3; ++c) off[i * 3 + c] = 255 * std::abs(encode(l[c]) - p.data[i * 3 + c]);
    }
    CHECK(off[0] < .5f && off[3] < .5f && off[6] < .01f);
    std::sort(off.begin(), off.end());
    std::printf("  table: 99.9%% within %.2f of 255, worst %.2f\n", off[off.size() * 999 / 1000], off.back());
    CHECK(off[off.size() * 999 / 1000] < .5f);
    const Rgb8 bytes = printPicture(d, Film::Gold, {});
    for (size_t i = 0; i < bytes.data.size(); ++i) CHECK(std::abs(bytes.data[i] - p.data[i] * 255) <= .501f);
}

static void adjusted() {
    const Image grey = flat({.18f, .18f, .18f}), high = flat({1, 1, 1}), low = flat({.02f, .02f, .02f});
    const Vec3 plain = printed(grey, {});
    for (double w : {-1., -.5, .5, 1.})
        for (double k : {-1., 0., 1.}) {
            Adjust a, b;
            a.contrast = b.contrast = k, a.warmth = w;
            const Vec3 v = printed(grey, a), was = printed(grey, b);
            CHECK(std::abs(encode(bright(v)) - encode(bright(was))) < 1.5f / 255);  // grey keeps its brightness
            CHECK((v[0] - was[0]) * w > 0 && (v[2] - was[2]) * w < 0);              // and changes its colour
            CHECK(std::abs(encode(bright(was)) - encode(bright(plain))) < 1.5f / 255);
        }
    Adjust hard, soft;
    hard.contrast = 1, soft.contrast = -1;
    CHECK(bright(printed(high, hard)) > bright(printed(high, {})) && bright(printed(high, soft)) < bright(printed(high, {})));
    CHECK(bright(printed(low, hard)) < bright(printed(low, {})) && bright(printed(low, soft)) > bright(printed(low, {})));
    // Slider steps near 0 are even, and no end turns tones around or into a flat patch.
    float before = 0;
    for (int i = -10; i <= 10; ++i) {
        Adjust a;
        a.brightness = i / 10.;
        const float now = encode(bright(printed(grey, a)));
        if (i > -10) CHECK(now - before > .008f && now - before < .06f);
        before = now;
    }
    Image ramp(300, 1);
    for (int i = 0; i < 300; ++i)
        for (int c = 0; c < 3; ++c) ramp.data[size_t(i) * 3 + c] = .1f + 2.f * i / 299;
    for (double b : {-1., 1.})
        for (double k : {-1., 1.}) {
            Adjust a;
            a.brightness = b, a.contrast = k;
            const Image p = printPicture16(ramp, Film::Gold, a);
            for (int i = 1; i < 300; ++i) CHECK(p.data[size_t(i) * 3 + 1] >= p.data[size_t(i) * 3 - 2] - 1e-4f);
        }
    Adjust bad;
    bad.warmth = 1.1;
    CHECK(!refused([&] { printPicture(grey, Film::Gold, bad); }).empty());
    bad = {}, bad.brightness = NAN;
    CHECK(!refused([&] { check(bad); }).empty());
    bad = {}, bad.crop = {.5, 0, .6, 1};
    CHECK(!refused([&] { check(bad); }).empty());
    // The other film prints, or says why not, as its own functions do.
    CHECK(refused([] { paper(Film::Silver, printLight(Film::Silver, {})); }) == refused([&] { printPicture(grey, Film::Silver, {}); }));
}

static void crops() {
    const auto is = [](const Pixels& p, int x, int y, int w, int h) { return p.x == x && p.y == y && p.width == w && p.height == h; };
    CHECK(is(cropped({}, 640, 480), 0, 0, 640, 480));
    CHECK(is(cropped({.25, .5, .5, .5}, 640, 480), 160, 240, 320, 240));
    CHECK(is(cropped({.999999, 0, .000001, 1}, 10, 10), 9, 0, 1, 10));
    CHECK(is(cropped({0, 0, 1e-9, 1e-9}, 1, 1), 0, 0, 1, 1));
}

struct File { int width, height; OIIO::ImageSpec spec; std::vector<float> data; };
static File open(const fs::path& p) {
    const auto in = OIIO::ImageInput::open(utf8(p));
    CHECK(in);
    File f{in->spec().width, in->spec().height, in->spec(), {}};
    f.data.resize(size_t(f.width) * f.height * 3);
    CHECK(in->read_image(0, 0, 0, 3, OIIO::TypeDesc::FLOAT, f.data.data()));
    return f;
}
static std::string bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static void saved() {
    const fs::path folder = fs::temp_directory_path() / fs::path(u8"latent printing \u00e9\u0939");
    fs::remove_all(folder);
    fs::create_directories(folder);
    const auto files = [&] { return std::distance(fs::directory_iterator(folder), fs::directory_iterator{}); };
    const int w = 530, h = 1200;  // several strips
    Image d(w, h);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
            for (int c = 0; c < 3; ++c) d.data[(size_t(j) * w + i) * 3 + c] = .2f + 1.2f * i / w + .3f * c * j / h;
    const fs::path negative = folder / "a.negative";
    writeNegative(negative, d, {w, h, {}, emulsionVersion, 1, 1});
    Adjust a;
    a.brightness = .2, a.contrast = .3, a.warmth = -.4, a.crop = {.1, .2, .5, .7};
    const Pixels crop = cropped(a.crop, w, h);
    const Image whole = printPicture16(readNegative(negative), Film::Gold, a);
    for (SaveAs as : {SaveAs::Tiff, SaveAs::Jpeg}) {
        const fs::path target = folder / (as == SaveAs::Tiff ? fs::path(u8"\u0939\u093f\u092e.tif") : fs::path(u8"\u0939\u093f\u092e.jpg"));
        savePrint(negative, a, as, target);
        const File f = open(target);
        CHECK(f.width == crop.width && f.height == crop.height);
        CHECK(f.spec.format == (as == SaveAs::Tiff ? OIIO::TypeDesc::UINT16 : OIIO::TypeDesc::UINT8));
        CHECK(f.spec.find_attribute("ICCProfile"));
        double worst = 0;
        for (int j = 0; j < crop.height; ++j)
            for (int i = 0; i < crop.width * 3; ++i)
                worst = std::max(worst, std::abs(double(f.data[size_t(j) * crop.width * 3 + i]) - whole.data[(size_t(crop.y + j) * w + crop.x) * 3 + i]));
        std::printf("  %s worst %.5f\n", as == SaveAs::Tiff ? "tiff" : "jpeg", worst);
        CHECK(worst < (as == SaveAs::Tiff ? 1. / 65535 : 6. / 255));
        // Nothing but the picture and its profile.
        for (const char* word : {"OpenImageIO", "photoshop", "ns.adobe", "DateTime"}) CHECK(bytes(target).find(word) == std::string::npos);
        for (const char* name : {"Software", "DateTime", "Artist", "HostComputer", "ImageDescription"}) CHECK(f.spec.get_string_attribute(name).empty());
        for (const auto& tag : f.spec.extra_attribs) {
            const std::string name = tag.name().string();
            CHECK(name.rfind("Exif:", 0) || name == "Exif:ColorSpace");
            CHECK(name.rfind("GPS:", 0) && name.rfind("IPTC:", 0));
        }
        const std::string first = bytes(target);
        CHECK(refused([&] { savePrint(negative, {}, as, target); }).find("already exists") != std::string::npos);
        CHECK(bytes(target) == first);
    }
    CHECK(files() == 3);

    Rgb8 small(40, 30);
    std::fill(small.data.begin(), small.data.end(), uint8_t(90));
    writeJpeg(folder / "small.jpg", small, 80);
    CHECK(open(folder / "small.jpg").width == 40);
    CHECK(refused([&] { writeJpeg(folder / "missing" / "x.jpg", small); }).find("folder") != std::string::npos);
    CHECK(!refused([&] { savePrint(folder / "none.negative", {}, SaveAs::Jpeg, folder / "x.jpg"); }).empty());
    CHECK(files() == 4);
    // Past libjpeg's own limit it would crash; at the limit it works.
    CHECK(refused([&] { writeJpeg(folder / "long.jpg", Rgb8(65501, 1)); }).find("too large") != std::string::npos);
    writeJpeg(folder / "long.jpg", Rgb8(65500, 1));
    fs::remove(folder / "long.jpg");
#ifndef _WIN32
    if (geteuid() != 0) {
        const fs::path locked = folder / "locked";
        fs::create_directory(locked);
        fs::permissions(locked, fs::perms::owner_read | fs::perms::owner_exec);
        const std::string why = refused([&] { writeJpeg(locked / "x.jpg", small); });
        fs::permissions(locked, fs::perms::owner_all);
        std::printf("  %s\n", why.c_str());
        CHECK(why.find("locked") != std::string::npos && fs::is_empty(locked));
        fs::remove(locked);
    }
    // A disk that takes no more: files may not grow past 20 kB.
    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    const auto handler = std::signal(SIGXFSZ, SIG_IGN);
    const rlimit tight{20000, old.rlim_max};
    setrlimit(RLIMIT_FSIZE, &tight);
    const std::string jpeg = refused([&] { savePrint(negative, {}, SaveAs::Jpeg, folder / "full.jpg"); });
    const std::string tiff = refused([&] { savePrint(negative, {}, SaveAs::Tiff, folder / "full.tif"); });
    setrlimit(RLIMIT_FSIZE, &old);
    std::signal(SIGXFSZ, handler);
    std::printf("  %s; %s\n", jpeg.c_str(), tiff.c_str());
    CHECK(jpeg.find("could not be saved") != std::string::npos && tiff.find("could not be saved") != std::string::npos);
    CHECK(files() == 4);
#endif
    fs::remove_all(folder);
}

int main() {
    straight();
    adjusted();
    crops();
    saved();
    std::puts("printing ok");
}
