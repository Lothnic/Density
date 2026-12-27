// Pictures of every kind come out as the same light, upright; broken ones as a sentence; the meter leaves alone what is
// well exposed. RAW is tested with a small DNG written here.
#include "check.h"
#include "photo.h"
#include "colour.h"

#include <OpenImageIO/imageio.h>
#include <lcms2.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace latent;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static fs::path folder;
static float decode(float v) { return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); }
static float srgb(float v) { return v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f; }
static Vec3 shown(float r, float g, float b) { return sceneLight({decode(r), decode(g), decode(b)}); }

// ---- Writing files ----

static std::vector<uint8_t> bytesOf(cmsHPROFILE p) {
    cmsUInt32Number size = 0;
    cmsSaveProfileToMem(p, nullptr, &size);
    std::vector<uint8_t> bytes(size);
    CHECK(cmsSaveProfileToMem(p, bytes.data(), &size));
    cmsCloseProfile(p);
    return bytes;
}
// sRGB's primaries at gamma 1: the numbers are light.
static std::vector<uint8_t> lightProfile() {
    const cmsCIExyY white{.3127, .3290, 1};
    const cmsCIExyYTRIPLE primaries{{.64, .33, 1}, {.30, .60, 1}, {.15, .06, 1}};
    cmsToneCurve* one = cmsBuildGamma(nullptr, 1);
    cmsToneCurve* curves[3] = {one, one, one};
    const std::vector<uint8_t> bytes = bytesOf(cmsCreateRGBProfile(&white, &primaries, curves));
    cmsFreeToneCurve(one);
    return bytes;
}
// sRGB's primaries at gamma 1.8, written as a device-to-XYZ pipeline instead of three colorants and curves.
static std::vector<uint8_t> tableProfile() {
    cmsHPROFILE p = cmsCreateProfilePlaceholder(nullptr);
    cmsSetProfileVersion(p, 4.3);
    cmsSetDeviceClass(p, cmsSigDisplayClass), cmsSetColorSpace(p, cmsSigRgbData), cmsSetPCS(p, cmsSigXYZData);
    const double k = 32768. / 65535;  // how XYZ is stored
    const cmsFloat64Number m[9] = {.4361 * k, .3851 * k, .1431 * k, .2225 * k, .7169 * k, .0606 * k, .0139 * k, .0971 * k, .7141 * k};
    cmsToneCurve *gamma = cmsBuildGamma(nullptr, 1.8), *one = cmsBuildGamma(nullptr, 1);
    cmsToneCurve *in[3] = {gamma, gamma, gamma}, *out[3] = {one, one, one};
    cmsPipeline* line = cmsPipelineAlloc(nullptr, 3, 3);
    cmsPipelineInsertStage(line, cmsAT_END, cmsStageAllocToneCurves(nullptr, 3, in));
    cmsPipelineInsertStage(line, cmsAT_END, cmsStageAllocMatrix(nullptr, 3, 3, m, nullptr));
    cmsPipelineInsertStage(line, cmsAT_END, cmsStageAllocToneCurves(nullptr, 3, out));
    CHECK(cmsWriteTag(p, cmsSigAToB0Tag, line) && cmsWriteTag(p, cmsSigMediaWhitePointTag, cmsD50_XYZ()));
    const std::vector<uint8_t> bytes = bytesOf(p);
    cmsPipelineFree(line), cmsFreeToneCurve(gamma), cmsFreeToneCurve(one);
    return bytes;
}

struct Extra {
    int orientation = 1;
    std::string icc, date;
};
// `data` in 0..1 as stored; `n` channels.
static bool write(const fs::path& file, int w, int h, int n, OIIO::TypeDesc type, const std::vector<float>& data, const Extra& x = {}) {
    const auto name = file.u8string();
    const std::string utf8(name.begin(), name.end());
    auto out = OIIO::ImageOutput::create(utf8);
    if (!out) return OIIO::geterror(), false;
    OIIO::ImageSpec s(w, h, n, type);
    if (n == 2 || n == 4) s.alpha_channel = n - 1, s.attribute("oiio:UnassociatedAlpha", 1);
    s.attribute("Orientation", x.orientation);
    if (file.extension() != ".tif") s.attribute("CompressionQuality", 100);  // for TIFF it is the zip level
    s.attribute("jpeg:subsampling", "4:4:4");
    if (!x.date.empty()) s.attribute("Exif:DateTimeOriginal", x.date);
    if (!x.icc.empty()) {
        const auto icc = x.icc == "tables" ? tableProfile() : x.icc == "light" ? lightProfile() : iccProfile(x.icc);
        s.attribute("ICCProfile", OIIO::TypeDesc(OIIO::TypeDesc::UINT8, int(icc.size())), icc.data());
    }
    const bool ok = out->open(utf8, s) && out->write_image(OIIO::TypeDesc::FLOAT, data.data()) && out->close();
    if (!ok) std::printf("  %s: %s\n", utf8.c_str(), out->geterror().c_str());
    return ok;
}
static Bytes load(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
static fs::path save(const char* name, const Bytes& b) {
    std::ofstream(folder / name, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    return folder / name;
}

// A little-endian TIFF directory, as in EXIF and DNG.
struct Tag { int tag, type, count; Bytes value; };
static void put(Bytes& b, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
static Tag shorts(int tag, const std::vector<int>& v) {
    Tag t{tag, 3, int(v.size()), {}};
    for (int x : v) put(t.value, uint32_t(x), 2);
    return t;
}
static Tag longs(int tag, uint32_t v) {
    Tag t{tag, 4, 1, {}};
    put(t.value, v, 4);
    return t;
}
static Tag text(int tag, const std::string& s) {
    Tag t{tag, 2, int(s.size()) + 1, Bytes(s.begin(), s.end())};
    t.value.push_back(0);
    return t;
}
static Tag fractions(int tag, const std::vector<double>& v, bool negative) {
    Tag t{tag, negative ? 10 : 5, int(v.size()), {}};
    for (double x : v) put(t.value, uint32_t(int32_t(std::lround(x * 10000))), 4), put(t.value, 10000, 4);
    return t;
}
static Bytes directory(const std::vector<Tag>& tags, size_t at) {  // `at`: its offset in the file
    Bytes b, rest;
    put(b, uint32_t(tags.size()), 2);
    const size_t after = at + 2 + tags.size() * 12 + 4;
    for (const Tag& t : tags) {
        put(b, uint32_t(t.tag), 2), put(b, uint32_t(t.type), 2), put(b, uint32_t(t.count), 4);
        Bytes v = t.value;
        if (v.size() <= 4) {
            v.resize(4);
            b.insert(b.end(), v.begin(), v.end());
        } else {
            put(b, uint32_t(after + rest.size()), 4);
            if (v.size() % 2) v.push_back(0);
            rest.insert(rest.end(), v.begin(), v.end());
        }
    }
    put(b, 0, 4);
    b.insert(b.end(), rest.begin(), rest.end());
    return b;
}
static Bytes tiffHead() { return {'I', 'I', 42, 0, 8, 0, 0, 0}; }

// The JPEG again with an EXIF block in front.
static Bytes withExif(const Bytes& jpeg, const Bytes& tiff) {
    Bytes b(jpeg.begin(), jpeg.begin() + 2);
    const size_t length = tiff.size() + 8;
    for (int v : {0xff, 0xe1, int(length >> 8), int(length & 255), int('E'), int('x'), int('i'), int('f'), 0, 0}) b.push_back(uint8_t(v));
    b.insert(b.end(), tiff.begin(), tiff.end());
    b.insert(b.end(), jpeg.begin() + 2, jpeg.end());
    return b;
}

constexpr double red = .5, blue = .625;  // the DNG's as-shot neutral
constexpr int white = 16000;
// A sensor of 2 x 2 RGGB seeing `light(x, y, channel)` in camera RGB, 1 = where it clips.
static Bytes dng(int w, int h, int orientation, const std::function<double(int, int, int)>& light) {
    const std::vector<double> xyzToSrgb = {3.2406, -1.5372, -.4986, -.9689, 1.8758, .0415, .0557, -.2040, 1.0570};
    std::vector<double> matrix;  // a camera whose RGB is sRGB, dimmer in red and blue
    for (int i = 0; i < 9; ++i) matrix.push_back(xyzToSrgb[size_t(i)] * (i < 3 ? red : i < 6 ? 1 : blue));
    std::vector<Tag> tags = {
        longs(254, 0), longs(256, uint32_t(w)), longs(257, uint32_t(h)), shorts(258, {16}), shorts(259, {1}), shorts(262, {32803}),
        text(271, "Latent"), text(272, "Test"), longs(273, 0), shorts(274, {orientation}), shorts(277, {1}), longs(278, uint32_t(h)),
        longs(279, uint32_t(w * h * 2)), text(306, "2026:10:24 23:36:32"), shorts(33421, {2, 2}), {33422, 1, 4, {0, 1, 1, 2}},
        {50706, 1, 4, {1, 4, 0, 0}}, text(50708, "Latent Test"), shorts(50717, {white}), fractions(50721, matrix, true),
        fractions(50728, {red, 1, blue}, false), shorts(50778, {21})};
    const size_t pixels = 8 + directory(tags, 8).size();
    tags[8] = longs(273, uint32_t(pixels));
    Bytes b = tiffHead(), d = directory(tags, 8);
    b.insert(b.end(), d.begin(), d.end());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int c = y % 2 + x % 2;
            put(b, uint32_t(std::lround(std::clamp(light(x, y, c), 0., 1.) * white)), 2);
        }
    return b;
}

// ---- Looking at them ----

static const float* at(const Image& x, double u, double v) {
    return &x.data[(size_t(v * x.height) * size_t(x.width) + size_t(u * x.width)) * 3];
}
static bool near(const float* p, double r, double g, double b, double tolerance);
static bool near(const float* p, const Vec3& want, double tolerance) { return near(p, want[0], want[1], want[2], tolerance); }
static bool near(const float* p, double r, double g, double b, double tolerance) {
    const bool ok = std::abs(p[0] - r) <= tolerance && std::abs(p[1] - g) <= tolerance && std::abs(p[2] - b) <= tolerance;
    if (!ok) std::printf("  got %.4f %.4f %.4f, want %.4f %.4f %.4f\n", p[0], p[1], p[2], r, g, b);
    return ok;
}
static std::string refusal(const fs::path& p, int side = 0) {
    try {
        openPhoto(p, side);
    } catch (const std::runtime_error& e) {
        std::printf("  %-14s %s\n", p.filename().string().c_str(), e.what());
        return e.what();
    }
    return {};
}

// A camera's own curve, measured as the JPEG inside 14 RAW files against the RAW: stops from grey in the scene and on
// the screen (docs/paper.md).
static void curve() {
    constexpr double scene[] = {-3, -2.5, -2, -1.5, -1, -.5, 0, .5, 1, 1.5, 2, 2.5, 3, 3.5};
    constexpr double jpeg[] = {-4.82, -4.15, -3.34, -2.51, -1.62, -.80, -.06, .55, 1.13, 1.58, 1.91, 2.17, 2.34, 2.46};
    double worst = 0;
    for (int i = 0; i < 14; ++i) {
        const float v = .18f * std::exp2(float(jpeg[i]));
        const Vec3 l = sceneLight({v, v, v});
        CHECK(std::abs(l[0] / l[1] - 1) < 1e-4 && std::abs(l[2] / l[1] - 1) < 1e-4);
        worst = std::max(worst, std::abs(std::log2(l[1] / .18) - scene[i]));
    }
    std::printf("  a camera's curve taken back within %.2f stops\n", worst);
    CHECK(worst < .2);
    float last = -1;
    for (int i = 0; i <= 255; ++i) {
        const float v = shown(float(i) / 255, float(i) / 255, float(i) / 255)[1];
        CHECK(v > last);
        last = v;
    }
    CHECK(std::abs(last - cameraWhite) < 1e-3f && shown(0, 0, 0) == Vec3{});
    // The sky of a JPEG, blue full to the brim, and what the RAW beside it holds: within half a stop, not one over.
    const Vec3 sky = shown(170 / 255.f, 216 / 255.f, 1);
    const double raw[3] = {1.37, 2.18, 3.12};
    for (int c = 0; c < 3; ++c) CHECK(std::abs(std::log2(sky[size_t(c)] / .18) - raw[c]) < .5);
}

static void formats() {
    const int w = 64, h = 48;
    std::vector<float> ramp(size_t(w) * h * 3);  // smooth, so that lossy formats keep it
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = &ramp[(size_t(y) * w + x) * 3];
            p[0] = float(x) / w, p[1] = float(y) / h, p[2] = .5f;
        }
    Image linear(w, h);
    for (size_t i = 0; i < ramp.size(); i += 3) {
        const Vec3 l = shown(ramp[i], ramp[i + 1], ramp[i + 2]);
        std::copy(l.begin(), l.end(), &linear.data[i]);
    }
    const struct { const char* name; OIIO::TypeDesc type; double mean; bool must; } files[] = {
        {"a.jpg", OIIO::TypeDesc::UINT8, .006, true},   {"a.png", OIIO::TypeDesc::UINT8, .002, true},
        {"b.png", OIIO::TypeDesc::UINT16, 1e-5, true},  {"a.tif", OIIO::TypeDesc::UINT8, .002, true},
        {"b.tif", OIIO::TypeDesc::UINT16, 1e-5, true},  {"a.webp", OIIO::TypeDesc::UINT8, .02, false},
        {"a.heic", OIIO::TypeDesc::UINT8, .02, false},  {"a.avif", OIIO::TypeDesc::UINT8, .02, false}};
    for (const auto& f : files) {
        CHECK(looksLikePhoto(folder / f.name));
        if (!write(folder / f.name, w, h, 3, f.type, ramp, {1, "", "2026:10:24 23:36:32"})) {
            CHECK(!f.must);
            std::printf("  %s: this OpenImageIO cannot write it, skipped\n", f.name);
            continue;
        }
        const Photo p = openPhoto(folder / f.name);
        CHECK(compare(p.linear, linear, f.name).mean <= f.mean);
        CHECK(p.fullWidth == w && p.fullHeight == h && !p.raw && p.kelvin == 0 && float(p.white) == cameraWhite);
        if (f.must && std::string(f.name) != "a.png" && std::string(f.name) != "b.png") CHECK(p.captured == "2026-10-24T23:36:32");
        const Photo half = openPhoto(folder / f.name, 32);
        CHECK(half.linear.width == 32 && half.linear.height == 24 && half.fullWidth == w);
    }

    // Float files are light already, and keep what is over white; nonsense numbers are cleaned.
    std::vector<float> light(size_t(w) * h * 3, .5f);
    light[0] = 6, light[1] = -1, light[2] = NAN;
    CHECK(write(folder / "f.tif", w, h, 3, OIIO::TypeDesc::FLOAT, light));
    const Photo f = openPhoto(folder / "f.tif");
    CHECK(near(&f.linear.data[0], 6, 0, 0, 0) && near(&f.linear.data[3], .5, .5, .5, 0) && f.white == 0);

    // Grey, and transparent parts as white paper.
    CHECK(write(folder / "g.png", w, h, 1, OIIO::TypeDesc::UINT8, std::vector<float>(size_t(w) * h, .4f)));
    const Vec3 grey = shown(.4f, .4f, .4f), paper = {cameraWhite, cameraWhite, cameraWhite};
    CHECK(near(at(openPhoto(folder / "g.png").linear, .5, .5), grey, .001));
    CHECK(write(folder / "g.jpg", w, h, 1, OIIO::TypeDesc::UINT8, std::vector<float>(size_t(w) * h, .4f)));
    CHECK(near(at(openPhoto(folder / "g.jpg").linear, .5, .5), grey, .003));
    std::vector<float> two, four;
    for (int i = 0; i < w * h; ++i) {
        const float alpha = i % w < w / 2 ? 0.f : 1.f;
        two.insert(two.end(), {.4f, alpha}), four.insert(four.end(), {.4f, .4f, 0.f, alpha});
    }
    CHECK(write(folder / "ga.png", w, h, 2, OIIO::TypeDesc::UINT8, two) && write(folder / "rgba.png", w, h, 4, OIIO::TypeDesc::UINT8, four));
    const Image ga = openPhoto(folder / "ga.png").linear, rgba = openPhoto(folder / "rgba.png").linear;
    CHECK(near(at(ga, .2, .5), paper, 1e-4) && near(at(ga, .8, .5), grey, .001));
    CHECK(near(at(rgba, .2, .5), paper, 1e-4) && near(at(rgba, .8, .5), shown(.4f, .4f, 0), .001));

    CHECK(looksLikePhoto("X.JPEG") && looksLikePhoto("x.Cr3") && !looksLikePhoto("x.txt") && !looksLikePhoto("x.mp4") && !looksLikePhoto("jpg"));
}

static void orientations() {
    // Stored quarters: red green / blue white. What a viewer shows, corner by corner, for EXIF 1..8.
    const char* const corners[8] = {"RGBW", "GRWB", "WBGR", "BWRG", "RBGW", "BRWG", "WGBR", "GWRB"};
    const int w = 128, h = 64;
    std::vector<float> px(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const char c = "RGBW"[(y >= h / 2) * 2 + (x >= w / 2)];
            float* p = &px[(size_t(y) * w + x) * 3];
            p[0] = c == 'R' || c == 'W', p[1] = c == 'G' || c == 'W', p[2] = c == 'B' || c == 'W';
        }
    for (int o = 1; o <= 8; ++o)
        for (const char* name : {"o.jpg", "o.tif"}) {
            CHECK(write(folder / name, w, h, 3, OIIO::TypeDesc::UINT8, px, {o, "", ""}));
            for (int side : {0, 32}) {
                const Photo p = openPhoto(folder / name, side);
                CHECK(p.fullWidth == (o < 5 ? w : h) && p.fullHeight == (o < 5 ? h : w));
                CHECK(std::max(p.linear.width, p.linear.height) == (side ? side : w));
                CHECK((p.linear.width > p.linear.height) == (o < 5));
                for (int q = 0; q < 4; ++q) {
                    const char c = corners[o - 1][q];
                    const Vec3 want = shown(c == 'R' || c == 'W', c == 'G' || c == 'W', c == 'B' || c == 'W');
                    CHECK(near(at(p.linear, q % 2 ? .75 : .25, q / 2 ? .75 : .25), want, .08));  // a JPEG's blue is a level off
                }
            }
        }
}

static void colours() {
    const std::vector<float> stored = {.8f, .5f, .3f};
    std::vector<float> px;
    for (int i = 0; i < 64 * 64; ++i) px.insert(px.end(), stored.begin(), stored.end());
    for (const char* space : {"Display P3", "Adobe RGB"}) {
        Image one(1, 1);
        one.data = stored;
        const Image flat = convertColour(one, space, "Linear");
        const Vec3 want = sceneLight({flat.data[0], flat.data[1], flat.data[2]});
        for (const char* name : {"c.jpg", "c.tif"}) {
            CHECK(write(folder / name, 64, 64, 3, name[2] == 'j' ? OIIO::TypeDesc::UINT8 : OIIO::TypeDesc::UINT16, px, {1, space, ""}));
            CHECK(near(at(openPhoto(folder / name).linear, .5, .5), want, name[2] == 'j' ? .015 : .001));
        }
        // Neutral stays neutral, and a colour sRGB does not have ends at 0, not below.
        CHECK(write(folder / "n.tif", 1, 2, 3, OIIO::TypeDesc::UINT16, {.5f, .5f, .5f, 0, 1, 0}, {1, space, ""}));
        const Image n = openPhoto(folder / "n.tif").linear;
        CHECK(std::abs(n.data[0] - n.data[1]) < 1e-3 && std::abs(n.data[2] - n.data[1]) < 1e-3 && n.data[3] == 0 && n.data[4] > .9f);
    }
    CHECK(write(folder / "tables.tif", 64, 64, 3, OIIO::TypeDesc::UINT16, px, {1, "tables", ""}));
    CHECK(near(at(openPhoto(folder / "tables.tif").linear, .5, .5), sceneLight({std::pow(.8f, 1.8f), std::pow(.5f, 1.8f), std::pow(.3f, 1.8f)}), .005));
    // As it was taken: the colours of the file, whatever their space, and white where it is transparent.
    for (const char* name : {"p3.jpg", "p3.tif"}) {
        Image one(1, 1);
        one.data = stored;
        const Image flat = convertColour(one, "Display P3", "Linear");
        CHECK(write(folder / name, 64, 48, 3, name[3] == 'j' ? OIIO::TypeDesc::UINT8 : OIIO::TypeDesc::UINT16, px, {6, "Display P3", ""}));
        const Rgb8 seen = asTaken(folder / name, 24);
        CHECK(seen.width == 18 && seen.height == 24);
        for (size_t c = 0; c < 3; ++c) CHECK(std::abs(seen.data[(12 * 18 + 9) * 3 + c] / 255.f - srgb(flat.data[c])) < (name[3] == 'j' ? .02f : .005f));
    }
    CHECK(write(folder / "clear.png", 1, 2, 4, OIIO::TypeDesc::UINT8, {.8f, .4f, .2f, 1, 0, 0, 0, 0}, {1, "", ""}));
    const Rgb8 clear = asTaken(folder / "clear.png");
    CHECK(std::vector<uint8_t>(clear.data.begin(), clear.data.end()) == std::vector<uint8_t>({204, 102, 51, 255, 255, 255}));
    // Numbers that a profile calls light are light.
    CHECK(write(folder / "light.tif", 64, 64, 3, OIIO::TypeDesc::UINT16, px, {1, "light", ""}));
    CHECK(near(at(openPhoto(folder / "light.tif").linear, .5, .5), .8, .5, .3, .001) && openPhoto(folder / "light.tif").white == 1);
    // Adobe RGB the way cameras say it: no profile, only an EXIF entry.
    Image one(1, 1);
    one.data = stored;
    const Image flat = convertColour(one, "Adobe RGB", "Linear");
    const Vec3 want = sceneLight({flat.data[0], flat.data[1], flat.data[2]});
    CHECK(write(folder / "p.jpg", 64, 64, 3, OIIO::TypeDesc::UINT8, px));
    Bytes tiff = tiffHead();
    const Bytes interop = directory({text(1, "R03")}, 8);
    tiff.insert(tiff.end(), interop.begin(), interop.end());
    const fs::path r03 = save("r03.jpg", withExif(load(folder / "p.jpg"), tiff));
    CHECK(near(at(openPhoto(r03).linear, .5, .5), want, .015));

    // What a JPEG says about its light: Canon's maker note, else EXIF's LightSource.
    const auto exif = [&](const std::string& make, const std::vector<Tag>& tags) {
        Bytes b = tiffHead();
        const size_t second = 8 + directory({text(0x10f, make), longs(0x8769, 0)}, 8).size();
        for (const Bytes& d : {directory({text(0x10f, make), longs(0x8769, uint32_t(second))}, 8), directory(tags, second)}) b.insert(b.end(), d.begin(), d.end());
        return std::pair(b, second);
    };
    CHECK(openPhoto(save("light.jpg", withExif(load(folder / "p.jpg"), exif("Any", {shorts(0x9208, {3})}).first))).kelvin == 2856);
    std::vector<int> table(200);
    table[0] = 16, table[0x4b] = 3450;  // EOS M50
    const size_t noteAt = exif("Canon", {}).second + 2 + 12 + 4;
    const Bytes note = directory({shorts(0x4001, table)}, noteAt);
    const Bytes canon = exif("Canon", {{0x927c, 7, int(note.size()), note}}).first;
    CHECK(openPhoto(save("canon.jpg", withExif(load(folder / "p.jpg"), canon))).kelvin == 3450);
    for (size_t cut = 8; cut < canon.size(); cut += 7) {  // nonsense in there must not hurt
        Bytes bad = canon;
        for (size_t i = cut; i < std::min(cut + 4, bad.size()); ++i) bad[i] = 0xff;
        try { openPhoto(save("bad.jpg", withExif(load(folder / "p.jpg"), bad))); } catch (const std::runtime_error&) {}
    }
}

static void sizes() {
    // Fine black and white lines average to half the light, not to half the number.
    const int w = 1000, h = 700;
    std::vector<float> px(size_t(w) * h * 3);
    for (size_t i = 0; i < px.size(); ++i) px[i] = float(i / 3 % 2);
    CHECK(write(folder / "s.png", w, h, 3, OIIO::TypeDesc::UINT8, px));
    for (int side : {100, 333, 480}) {
        const Image x = openPhoto(folder / "s.png", side).linear;
        double mean = 0;
        for (float v : x.data) mean += v;
        CHECK(x.width == side && x.height == std::lround(side * .7) && std::abs(mean / double(x.data.size()) / cameraWhite - .5) < .002);
    }
    CHECK(openPhoto(folder / "s.png", 5000).linear.width == w);  // never larger
    CHECK(write(folder / "thin.png", 900, 1, 3, OIIO::TypeDesc::UINT8, std::vector<float>(2700, 1.f)));
    const Image thin = openPhoto(folder / "thin.png", 30).linear;
    CHECK(thin.width == 30 && thin.height == 1 && near(&thin.data[0], cameraWhite, cameraWhite, cameraWhite, 1e-3));
    // A name no code page has.
    const fs::path odd = folder / fs::path(u8"फ़ोटो 写真.jpg");
    CHECK(write(odd, 20, 10, 3, OIIO::TypeDesc::UINT8, std::vector<float>(600, .5f)));
    CHECK(openPhoto(odd).linear.width == 20);
}

static void raws() {
    const int w = 256, h = 192;
    // Grey .1 on the left, a blown lamp on the right (every channel clips), and red light in the lower half of the left.
    const auto scene = [&](int x, int y, int c) {
        const double balance[3] = {red, 1, blue};
        if (x >= w / 2) return 1.;
        return (y >= h / 2 && c ? .02 : .1) * balance[c];
    };
    const fs::path file = save("r.dng", dng(w, h, 6, scene));
    const Photo p = openPhoto(file);
    CHECK(p.raw && p.linear.width == h && p.linear.height == w && p.fullWidth == h && p.fullHeight == w);
    CHECK(p.captured == "2026-10-24T23:36:32");
    CHECK(std::abs(p.kelvin - 6504) < 150);
    // Upright by a quarter turn: the lamp is below, the red corner above left. No picture inside: one stop up.
    CHECK(near(at(p.linear, .75, .25), .2, .2, .2, .01));
    CHECK(near(at(p.linear, .25, .25), .2, .04, .04, .015));
    const float* lamp = at(p.linear, .5, .75);
    CHECK(lamp[1] > 2 && std::abs(lamp[0] / lamp[1] - 1) < .02 && std::abs(lamp[2] / lamp[1] - 1) < .02);  // over white, not pink
    CHECK(near(lamp, p.white, p.white, p.white, .01 * p.white));
    const Photo half = openPhoto(file, 100);
    CHECK(half.linear.height == 100 && half.fullWidth == h && half.fullHeight == w && near(at(half.linear, .75, .25), .2, .2, .2, .01));

    // At some ISO steps a sensor is full before the number the file gives, here at 80% but for a few hot pixels. Its
    // lamps are cut off there and no pinker for it; the rest is as bright as ever.
    const Photo early = openPhoto(save("early.dng", dng(w, h, 6, [&](int x, int y, int c) { return x == 40 && y % 40 == 7 ? 1. : std::min(scene(x, y, c), .8); })));
    std::printf("  lamps cut off at %.3f; at %.3f by a sensor that is full at 80%%\n", p.white, early.white);
    CHECK(std::abs(early.white / p.white / .8 - 1) < .001 && near(at(early.linear, .5, .75), early.white, early.white, early.white, .01 * early.white));
    CHECK(near(at(early.linear, .75, .25), .2, .2, .2, .01));
    // A white wall below that number is no lamp, however even: its light flickers. Nor is anything in a dim picture.
    uint32_t r = 1;
    const auto wall = [&](double level, double flicker) {
        const auto light = [&](int x, int y, int c) { return x < w / 2 ? scene(x, y, c) : level + flicker * (double((r = r * 1664525 + 1013904223) >> 16) / 65536 - .5); };
        return openPhoto(save("wall.dng", dng(w, h, 6, light))).white;
    };
    for (double level : {.3, .6, .9}) CHECK(std::abs(wall(level, .02) / p.white - 1) < .001);
    CHECK(std::abs(wall(.3, 0) / p.white - 1) < .001);

    Bytes b = load(file);
    b.resize(b.size() / 2);
    CHECK(!refusal(save("cut.dng", b)).empty() && !refusal(folder / "cut.dng", 60).empty());
}

static void refusals() {
    const std::string words = "Dear diary, this is not a picture at all. ";
    Bytes diary;
    for (int i = 0; i < 100; ++i) diary.insert(diary.end(), words.begin(), words.end());
    const std::string no = "This file isn't a picture Density can open.", broken = "This picture is damaged or incomplete.";
    CHECK(refusal(save("diary.jpg", diary)) == no && refusal(save("diary.png", diary)) == no && refusal(save("diary.dng", diary)) == no);
    CHECK(!refusal(save("diary.tga", diary)).empty() && !refusal(save("diary.heic", diary)).empty() && !refusal(save("x.null", diary)).empty());
    CHECK(refusal(save("empty.jpg", {})) == no);
    CHECK(refusal(folder / "gone.jpg").find("there") != std::string::npos);
    CHECK(refusal(folder).find("folder") != std::string::npos);

    std::vector<float> noise(300 * 200 * 3);
    uint32_t r = 1;
    for (float& v : noise) v = float((r = r * 1664525 + 1013904223) >> 24) / 255;
    for (const char* name : {"t.jpg", "t.png", "t.tif"}) {
        CHECK(write(folder / name, 300, 200, 3, OIIO::TypeDesc::UINT8, noise));
        const Bytes whole = load(folder / name);
        for (int side : {0, 100})
            for (double part : {.02, .3, .9}) {
                const fs::path cut = save((std::string("cut") + (name + 1)).c_str(), Bytes(whole.begin(), whole.begin() + std::ptrdiff_t(double(whole.size()) * part)));
                CHECK(!refusal(cut, side).empty());
            }
        CHECK(openPhoto(folder / name).linear.width == 300);
    }
    // Headers that promise far more than any picture has: refused before any memory is taken.
    Bytes jpeg = load(folder / "t.jpg");
    for (size_t i = 2; i + 9 < jpeg.size(); i += 2 + size_t(jpeg[i + 2] << 8 | jpeg[i + 3]))
        if (jpeg[i + 1] == 0xc0) {
            jpeg[i + 5] = jpeg[i + 7] = 0xfd;
            break;
        }
    CHECK(refusal(save("huge.jpg", jpeg)).find("too large") != std::string::npos);
    // Longer than a print can be, refused before it is developed; the longest is fine.
    CHECK(write(folder / "long.tif", 65501, 2, 3, OIIO::TypeDesc::UINT8, std::vector<float>(65501 * 6, .5f)));
    CHECK(refusal(folder / "long.tif").find("too long") != std::string::npos);
    CHECK(write(folder / "longest.tif", 65500, 2, 3, OIIO::TypeDesc::UINT8, std::vector<float>(65500 * 6, .5f)));
    CHECK(openPhoto(folder / "longest.tif").fullWidth == 65500);
    Bytes raw = dng(16, 16, 1, [](int, int, int) { return .5; });
    raw[8 + 2 + 12 + 10] = raw[8 + 2 + 24 + 10] = 1;  // 65552 x 65552
    CHECK(!refusal(save("huge.dng", raw)).empty());
}

// ---- The meter ----

static Image picture(int w, int h, const std::function<double(double, double)>& light) {
    Image x(w, h);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            float* p = &x.data[(size_t(j) * w + i) * 3];
            p[0] = p[1] = p[2] = float(light((i + .5) / w, (j + .5) / h));
        }
    return x;
}

static void meters() {
    const auto day = [](double u, double v) { return v < .4 ? .55 + .3 * u : .03 + .3 * u * v; };  // sky over ground
    const auto of = [](const std::function<double(double, double)>& f) { return meter(picture(480, 320, f)); };
    const auto times = [](const std::function<double(double, double)>& f, double k) { return [=](double u, double v) { return f(u, v) * k; }; };
    CHECK(of(day) == 0);                                             // chosen by someone
    CHECK(of([](double u, double) { return .6 + .35 * u; }) == 0);  // snow stays white
    const double under = of(times(day, .125));                       // three stops under: helped, not undone
    CHECK(under > .4 && under < 1.25 && of(times(day, .25)) < under && of(times(day, .25)) > 0);
    CHECK(of(times(day, 1e-3)) == 0 || of(times(day, 1e-3)) <= 1.25);
    CHECK(of([](double, double) { return 0; }) == 0 && meter(Image()) == 0);
    CHECK(of([](double, double) { return cameraWhite; }) > -1e-3);  // a white page
    CHECK(of(times(day, 16)) < -.5 && of(times(day, 1000)) == -1);   // RAW far over white

    const auto night = [](double u, double v) { return .002 + (v > .5 ? .03 * u : 0); };
    const auto street = [&](double u, double v) { return u > .3 && u < .5 && v > .4 && v < .9 ? .5 : night(u, v); };
    CHECK(of(street) < .1);  // lit signs and faces: this is how bright the street was
    const double dark = of(night);
    CHECK(dark > .3 && dark <= 1.25);
    // Three lamps change little, and so do black borders.
    const auto lamps = [&](double u, double v) {
        for (double x : {.2, .5, .8})
            if (std::hypot(u - x, (v - .3) * .67) < .008) return 1.;
        return night(u, v);
    };
    CHECK(std::abs(of(lamps) - dark) < .15);
    const auto framed = [&](double u, double v) { return v < .15 || v > .85 ? 0 : times(day, .125)(u, (v - .15) / .7); };
    CHECK(std::abs(of(framed) - under) < .05);
    for (const auto& f : {std::function<double(double, double)>(times(day, .125)), std::function<double(double, double)>(lamps)})
        for (int w : {640, 1200, 2111}) CHECK(std::abs(meter(picture(w, w * 2 / 3, f)) - of(f)) < .05);
}

int main() {
    folder = fs::temp_directory_path() / ("latent_test_photo_" + std::to_string(std::hash<std::string>{}(fs::absolute(".").string()) % 100000));
    fs::remove_all(folder);
    fs::create_directories(folder);
    curve();
    formats();
    orientations();
    colours();
    sizes();
    raws();
    refusals();
    meters();
    fs::remove_all(folder);
    std::puts("photo ok");
}
