// Looking closer shows the crystals that made the negative: averaged back, the density is the negative's own.
#include <algorithm>
#include <chrono>
#include "check.h"
#include "closer.h"
#include "emulsion.h"
#include "exposure.h"
#include "film.h"
#include "film/crystal.h"
using namespace latent;

static Image scene(int w, int h) {  // linear: a ramp with colour, checks, black, and a lamp far over white
    Image x(w, h);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            float* p = &x.data[(size_t(j) * w + i) * 3];
            const float v = (i / 5 + j / 4) % 4 ? 1.2f * std::pow(float(i) / float(w), 2.f) : 0;
            p[0] = v, p[1] = v * (.4f + .6f * float(j) / float(h)), p[2] = v * (1 - .7f * float(j) / float(h));
            if (std::hypot(i - w * .7, j - h * .3) < 3) p[0] = p[1] = p[2] = 8;
        }
    return x;
}

struct Off { double worst = 0, rms = 0; };
// The view of whole pixels x0.., y0.. drawn at n x n points each, read as light, against the negative.
static Off against(const Image& negative, const Image& linear, const Shot& shot, int x0, int y0, int w, int h, int n, bool cpu) {
    const double pitch = gate(shot.recipe.format) * 1000 / std::max(linear.width, linear.height);
    const Image v = closer(linear, shot, (x0 + w / 2.) / linear.width, (y0 + h / 2.) / linear.height, pitch / n, w * n, h * n, cpu);
    Off off;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
            for (int c = 0; c < 3; ++c) {
                double light = 0;
                for (int b = 0; b < n; ++b)
                    for (int a = 0; a < n; ++a) light += std::pow(10., -v.data[((size_t(j) * n + b) * w * n + i * n + a) * 3 + c]);
                const double e = -std::log10(light / (n * n)) - negative.data[((size_t(y0) + j) * linear.width + x0 + i) * 3 + c];
                off.worst = std::max(off.worst, std::abs(e)), off.rms += e * e / (w * h * 3);
            }
    off.rms = std::sqrt(off.rms);
    std::printf("  %d points a pixel (%.3f um): worst %.5f, rms %.5f\n", n, pitch / n, off.worst, off.rms);
    return off;
}

// Silver's glow comes from the whole picture, however small the view.
static void silver(bool gpu) {
    const int w = gpu ? 580 : 1160, h = gpu ? 60 : 12;
    Shot shot;
    shot.recipe = {Film::Silver, .5, Format::Super8, 1};
    shot.meter = .25, shot.kelvin = 3400, shot.seed = 78, shot.white = 8;  // the lamp was cut off
    const Image linear = scene(w, h), negative = develop(linear, shot, {}, !gpu);
    CHECK(compare(closer(linear, shot, .5, .5, 5800. / w, w, h, !gpu), negative, "Silver, at its pixels").max < 2e-5);
    for (int x : {0, w / 2, w * 7 / 10 - 4}) CHECK(against(negative, linear, shot, x, h / 3 - 2, 8, 5, 8, !gpu).worst < 1e-3);
    CHECK(closer(linear, shot, .5, .5, 1, 64, 40, !gpu, glowOf(linear, shot).get()).data == closer(linear, shot, .5, .5, 1, 64, 40, !gpu).data);
    shot.recipe.film = Film::Gold;
    CHECK(glowOf(linear, shot));  // its anti-halation layer lets a trace through
    CHECK(closer(linear, shot, .7, .3, 1, 64, 40, !gpu, glowOf(linear, shot).get()).data == closer(linear, shot, .7, .3, 1, 64, 40, !gpu).data);
}

// The crystals one by one are the negative's own: as many as were developed, and each has its dye where it lies.
static void crystals(const Image& linear, const Shot& shot, bool gpu) {
    uint64_t made = 0, developed = 0;
    const CrystalWatch count = [&](const CrystalProgress& p) { made = p.crystals, developed = p.developed; };
    for (Film f : {Film::Gold, Film::Silver}) {  // all of a very small film
        gold::RenderOptions o;
        o.film = &stock(f), o.gate = .06, o.seed = 7, o.grain = 1, o.crystalGrain = true, o.everyCrystal = &count, o.halo = 1, o.push = 1;
        o.device = gpu ? CrystalDevice::Vulkan : CrystalDevice::Cpu;
        const Image small = scene(30, 20);
        gold::negative(small, o);
        const std::vector<Crystal> all = gold::crystals(small, o, 30, 20, 60, 40, 3);
        std::printf("  %zu crystals listed, %llu made\n", all.size(), (unsigned long long)made);
        CHECK(made > 100000 && all.size() == made && uint64_t(std::count_if(all.begin(), all.end(), [](const Crystal& c) { return c.developed; })) == developed);
    }

    // Soft clouds of dye around the developed ones give the close-up, and a mirrored one does not. In an even shadow:
    // nothing but the crystals can make them alike, and there are couplers for all of them.
    Image dark(linear.width, linear.height);
    std::fill(dark.data.begin(), dark.data.end(), .18f / 16);
    Shot night;
    night.recipe = {Film::Silver, 0, Format::Super8, 0}, night.kelvin = 3200, night.seed = 77;
    const int w = 150, h = 100;
    const double p = .2, side = 10;  // um; crystals `side` / 2 outside still reach in
    const Image view = closer(dark, night, .5, .5, p, w, h, !gpu);
    std::vector<double> clouds(view.data.size());
    for (const Grain& g : grains(dark, night, .5, .5, w * p + side, h * p + side, 3)) {
        if (!g.developed) continue;
        const double sigma = 2.3 * g.size, mass = (g.plate ? .7854 * g.size * g.size : g.thick * g.thick) * g.thick / (sigma * sigma);
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) {
                const double r = std::hypot((i + .5) * p + side / 2 - g.x, (j + .5) * p + side / 2 - g.y) / sigma;
                if (r < 3) clouds[(size_t(j) * w + i) * 3 + g.dye] += mass * std::exp(-r * r / 2);
            }
    }
    const auto alike = [&](int c, bool mirrored) {
        double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) {
                const double u = clouds[(size_t(j) * w + i) * 3 + c], v = view.data[(size_t(j) * w + (mirrored ? w - 1 - i : i)) * 3 + c];
                a += u, b += v, aa += u * u, bb += v * v, ab += u * v;
            }
        const double n = w * h;
        return (ab - a * b / n) / std::sqrt((aa - a * a / n) * (bb - b * b / n));
    };
    for (int c = 0; c < 3; ++c) {
        std::printf("  dye %d: clouds and close-up %.3f alike, mirrored %.3f\n", c, alike(c, false), alike(c, true));
        CHECK(alike(c, false) > .9 && std::fabs(alike(c, true)) < .5);
    }

    // Any window shows the same ones, each layer's from its surface, the deepest first.
    const auto wide = grains(linear, shot, .5, .5, 40, 30, 1), part = grains(linear, shot, .5, .5, 20, 10, 1);
    size_t same = 0;
    for (const Grain& a : part)
        for (const Grain& b : wide)
            same += std::fabs(b.x - 10 - a.x) < .01 && std::fabs(b.y - 10 - a.y) < .01 && a.size == b.size && a.angle == b.angle && a.random == b.random && a.latent == b.latent;
    CHECK(part.size() > 100 && same == part.size());
    CHECK(std::is_sorted(part.begin(), part.end(), [](const Grain& a, const Grain& b) { return a.depth > b.depth; }));
    for (const Grain& g : part) {
        const float under = g.depth * 11 - 4 * float(2 - g.dye);  // um below its layer's surface
        CHECK(under > -.01 && under < 1.01 && g.x > -.01 && g.x < 20.01 && g.y > -.01 && g.y < 10.01 && g.reached);
        CHECK(g.thick < g.size && g.plate == (g.thick < .5 * g.size) && g.angle > 0 && g.angle < 6.2832 && g.random > 0 && g.random < 1);
    }
    // Off the picture there are none, and a window too large to list is narrowed to its middle.
    for (const Grain& g : grains(linear, shot, 0, 1, 20, 20, 1)) CHECK(g.x > 9.99 && g.y < 10.01);
    const auto [left, right] = std::ranges::minmax(grains(linear, shot, .5, .5, 600, 300, 2), {}, &Grain::x);
    std::printf("  600 um of film: from %.1f to %.1f\n", left.x, right.x);
    CHECK(std::fabs(left.x - (300 - 86.6)) < .5 && std::fabs(right.x - (300 + 86.6)) < .5);
    const auto refuses = [&](double x, double width, double slice) {
        try { grains(linear, shot, x, .5, width, 10, slice); } catch (const std::invalid_argument&) { return true; }
        return false;
    };
    CHECK(refuses(1.1, 10, 1) && refuses(NAN, 10, 1) && refuses(.5, 0, 1) && refuses(.5, INFINITY, 1) && refuses(.5, 10, 0) && refuses(.5, 10, 3.1));
}

int main() {
    bool gpu = true;
    try { std::printf("  %s\n", deviceName(true).c_str()); } catch (const std::exception&) { gpu = false; }
    if (!gpu) std::puts("  no graphics card: a smaller negative on the processor");
    silver(gpu);
    const int w = gpu ? 580 : 1160, h = gpu ? 60 : 12;  // pixels of 10 or 5 um: a strip of film
    Shot shot;
    shot.recipe = {Film::Gold, .5, Format::Super8, 1};
    shot.meter = .25, shot.kelvin = 5200, shot.seed = 77;
    const Image linear = scene(w, h);
    const Image negative = develop(linear, shot, {}, !gpu);
    crystals(linear, shot, gpu);

    // At the negative's own pixels it is the negative, edges and corners included.
    const Image same = closer(linear, shot, .5, .5, 5800. / w, w, h, !gpu);
    CHECK(compare(same, negative, "at its pixels").max < 2e-5);
    // Closer: the same light in every pixel. The lamp, the ramp and the left edge.
    const int y = h / 3 - 2;
    for (int x : {0, w / 2, w * 7 / 10 - 4})
        for (int n : {3, 8}) CHECK(against(negative, linear, shot, x, y, 8, 5, n, !gpu).worst < 1e-3);
    CHECK(against(negative, linear, shot, w / 2, y, 4, 3, gpu ? 60 : 30, !gpu).worst < .01);  // .17 um

    // Another position shows the same crystals, moved: no jumps while panning.
    const double pitch = 5800. / w, p = .25;
    const Image a = closer(linear, shot, .5, .5, p, 160, 90, !gpu);
    const Image b = closer(linear, shot, .5 + 30 * p / (w * pitch), .5 - 12 * p / (h * pitch), p, 160, 90, !gpu);
    double moved = 0, spread = 0;
    for (int j = 12; j < 90; ++j)
        for (int i = 0; i < 130 * 3; ++i) {
            const float v = b.data[size_t(j) * 480 + size_t(i)];
            moved = std::max(moved, double(std::abs(a.data[size_t(j - 12) * 480 + size_t(i) + 90] - v)));
            spread = std::max(spread, double(v));
        }
    CHECK(moved == 0 && spread > .3);
    // So does another zoom: .1 um read as light over .4 um is the view at .4 um, unlike the same a point aside.
    const Image fine = closer(linear, shot, .5, .5, .1, 640, 320, !gpu), coarse = closer(linear, shot, .5, .5, .4, 160, 80, !gpu);
    double here = 0, aside = 0;
    for (int j = 0; j < 80; ++j)
        for (int i = 0; i < 159; ++i) {
            double light = 0;
            for (int v = 0; v < 4; ++v)
                for (int u = 0; u < 4; ++u) light += std::pow(10., -fine.data[(size_t(j * 4 + v) * 640 + size_t(i * 4 + u)) * 3 + 1]);
            const double d = -std::log10(light / 16);
            here += std::pow(d - coarse.data[(size_t(j) * 160 + size_t(i)) * 3 + 1], 2);
            aside += std::pow(d - coarse.data[(size_t(j) * 160 + size_t(i) + 1) * 3 + 1], 2);
        }
    std::printf("  between zooms %.4f, a point aside %.4f\n", std::sqrt(here / 12720), std::sqrt(aside / 12720));
    CHECK(here * 25 < aside);

    // Past the picture the film is clear.
    const Image corner = closer(linear, shot, 0, 0, .5, 100, 60, !gpu);
    double outside = 0;
    for (int j = 0; j < 60; ++j)
        for (int i = 0; i < 100; ++i)
            if (i < 50 || j < 30) outside = std::max(outside, double(corner.data[(size_t(j) * 100 + size_t(i)) * 3]));
    CHECK(outside == 0);
    CHECK(closer(linear, shot, 1, 1, .5, 100, 60, !gpu).data.back() == 0);

    const auto refuses = [&](double x, double y0, double at, int width) {
        try { closer(linear, shot, x, y0, at, width, 10, true); } catch (const std::invalid_argument&) { return true; }
        return false;
    };
    CHECK(refuses(1.1, .5, 1, 10) && refuses(NAN, .5, 1, 10) && refuses(.5, .5, 0, 10) && refuses(.5, .5, 2 * pitch, 10) && refuses(.5, .5, 1, 0));
    if (gpu) {
        const Image same2 = closer(linear, shot, .5, .5, p, 160, 90, true);
        CHECK(compare(same2, a, "processor = card").max < 1e-4);
        const Image big(6000, 4000);
        Shot full;
        for (int round = 0; round < 4; ++round) {
            full.recipe.film = round < 2 ? Film::Gold : Film::Silver;
            const auto glow = glowOf(big, full);
            const auto start = std::chrono::steady_clock::now();
            closer(big, full, .5, .5, .2, 1400, 900, false, glow.get());
            if (round % 2) std::printf("  1400 x 900 at .2 um, %s: %.0f ms\n", round < 2 ? "Gold" : "Silver", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
    }
    std::puts("closer ok");
}
