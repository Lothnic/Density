// The negative and its print are the finished photo of the old renderer, cut in two.
#include "check.h"
#include <algorithm>
#include "emulsion.h"
#include "exposure.h"
#include "film/crystal.h"
#include "film/gold.h"
#include "film/silver.h"
#include "film.h"
using namespace latent;

static Image scene(int w, int h) {  // linear, a ramp with colour and one lamp far over white
    Image x(w, h);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            float* p = &x.data[(size_t(j) * w + i) * 3];
            const float v = std::pow(float(i) / w, 2.2f);
            p[0] = v, p[1] = v * (.4f + .6f * j / h), p[2] = v * (1 - .7f * j / h);
            if (std::hypot(i - w * .7, j - h * .3) < 2) p[0] = p[1] = p[2] = 8;
        }
    return x;
}

static double stops(float a, float b) { return std::log2(double(a) / b); }

// A third of a millimetre of film, every crystal of it.
static Image patch(Film f, CrystalDevice device, double kelvin = 3200) {
    static const CrystalWatch quiet = [](const CrystalProgress&) {};
    gold::RenderOptions o;
    o.film = &stock(f);
    o.gate = .3, o.ev = .75, o.push = 1, o.seed = 77, o.grain = 1, o.crystalGrain = true, o.everyCrystal = &quiet;
    o.halo = 1, o.kelvin = f == Film::Silver ? kelvin : 6500, o.device = device;
    return gold::negative(scene(96, 64), o);
}

static void silverCurves() {
    std::puts("Silver's curves are the published ones");
    const gold::Stock& film = gold::silverStock();
    // The sheet's own two graphs of clear film, its curves' foot and its mask's spectrum, differ by up to .035.
    const Vec3 clear = silver::statusM({0, 0, 0});
    double worst = 0, foot = 0;
    for (const silver::Step& s : silver::curve) {
        const float h = float(std::pow(10., film.reference) * std::exp2(s.stop));
        Vec3 dye;
        gold::latent({h, h, h}, dye, nullptr, film);
        const Vec3 read = silver::statusM(dye);
        for (int k = 0; k < 3; ++k) {
            foot = std::max(foot, std::fabs(double(clear[k]) - silver::curve[0].density[k]));
            worst = std::max(worst, std::fabs(double(read[k] - clear[k]) - (s.density[k] - silver::curve[0].density[k])));
        }
    }
    std::printf("  off by %.4f at most above clear film, %.3f for clear film\n", worst, foot);
    CHECK(worst < .015 && foot < .04);

    std::puts("Silver's grain follows the data sheet, large crystals in the shadows");
    const CrystalStock stock = colourStock(film), other = colourStock();
    for (int L = 0; L < 3; ++L) {
        for (int c = 1; c < 3; ++c) {
            CHECK(film.coats[L][c].diameter < film.coats[L][c - 1].diameter);
            CHECK(film.coats[L][c].fastest > film.coats[L][c - 1].fastest);
        }
        for (const silver::Reading& r : silver::grain[L]) {
            if (std::fabs(r.density - .32) > .01 && std::fabs(r.density - .85) > .01 && std::fabs(r.density - 1.55) > .01) continue;
            const double rms = granularity(stock, L, 11, {}, r.density).rms;
            std::printf("  layer %d net density %.2f: rms %.1f, sheet %.1f, Gold %.1f\n", L, r.density, rms, r.rms, granularity(other, L, 11, {}, r.density).rms);
            CHECK(std::fabs(rms / r.rms - 1) < .25);
        }
    }
}

static void silverColour() {
    std::puts("Silver prints greys grey under lamps, blue by day");
    const auto print = [](double kelvin, double stop) {
        gold::RenderOptions o;
        o.film = &gold::silverStock(), o.kelvin = kelvin;
        Image grey(4, 4);
        for (float& v : grey.data) v = .18f * float(std::exp2(stop));
        const Image d = gold::negative(grey, o);
        return printLight(Film::Silver, {d.data[0], d.data[1], d.data[2]});
    };
    float last = 0;
    for (int stop = -5; stop <= 6; ++stop) {
        const Vec3 p = print(3200, stop);
        std::printf("  %+d stops: %.4f %.4f %.4f\n", stop, p[0], p[1], p[2]);
        // Within an eighth of a stop, or, near black, a hundredth of the print's scale.
        for (int c : {0, 2}) CHECK(std::fabs(stops(p[c], p[1])) < .125 || std::fabs(encode(p[c]) - encode(p[1])) < .01);
        CHECK(std::fabs(std::log2(p[1] / .18) - stop) < (stop < 3 ? .5 : 1.5));
        CHECK(p[1] > last * 1.1);  // still room for highlights
        last = p[1];
    }
    CHECK(last > 4);
    const Vec3 day = print(6500, 0), lamp = print(2700, 0);
    CHECK(stops(day[2], day[0]) > 1 && stops(lamp[2], lamp[0]) < -.3);
}

static void silverGlow() {
    std::puts("Silver's glow: a ring where the base begins to reflect everything, red first, no light added");
    const gold::Stock& film = gold::silverStock();
    const gold::Glow& g = film.glow;
    const double ring = 2 * g.thickness / std::sqrt(g.index * g.index - 1);
    CHECK(gold::glowKernel(g, ring + 2) > 3 * gold::glowKernel(g, ring - 30));
    double sum = 0;
    for (double r = .5; r < 30000; ++r) sum += gold::glowKernel(g, r) * 2 * 3.14159265358979 * r;
    std::printf("  ring at %.0f um, %.3f of the light returns (%.3f within 30 mm)\n", ring, gold::returned(g), sum);
    CHECK(std::fabs(sum / gold::returned(g) - 1) < .01);

    // A white lamp in the dark, 10 um pixels.
    const int n = 401, mid = n / 2;
    const double pitch = 10;
    std::vector<float> dark(size_t(n) * n * 3), on, off;
    for (int j = -2; j <= 2; ++j)
        for (int i = -2; i <= 2; ++i)
            for (int c = 0; c < 3; ++c) dark[(size_t(mid + j) * n + mid + i) * 3 + c] = 20;
    const gold::Veil v = gold::veil(dark.data(), n, n, film, 3200, pitch);
    gold::exposeGlowing(on = dark, n, n, film, 3200, 1, 1, pitch, v);
    gold::exposeGlowing(off = dark, n, n, film, 3200, 1, 0, pitch, v);
    const auto at = [&](double um, int k) { return on[(size_t(mid) * n + mid + int(um / pitch)) * 3 + k]; };
    for (int k = 0; k < 3; ++k) {
        double a = 0, b = 0;
        for (size_t p = 0; p < on.size() / 3; ++p) a += on[p * 3 + k], b += off[p * 3 + k];
        std::printf("  layer %d: %.5f of the light kept; at 100, %.0f, 600 um %.2g %.2g %.2g\n", k, a / b, ring + 20, at(100, k), at(ring + 20, k), at(600, k));
        CHECK(std::fabs(a / b - 1) < 1e-3);
    }
    CHECK(at(ring + 20, 0) > 1.5 * at(ring - 80, 0) && at(ring + 20, 0) > 2 * at(500, 0));
    CHECK(at(ring + 20, 0) > 4 * at(ring + 20, 1) && at(ring + 20, 1) > 4 * at(ring + 20, 2));

    // A window of the picture gets the same light as the whole.
    const int x0 = 150, y0 = 170, m = 90, edge = gold::scatterReach(film, pitch);
    std::vector<float> window(size_t(m) * m * 3);
    for (int y = 0; y < m; ++y) std::copy_n(&dark[(size_t(y0 + y) * n + x0) * 3], m * 3, &window[size_t(y) * m * 3]);
    gold::exposeGlowing(window, m, m, film, 3200, 1, 1, pitch, v, x0, y0);
    double worst = 0;
    for (int y = edge; y < m - edge; ++y)
        for (int i = edge * 3; i < (m - edge) * 3; ++i)
            worst = std::max(worst, std::fabs(double(window[size_t(y) * m * 3 + i]) - on[(size_t(y0 + y) * n + x0) * 3 + i]));
    CHECK(worst < 1e-5);

    // Lamps cut off at white are taken for lamps; a yellow wall, a grey one and a real highlight for what they are.
    const float white[] = {1, 1, 1}, yellow[] = {1, .9f, .1f}, grey[] = {.5f, .5f, .5f}, bright[] = {30, 30, 30};
    CHECK(gold::lamp(white, 1) > 10 && gold::lamp(yellow, 1) == 1 && gold::lamp(grey, 1) == 1 && gold::lamp(bright, 30) == 1);
    CHECK(gold::lamp(white, 0) == 1);  // nothing in this picture was cut off
    // Where lamps end, the photo says. One that doesn't know: at its brightest pixel, if that reaches white.
    std::vector<float> wall(size_t(50) * 50 * 3, .5f);
    const auto top = [&](double said) { return gold::veil(wall.data(), 50, 50, film, 3200, 40, 0, 0, said).top; };
    CHECK(top(0) == 0 && top(2.5) == 2.5f);
    wall[0] = wall[1] = wall[2] = 3;
    CHECK(top(0) == 3 && top(2.5) == 2.5f);
}

// Light in, light out: nothing here depends on Gold's crystals, or on how light spreads inside its emulsion.
static void goldGlow() {
    std::puts("Gold's glow: what an anti-halation layer lets back, no light added, greys left alone");
    const gold::Stock &film = gold::stillStock(), &old = gold::goldStock();
    const gold::Glow& g = film.glow;
    CHECK(!(old.glow.thickness > 0));  // the old app's Gold keeps its Gaussian
    CHECK(film.id == old.id && gold::projection(5000, film) == gold::projection(5000, old));
    gold::RenderOptions with, without;  // and without a glow the two are one film
    with.film = &film, without.film = &old, with.gate = without.gate = 5.8, with.kelvin = without.kelvin = 4100;
    CHECK(gold::negative(scene(300, 200), with).data == gold::negative(scene(300, 200), without).data);

    const auto share = [](const gold::Stock& s, int k) {  // of a grey's light on layer k, what came back
        const auto light = gold::illuminant(s.white);
        double sum = 0;
        for (int i = 0; i < gold::bands; ++i) sum += light[i] * s.glow.weight[i][k];
        return sum * gold::returned(s.glow, k);
    };
    const gold::Stock& bare = gold::silverStock();
    std::printf("  comes back: red %.4f green %.5f blue %.7f; Silver %.4f %.4f\n", share(film, 0), share(film, 1), share(film, 2), share(bare, 0), share(bare, 1));
    CHECK(share(film, 0) > .001 && share(film, 0) * 10 < share(bare, 0));
    CHECK(share(film, 1) * 4 < share(film, 0) && share(film, 2) * 100 < share(film, 1));

    // On a black picture only what came back is left of a veil.
    const auto back = [&](const gold::Veil& v, int w, int h, double pitch) {
        std::vector<float> black(size_t(w) * h * 3);
        gold::exposeGlowing(black, w, h, film, 6500, 1, 1, pitch, v);
        return black;
    };
    // One white pixel against the kernel itself, at the size of 35 mm and of Super 8.
    const double ring = 2 * g.thickness / std::sqrt(g.index * g.index - 1);
    const auto light = gold::illuminant(6500);
    std::vector<double> kernel[2];  // every quarter of a um
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 2600; ++i) kernel[k].push_back(gold::glowKernel(g, i / 4., k));
    for (double pitch : {9., 1.45}) {
        const int n = int(1200 / pitch) | 1, mid = n / 2;
        std::vector<float> on(size_t(n) * n * 3);
        for (int c = 0; c < 3; ++c) on[(size_t(mid) * n + mid) * 3 + c] = 20;  // over white: not a lamp that was cut off
        const gold::Veil v = gold::veil(on.data(), n, n, film, 6500, pitch);
        const std::vector<float> glow = back(v, n, n, pitch);
        gold::exposeGlowing(on, n, n, film, 6500, 1, 1, pitch, v);
        double worst = 0, kept = 0;
        for (int k = 0; k < 2; ++k) {
            double enters = 0, sum = 0;
            for (int i = 0; i < gold::bands; ++i) enters += 20 * pitch * pitch * light[i] * g.weight[i][k];
            std::vector<double> got(60), want(60);  // rings 10 um wide
            std::vector<int> count(60);
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const double r = pitch * std::hypot(i - mid, j - mid);
                    sum += on[(size_t(j) * n + i) * 3 + k];
                    if (r >= 590) continue;
                    double exact = 0;
                    for (int s = 0; s < 16; ++s)
                        exact += enters / 16 * kernel[k][size_t(pitch * std::hypot(i - mid + (s % 4 - 1.5) / 4, j - mid + (s / 4 - 1.5) / 4) * 4 + .5)];
                    got[size_t(r / 10)] += glow[(size_t(j) * n + i) * 3 + k], want[size_t(r / 10)] += exact, ++count[size_t(r / 10)];
                }
            const double peak = enters * kernel[k][0];
            for (size_t b = 0; b < 60; ++b)
                if (count[b]) worst = std::max(worst, std::fabs(got[b] - want[b]) / count[b] / peak);
            kept = std::max(kept, std::fabs(sum / 20 - 1));
        }
        std::printf("  %.2f um pixels: off the kernel by %.4f of its peak at most, light kept to %.1g\n", pitch, worst, kept);
        CHECK(worst < .03 && kept < 1e-3);
    }
    // Slanting light crosses more of the red layer before it reaches the green one: redder with distance.
    const auto green = [&](double r) { return gold::glowKernel(g, r, 1) / gold::glowKernel(g, r, 0); };
    CHECK(green(100) < green(0) && green(ring + 20) < .85 * green(0) && green(400) < .8 * green(ring + 20));

    // Large even areas keep their light, also white ones, which are no lamps. A window sees what the whole does.
    const int n = 240;
    const double pitch = 9;
    for (float grey : {.01f, .18f, .5f, 1.f})
        for (double kelvin : {3200., 6500.}) {
            std::vector<float> on(size_t(n) * n * 3, grey), off = on;
            const gold::Veil v = gold::veil(on.data(), n, n, film, kelvin, pitch);
            gold::exposeGlowing(on, n, n, film, kelvin, 1, 1, pitch, v), gold::exposeGlowing(off, n, n, film, kelvin, 1, 0, pitch, v);
            double worst = 0;
            for (size_t i = 0; i < on.size(); ++i) worst = std::max(worst, std::fabs(double(on[i]) / off[i] - 1));
            CHECK(worst < (grey < 1 ? 1e-4 : 2e-3));
        }
    // A small lamp that was cut off at white glows as one of 16 x white, its own place keeps the photo's light. For half
    // a picture of sky the extra light is limited to lampLight: 1 + .18 / .5. Below white nothing was cut off.
    const auto beside = [&](bool sky, float white) {
        std::vector<float> on(size_t(n) * n * 3), off;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
                if (sky ? i < 120 : std::hypot(i - 109.5, j - 119.5) < 10) std::fill_n(&on[(size_t(j) * n + i) * 3], 3, white);
        off = on;
        const gold::Veil v = gold::veil(on.data(), n, n, film, 6500, pitch);
        std::vector<float> window(size_t(60) * 50 * 3);
        for (int y = 0; y < 50; ++y) std::copy_n(&on[(size_t(90 + y) * n + 100) * 3], 180, &window[size_t(y) * 180]);
        gold::exposeGlowing(on, n, n, film, 6500, 1, 1, pitch, v), gold::exposeGlowing(off, n, n, film, 6500, 1, 0, pitch, v);
        gold::exposeGlowing(window, 60, 50, film, 6500, 1, 1, pitch, v, 100, 90);
        double worst = 0;
        const int edge = gold::scatterReach(film, pitch);
        for (int y = edge; y < 50 - edge; ++y)
            for (int i = edge * 3; i < (60 - edge) * 3; ++i) worst = std::max(worst, std::fabs(double(window[size_t(y) * 180 + i]) - on[(size_t(90 + y) * n + 100) * 3 + i]));
        CHECK(worst < 1e-5);
        const size_t inside = (size_t(119) * n + 109) * 3, dark = (size_t(119) * n + 125) * 3;
        CHECK(on[inside] < 1.06 * off[inside]);
        return double(back(v, n, n, pitch)[dark]);
    };
    const double lamp = beside(false, 1), sky = beside(true, 1), dimLamp = beside(false, .75f), dimSky = beside(true, .75f);
    std::printf("  red light in the dark 45 um from a white lamp %.4f, from a white sky %.4f of white; %.1f and %.2f times one of .75\n", lamp,
                sky, lamp / dimLamp, sky / dimSky);
    CHECK(std::fabs(lamp / dimLamp / (16 / .75) - 1) < .03 && std::fabs(sky / dimSky / (1.36 / .75) - 1) < .03);
}

static void sharpness() {
    std::puts("fine lines come out as sharp as the films' data sheets say");
    // Modulation transfer at 30 and 60 cycles/mm, %: VERITA 200D stands in for Gold (docs/crystal.md), VISION3 500T for Silver.
    const double sheet[2][2][3] = {{{51, 75, 61}, {16, 32, 28}}, {{87, 80, 57}, {50, 43, 25}}};
    static const CrystalWatch quiet = [](const CrystalProgress&) {};
    const int w = 1000, h = 400;  // of 1 um
    for (int f = 0; f < 2; ++f) {
        double contrast[3][3];
        for (int k = 0; k < 3; ++k) {
            const double lines = k ? 30 * k : 3, turn = 2 * 3.14159265358979 * lines / w;
            Image x(w, h);
            for (size_t i = 0; i < x.data.size(); ++i) x.data[i] = .18f * float(1 + .4 * std::sin(turn * (double(i / 3 % w) + .5)));
            gold::RenderOptions o;
            o.film = &stock(f ? Film::Silver : Film::Gold);
            o.gate = w / 1000., o.seed = 5, o.grain = 1, o.crystalGrain = true, o.everyCrystal = &quiet, o.halo = 1, o.kelvin = f ? 3200 : 6500;
            const Image d = gold::negative(x, o);
            double re[3] = {}, im[3] = {};
            for (size_t i = 0; i < d.data.size(); ++i) {
                const double at = turn * (double(i / 3 % w) + .5);
                re[i % 3] += d.data[i] * std::cos(at), im[i % 3] += d.data[i] * std::sin(at);
            }
            for (int c = 0; c < 3; ++c) contrast[k][c] = std::hypot(re[c], im[c]);
        }
        for (int k = 1; k < 3; ++k)
            for (int c = 0; c < 3; ++c) {
                const double kept = 100 * contrast[k][c] / contrast[0][c];
                std::printf("  %s, layer %d, %d lines/mm: %.0f%%, sheet %.0f%%\n", f ? "Silver" : "Gold", c, 30 * k, kept, sheet[f][k - 1][c]);
                CHECK(std::fabs(kept - sheet[f][k - 1][c]) < 9);
            }
    }
}

static void crystals(bool gpu) {
    std::puts("crystals of both films");
    // Recorded: Gold must not move without anyone noticing. Another compiler may differ in the last digits.
    const Image gold = patch(Film::Gold, CrystalDevice::Cpu), night = patch(Film::Silver, CrystalDevice::Cpu);
    const float was[] = {.7733833f, .7657372f, .7507714f};
    std::printf("  Gold, one pixel: %.7ff, %.7ff, %.7ff\n", gold.data[9000], gold.data[9001], gold.data[9002]);
    for (int c = 0; c < 3; ++c) CHECK(std::fabs(gold.data[9000 + c] - was[c]) < 1e-5);
    CHECK(compare(gold, night, "Gold, Silver").mean > .02);
    if (!gpu) return void(std::puts("  no graphics card: not compared with the CPU"));
    CHECK(compare(night, patch(Film::Silver, CrystalDevice::Vulkan), "Silver, CPU and GPU").max < 1e-4);
    CHECK(compare(gold, patch(Film::Gold, CrystalDevice::Vulkan), "Gold, CPU and GPU").max < 1e-4);
}

int main() {
    silverCurves();
    silverColour();
    silverGlow();
    goldGlow();
    const int w = 96, h = 64;
    Shot shot{{Film::Gold, .5, Format::Super8, 1}, .25, 0, 77};
    Image srgb = scene(w, h);
    for (float& v : srgb.data) v = encode(v);
    Image linear = srgb;
    for (float& v : linear.data) v = decode(v);

    // Light that isn't known: daylight for Gold, a constant between lamp and daylight for Silver.
    const auto lit = [&](Film f, double kelvin) { return proof(linear, {{f, 0, Format::ThirtyFive, 0}, 0, kelvin, 77}).data; };
    CHECK(lit(Film::Gold, 0) == lit(Film::Gold, 6500));
    CHECK(lit(Film::Silver, 0) == lit(Film::Silver, 4300) && lit(Film::Silver, 0) != lit(Film::Silver, 3200));
    for (float v : patch(Film::Silver, CrystalDevice::Cpu, 0).data) CHECK(std::isfinite(v));  // the glow as well
    bool refused = false;
    shot.recipe.push = 3;
    try { proof(linear, shot); } catch (const std::invalid_argument&) { refused = true; }
    CHECK(refused);
    shot.recipe.push = 1;

    bool gpu = true;
    try { std::printf("  %s\n", deviceName(true).c_str()); } catch (const std::exception&) { gpu = false; }
    crystals(gpu);
    if (!gpu) return std::puts("no graphics card: whole frames skipped, they would take minutes"), 0;
    sharpness();
    uint64_t counted = 0;
    int tiles = 0;
    std::vector<int> came(size_t(w) * h);
    CrystalWatch watch = [&](const CrystalProgress& p) {
        counted = p.crystals;
        // The first tile, at the middle, must suit a card that takes 1 us for a um^2: at most .14 s.
        if (!tiles++) CHECK(p.width * p.height * std::pow(5800. / w, 2) < .14e6 && std::abs(p.x - w / 2) < w / 8 && std::abs(p.y - h / 2) < h / 6);
        for (int j = p.y; j < p.y + p.height; ++j)
            for (int i = p.x; i < p.x + p.width; ++i) ++came[size_t(j) * w + i];
    };
    const Image d = develop(linear, shot, watch);
    std::printf("  %d tiles\n", tiles);
    CHECK(tiles > 48 && counted > 1000000 && std::count(came.begin(), came.end(), 1) == w * h);
#ifdef WITH_VULKAN
    loseDevice(1);  // nor does a driver that loses the card on the way
#endif
    CHECK(develop(linear, shot, {}).data == d.data);  // watching changes nothing

    gold::RenderOptions o;
    o.film = &stock(Film::Gold);
    o.ev = .75, o.gate = 5.8, o.push = 1, o.seed = 77, o.halo = 1, o.grain = 1, o.crystalGrain = true;
    o.device = CrystalDevice::Vulkan;
    const CrystalWatch quiet = [](const CrystalProgress&) {};
    o.everyCrystal = &quiet;
    const Image whole = gold::render(srgb, o);
    Image print = d;
    for (size_t p = 0; p < print.data.size() / 3; ++p) {
        float* v = &print.data[p * 3];
        const Vec3 l = gold::positive({v[0], v[1], v[2]});  // the old print; paper.h has its own test
        for (int c = 0; c < 3; ++c) v[c] = encode(l[c]);
    }
    CHECK(compare(print, whole, "print = old render").max == 0);

    // The proof is the new print without grain and glow.
    for (size_t p = 0; p < print.data.size() / 3; ++p) {
        const float* v = &d.data[p * 3];
        const Vec3 l = paper(Film::Gold, printLight(Film::Gold, {v[0], v[1], v[2]}));
        for (int c = 0; c < 3; ++c) print.data[p * 3 + c] = encode(l[c]);
    }
    const Image p = proof(linear, shot);
    CHECK(compare(p, print, "proof ~ print").mean < .03);
    // Stopping: whatever the watch throws comes out.
    struct Stop {};
    CrystalWatch stop = [](const CrystalProgress&) { throw Stop{}; };
    bool stopped = false;
    try { develop(linear, shot, stop); } catch (const Stop&) { stopped = true; }
    CHECK(stopped);
    // Silver's frame has what its proof lacks, grain and a red glow round the lamp, and the same tones.
    Shot night{{Film::Silver, 0, Format::Super8, 0}, 0, 3200, 77};
    const Image s = develop(linear, night), sketch = proof(linear, night);
    Image seen = s;
    for (size_t p = 0; p < seen.data.size() / 3; ++p) {
        float* v = &seen.data[p * 3];
        const Vec3 l = paper(Film::Silver, printLight(Film::Silver, {v[0], v[1], v[2]}));
        for (int c = 0; c < 3; ++c) v[c] = encode(l[c]);
    }
    const Error far = compare(seen, sketch, "Silver, proof ~ print");
    CHECK(far.mean > .001 && far.mean < .06);
    std::puts("emulsion ok");
}
