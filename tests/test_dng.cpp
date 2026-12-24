// core/dng.h on a DNG written here as Android's DngCreator does: little-endian, one strip, big-endian gain maps.
//   test_dng SCRATCH_FILE
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include "check.h"
#include "develop.h"
#include "dng.h"
#include "resample.h"

namespace {
constexpr int W = 480, H = 360, BLACK = 64, WHITE = 1023;
constexpr double NEUTRAL[3] = {.5, 1, .625};
using Scene = double (*)(int x, int y, int c);  // balanced sensor light, 0..1 in green

void number(std::vector<uint8_t>& out, uint64_t v, int n, bool big = false) {
    for (int i = 0; i < n; ++i) out.push_back(uint8_t(v >> 8 * (big ? n - 1 - i : i)));
}
void real(std::vector<uint8_t>& out, double v) { uint64_t b; std::memcpy(&b, &v, 8); number(out, b, 8, true); }
void real(std::vector<uint8_t>& out, float v) { uint32_t b; std::memcpy(&b, &v, 4); number(out, b, 4, true); }

// Corners lose up to half their light.
double shade(double x, double y) { return 1 / (1 + ((x - .5) * (x - .5) + (y - .5) * (y - .5)) * 2); }

std::vector<uint8_t> dng(Scene scene, bool shaded, int compression = 1, int masked = 0) {  // masked: dark rows above the picture
    const int cfa[4] = {1, 2, 0, 1};  // GBRG, as the test phone's main camera
    struct Tag { int id, type; uint32_t count; std::vector<uint8_t> data; };
    std::vector<Tag> tags;
    const auto add = [&](int id, int type, const std::vector<int>& v) {
        Tag t{id, type, uint32_t(v.size()), {}};
        for (int x : v) number(t.data, uint64_t(x), type == 1 ? 1 : type == 3 ? 2 : 4);
        tags.push_back(t);
    };
    const auto ratio = [&](int id, int type, const std::vector<double>& v) {
        Tag t{id, type, uint32_t(v.size()), {}};
        for (double x : v) number(t.data, uint32_t(int32_t(std::lround(x * 1e6))), 4), number(t.data, 1000000, 4);
        tags.push_back(t);
    };
    add(256, 4, {W}), add(257, 4, {H + masked}), add(258, 3, {16}), add(259, 3, {compression}), add(262, 3, {32803});
    add(273, 4, {0}), add(277, 3, {1}), add(278, 4, {H + masked});
    add(33422, 1, {cfa[0], cfa[1], cfa[2], cfa[3]});
    add(50714, 3, {BLACK, BLACK, BLACK, BLACK}), add(50717, 4, {WHITE});
    // A camera whose colours are linear sRGB behind a tinted filter, seen in D65: sRGB from XYZ (D65), rows scaled by the neutral.
    const double toRgb[9] = {3.2404542, -1.5371385, -.4985314, -.9692660, 1.8760108, .0415560, .0556434, -.2040259, 1.0572252};
    std::vector<double> cm;
    for (int i = 0; i < 9; ++i) cm.push_back(toRgb[i] * NEUTRAL[i / 3]);
    ratio(50721, 10, cm), ratio(50728, 5, {NEUTRAL[0], NEUTRAL[1], NEUTRAL[2]}), add(50778, 3, {21});
    if (masked) add(50829, 4, {masked, 0, H + masked, W});
    if (shaded) {
        Tag t{51009, 7, 0, {}};
        const int rows = 25, cols = 33;
        number(t.data, 4, 4, true);
        for (int cell = 0; cell < 4; ++cell) {
            number(t.data, 9, 4, true), number(t.data, 0x01030000, 4, true), number(t.data, 0, 4, true), number(t.data, 76 + 4 * rows * cols, 4, true);
            for (int v : {cell / 2, cell % 2, H, W, 0, 1, 2, 2, rows, cols}) number(t.data, uint64_t(v), 4, true);
            real(t.data, 1. / (rows - 1)), real(t.data, 1. / (cols - 1)), real(t.data, 0.), real(t.data, 0.);
            number(t.data, 1, 4, true);
            for (int r = 0; r < rows; ++r)
                for (int c = 0; c < cols; ++c) real(t.data, float(1 / shade(double(c) / (cols - 1), double(r) / (rows - 1))));
        }
        t.count = uint32_t(t.data.size());
        tags.push_back(t);
    }
    std::vector<uint8_t> file{'I', 'I', 42, 0, 8, 0, 0, 0}, extra;
    const size_t after = 8 + 2 + 12 * tags.size() + 4;
    size_t total = 0;
    for (const Tag& t : tags) total += t.data.size() > 4 ? t.data.size() + t.data.size() % 2 : 0;
    number(file, tags.size(), 2);
    for (Tag& t : tags) {
        if (t.id == 273) t.data.clear(), number(t.data, after + total, 4);
        number(file, uint64_t(t.id), 2), number(file, uint64_t(t.type), 2), number(file, t.count, 4);
        if (t.data.size() <= 4) {
            t.data.resize(4);
            file.insert(file.end(), t.data.begin(), t.data.end());
        } else {
            number(file, after + extra.size(), 4);
            extra.insert(extra.end(), t.data.begin(), t.data.end());
            extra.resize(extra.size() + extra.size() % 2);
        }
    }
    number(file, 0, 4);
    file.insert(file.end(), extra.begin(), extra.end());
    for (int i = 0; i < masked * W; ++i) number(file, BLACK, 2);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int c = cfa[(y & 1) * 2 + (x & 1)];
            const double v = scene(x, y, c) * NEUTRAL[c] * (shaded ? shade((x + .5) / W, (y + .5) / H) : 1);
            number(file, uint64_t(std::lround(BLACK + std::clamp(v, 0., 1.) * (WHITE - BLACK))), 2);
        }
    return file;
}
void save(const char* path, const std::vector<uint8_t>& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}
double grey(int, int, int) { return .3; }
double ramp(int x, int y, int c) { return c == 0 ? .1 + .5 * x / W : c == 1 ? .1 + .5 * y / H : .5 - .4 * x / W; }
double half(int x, int, int) { return x < W / 2 ? .2 : 2; }  // the right half is brighter than the sensor can hold
template <class F> bool throws(F f) { try { f(); } catch (const std::exception&) { return true; } return false; }
}  // namespace

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const char* path = argv[1];
    const auto off = [](const Image& got, auto want) {  // the worst difference, away from the edges
        double worst = 0;
        for (int y = 8; y < got.height - 8; ++y)
            for (int x = 8; x < got.width - 8; ++x)
                for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(double(got.data[3 * (size_t(y) * size_t(got.width) + size_t(x)) + size_t(c)]) - want(x, y, c)));
        return worst;
    };
    // Black level, white balance and the colour matrix: grey is grey, and sRGB colours come back as they were.
    save(path, dng(grey, false));
    CHECK(off(readDng(path, 1, W, H), grey) < .003);
    save(path, dng(ramp, false));
    CHECK(off(readDng(path, 1, W, H), ramp) < .01);
    CHECK(off(readDng(path, 1, W / 2, H / 2), [](int x, int y, int c) { return ramp(2 * x, 2 * y, c); }) < .01);
    // Zoom keeps the middle.
    CHECK(off(readDng(path, 2, W, H), [](int x, int y, int c) { return ramp(W / 4 + x / 2, H / 4 + y / 2, c); }) < .01);
    // The gain maps undo the lens's shading.
    save(path, dng(grey, true));
    CHECK(off(readDng(path, 1, W, H), grey) < .006);

    // Masked rows are left out; the filter pattern starts below them.
    save(path, dng(ramp, true, 1, 7));
    CHECK(off(readDng(path, 1, W, H), ramp) < .015);

    // What the sensor could not hold is white, not pink, and rolls off without going back down.
    save(path, dng(half, false));
    {
        Image x = readDng(path, 1, W, H);
        const float* p = &x.data[3 * (size_t(H / 2) * W + W * 3 / 4)];
        CHECK(std::abs(p[0] - p[1]) < .01 && std::abs(p[2] - p[1]) < .01 && p[1] >= .99);
        // As bright on average as the camera's JPEG, here a flat grey.
        const std::vector<uint8_t> like(size_t(W) * H * 4, 190);
        Image darker = x;
        toneLike(x, like.data(), size_t(W) * 4, 0), toneLike(darker, like.data(), size_t(W) * 4, -1);
        double mean = 0;
        for (float v : x.data) {
            CHECK(v >= 0 && v <= 1);
            mean += v;
        }
        CHECK(std::abs(mean / double(x.data.size()) - 190 / 255.) < .01);
        for (size_t i = 0; i < x.data.size(); ++i) CHECK(darker.data[i] <= x.data[i] + 1e-6f);
    }
    // EXIF orientations, on 1 2 3 / 4 5 6.
    {
        Image small(3, 2);
        for (size_t i = 0; i < small.data.size(); ++i) small.data[i] = float(i / 3 + 1);
        const std::array<int, 6> want[8] = {{1, 2, 3, 4, 5, 6}, {3, 2, 1, 6, 5, 4}, {6, 5, 4, 3, 2, 1}, {4, 5, 6, 1, 2, 3},
                                            {1, 4, 2, 5, 3, 6}, {4, 1, 5, 2, 6, 3}, {6, 3, 5, 2, 4, 1}, {3, 6, 2, 5, 1, 4}};
        for (int o = 1; o <= 8; ++o) {
            const Image x = orient(small, o);
            CHECK(x.width == (o < 5 ? 3 : 2) && x.height == (o < 5 ? 2 : 3));
            for (size_t i = 0; i < 6; ++i) CHECK(int(x.data[i * 3]) == want[o - 1][i]);
        }
    }
    // The whole way, turned as a phone held upright: the picture replaces the JPEG's pixels, alpha stays.
    save(path, dng(ramp, true));
    const int w = H / 2, h = W / 2;
    const std::vector<uint8_t> jpeg(size_t(w) * size_t(h) * 4, 120);
    auto px = jpeg;
    developRaw(px.data(), w, h, size_t(w) * 4, path, 6, 1, ".", "GOLD_200", {{"Mix", 100}, {"Exposure", 5}, {"Grain", 32}, {"Size", 2}});
    CHECK(px != jpeg && px[3] == 120);
    auto plain = jpeg;
    developRaw(plain.data(), w, h, size_t(w) * 4, path, 6, 1, ".", "", {{"Exposure", 0}});
    CHECK(plain[4 * (size_t(h - 20) * size_t(w) + size_t(w / 2))] > plain[4 * (size_t(20) * size_t(w) + size_t(w / 2))] + 40);  // red grew to the right; now down

    // Files it can't read are refused, and the pixels stay for the caller to fall back on.
    px = jpeg;
    const auto raw = [&] { developRaw(px.data(), w, h, size_t(w) * 4, path, 6, 1, ".", "", {}); };
    const auto good = dng(ramp, true);
    save(path, dng(ramp, false, 7));
    CHECK(throws(raw) && px == jpeg);
    for (size_t keep : {size_t(0), size_t(6), size_t(60), size_t(400), good.size() - 1}) {
        save(path, {good.begin(), good.begin() + std::ptrdiff_t(keep)});
        CHECK(throws(raw) && px == jpeg);
    }
    // Damaged headers may give a wrong picture or an error, never a crash.
    for (size_t i = 0; i < 900; ++i) {
        auto broken = good;
        broken[i] ^= uint8_t(0x55 + i * 37);
        save(path, broken);
        px = jpeg;
        throws(raw);
    }
    std::remove(path);
    std::puts("PASS dng");
}
