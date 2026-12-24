// Gold 200 renderer (core/film/gold.*) against 1.0 gold_physics.render (tools/ref_gold.py).
// Deterministic sets match to 1/255; grain is drawn from a different generator, so its noise
// (render minus the grain-free render) is compared by mean, SD and neighbour correlation.
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include "check.h"
#include "film/gold.h"
#include "film/crystal.h"

struct Stats { double mean[3], sd[3], corr[3]; };

static Stats stats(const Image& a, const Image& b) {
    Stats s{};
    size_t n = size_t(a.width) * a.height;
    for (int c = 0; c < 3; ++c) {
        double sum = 0, sq = 0, lag = 0;
        auto d = [&](size_t p) { return double(a.data[p * 3 + c]) - b.data[p * 3 + c]; };
        for (size_t p = 0; p < n; ++p) sum += d(p);
        double m = sum / n;
        for (size_t p = 0; p < n; ++p) sq += (d(p) - m) * (d(p) - m);
        for (int y = 0; y < a.height; ++y)
            for (int x = 0; x + 1 < a.width; ++x) {
                size_t p = size_t(y) * a.width + x;
                lag += (d(p) - m) * (d(p + 1) - m);
            }
        s.mean[c] = m;
        s.sd[c] = std::sqrt(sq / n);
        s.corr[c] = lag / (a.height * (a.width - 1)) / std::max(1e-12, sq / n);
    }
    return s;
}

static FrameInfo info(const Reference& r) {
    FrameInfo f;
    f.frame = r.frame;
    f.seed = r.seed;
    return f;
}

int main() {
    const std::string dir = "tests/ref/gold/";
    const Image input = loadReference(dir + "input").image;
    GoldStage stage;

    std::puts("deterministic vs 1.0");
    Image nograin;
    for (const char* name : {"nograin", "colour"}) {
        Reference ref = loadReference(dir + name);
        CHECK(ref.stage == "gold");
        Image out = stage.apply(input, ref.settings, info(ref));
        CHECK(compare(out, ref.image, name).max <= 1 / 255.);
        if (std::string(name) == "nograin") nograin = out;
    }
    Reference base = loadReference(dir + "nograin");

    std::puts("grain statistics vs 1.0 (C++ | 1.0): mean, SD, neighbour correlation");
    for (const char* name : {"grain", "discrete"}) {
        Reference ref = loadReference(dir + name);
        Image out = stage.apply(input, ref.settings, info(ref));
        Stats a = stats(out, nograin), b = stats(ref.image, base.image);
        for (int c = 0; c < 3; ++c) {
            std::printf("  %-9s %d  %+.5f %+.5f | %.5f %.5f | %+.3f %+.3f\n", name, c, a.mean[c], b.mean[c],
                        a.sd[c], b.sd[c], a.corr[c], b.corr[c]);
            CHECK(b.sd[c] > 1e-4);
            CHECK(std::fabs(a.sd[c] / b.sd[c] - 1) < .1);
            CHECK(std::fabs(a.mean[c] - b.mean[c]) < .15 * b.sd[c]);
            CHECK(std::fabs(a.corr[c] - b.corr[c]) < .08);
        }
        // Region offsets keep the grain hash in place: a crop rendered as a region equals the full render's crop.
        Image crop(64, 48);
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64 * 3; ++x) crop.data[size_t(y) * 64 * 3 + x] = input.data[size_t(y + 16) * 128 * 3 + 30 * 3 + x];
        FrameInfo f = info(ref);
        f.fullWidth = 128, f.fullHeight = 96, f.x = 30, f.y = 16;
        Image region = stage.apply(crop, ref.settings, f);
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64 * 3; ++x)
                CHECK(region.data[size_t(y) * 64 * 3 + x] == out.data[size_t(y + 16) * 128 * 3 + 30 * 3 + x]);
    }

    // Grey normalization: an 18% flat spectrum under the 6500 K illuminant gives the reference exposure.
    auto ill = gold::illuminant(6500);
    double grey[gold::bands];
    for (int i = 0; i < gold::bands; ++i) grey[i] = .18 * ill[i];
    for (float v : gold::exposeSpectrum(grey)) CHECK(std::fabs(std::log10(v) - gold::reference) < 1e-5);
    // Expected density grows with exposure; push raises density and grain, as in 1.0 test_halation.
    gold::Vec3 lo, hi;
    gold::latent({.01f, .01f, .01f}, lo);
    gold::latent({.1f, .1f, .1f}, hi);
    for (int c = 0; c < 3; ++c) CHECK(hi[c] > lo[c]);
    CHECK(gold::pushPull(2).density > 1 && gold::pushPull(-2).grain < 1);
    CHECK(std::fabs(gold::development() - 1) < 1e-12);
    bool threw = false;
    try { gold::pushPull(4); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    // Flicker moves ev from exposure to exposure, as 1.0 passes Exposure/10 + flicker to gold_physics.render.
    {
        auto numbers = loadReference(dir + "nograin").settings.numbers();
        numbers["Flicker"] = 100;
        const Settings flicker(numbers, {});
        FrameInfo f0, f1;
        f1.frame = 1;
        CHECK(stage.apply(input, flicker, f0).data != stage.apply(input, flicker, f1).data);
        numbers["Flicker"] = 0;
        CHECK(stage.apply(input, Settings(numbers, {}), f0).data == stage.apply(input, Settings(numbers, {}), f1).data);
    }
    // Full-frame mode 2 shares the microscope's stochastic cloud field. Compare the
    // difference of two seeds to cancel the two models' distinct mean curves.
    {
        CHECK(findControl("Discrete sites")->max == 3);
        constexpr int w = 45, h = 89;
        const int full = 6000;
        Image grey(w, h);
        std::fill(grey.data.begin(), grey.data.end(), .18f);
        CrystalSettings cs;
        const CrystalStock stock = colourStock();
        const CrystalRegion region{50, 35, w, h};
        std::vector<float> a, b;
        renderStatistical(stock, cs, 11, 3, full, full, region, grey, &a);
        renderStatistical(stock, cs, 12, 3, full, full, region, grey, &b);
        std::vector<float> exposure(grey.data.size(), float(std::pow(10., gold::reference)));
        Image n1(w, h), n2(w, h);
        addCrystalNoise(n1, exposure, cs, 11, 3, 50, 35, 36000. / full, 1);
        addCrystalNoise(n2, exposure, cs, 12, 3, 50, 35, 36000. / full, 1);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < w * h; ++i) {
                const size_t j = size_t(c) * w * h + i;
                CHECK(std::fabs(a[j] - b[j] - (n1.data[i*3+c] - n2.data[i*3+c])) < 2e-6);
            }
        FrameInfo frame;
        frame.fullWidth = frame.fullHeight = full;
        frame.x = 50;
        frame.y = 35;
        const Settings grade({{"Renderer", 1}, {"Grain", 100}, {"Discrete sites", 2}});
        const Image developed = stage.apply(grey, grade, frame);
        CHECK(developed.data == stage.apply(grey, grade, frame).data);
        CHECK(developed.data != stage.apply(grey, grade.with("Discrete sites", 0), frame).data);
        CHECK(developed.data != stage.apply(grey, grade.with("Grain", 0), frame).data);
        CHECK(stage.apply(grey, grade.with("Grain", 0), frame).data ==
              stage.apply(grey, Settings({{"Renderer", 1}}), frame).data);
        CHECK(developed.data == stage.apply(grey, grade.with("Size", 10), frame).data);
        CHECK(stage.apply(grey, grade.with("Mix", 0), frame).data == grey.data);
        ++frame.frame;
        CHECK(developed.data != stage.apply(grey, grade, frame).data);
        // "Every crystal" is the statistical grain until a photo export asks for the crystals.
        const Settings every = grade.with("Discrete sites", 3);
        CHECK(stage.apply(grey, every, frame).data == stage.apply(grey, grade, frame).data);
        // A padded crop has the same noise in its interior, including across strip edges.
        Image crop(25, 43);
        std::fill(crop.data.begin(), crop.data.end(), .18f);
        --frame.frame;
        frame.x += 9;
        frame.y += 36;
        const Image part = stage.apply(crop, grade, frame);
        for (int y = 4; y < crop.height - 4; ++y)
            for (int x = 4; x < crop.width - 4; ++x)
                for (int c = 0; c < 3; ++c)
                    CHECK(part.data[(y * crop.width + x)*3 + c] == developed.data[((36+y)*w + 9+x)*3 + c]);
    }
    // Renderer 0 leaves the stage disabled.
    CHECK(stage.apply(input, Settings(), FrameInfo()).data == input.data);
    std::puts("PASS gold");
}
