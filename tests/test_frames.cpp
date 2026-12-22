// frames.py, temporal.py, tube.py and lab.damage against 1.0 references (tools/ref_frames.py).
// Deterministic sets match to 1/255; *_stat sets use NumPy randomness in 1.0, replaced by a
// counter hash in 2.0, so they are compared by statistics. Run from the repository root.
#include <cmath>
#include <cstdio>
#include <string>
#include "check.h"
#include "frames.h"
#include "graph.h"

static const std::string dir = "tests/ref/frames/";
static const double LEVEL = 1.0 / 255 + 1e-6;

static FrameInfo info(const Reference& r) {
    FrameInfo f;
    f.frame = r.frame;
    f.seed = r.seed;
    return f;
}

static double meanAbs(const Image& a, const Image& b) {
    double s = 0;
    for (size_t i = 0; i < a.data.size(); ++i) s += std::fabs(double(a.data[i]) - b.data[i]);
    return s / a.data.size();
}

// Mean and SD of one channel over rows y0..y1.
static void rowStats(const Image& x, int y0, int y1, int c, double& mean, double& sd) {
    double s = 0, s2 = 0;
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int xx = 0; xx < x.width; ++xx) {
            double v = x.data[(size_t(y) * x.width + xx) * 3 + c] * 255;
            s += v, s2 += v * v, ++n;
        }
    mean = s / n, sd = std::sqrt(std::max(0.0, s2 / n - mean * mean));
}

static int changed(const Image& a, const Image& b) {
    int n = 0;
    for (size_t i = 0; i < a.data.size(); i += 3)
        n += a.data[i] != b.data[i] || a.data[i + 1] != b.data[i + 1] || a.data[i + 2] != b.data[i + 2];
    return n;
}

int main() {
    const Image input = loadReference(dir + "input").image, tall = loadReference(dir + "input_tall").image;
    const Image small = loadReference(dir + "input_small").image;
    FrameStage frames;

    std::puts("frames vs 1.0");
    for (const char* name : {"gate", "sprockets", "super8", "portrait"}) {
        Reference ref = loadReference(dir + name);
        Image out = frames.apply(std::string(name) == "portrait" ? tall : input, ref.settings, info(ref));
        CHECK(compare(out, ref.image, name).max <= LEVEL);
        // The second frame reuses the kept masks; another size or seed must not.
        CHECK(frames.apply(std::string(name) == "portrait" ? tall : input, ref.settings, info(ref)).data == out.data);
        auto numbers = ref.settings.numbers();
        numbers["Seed"] += 1;
        const Settings other(numbers, ref.settings.texts());
        CHECK(frames.apply(input, other, info(ref)).data == FrameStage().apply(input, other, info(ref)).data);
        CHECK(frames.apply(small, other, info(ref)).data == FrameStage().apply(small, other, info(ref)).data);
    }
    {
        // Instant paper: the print and sheen are deterministic; the paper fibre noise is drawn.
        Reference ref = loadReference(dir + "instant");
        Image out = frames.apply(input, ref.settings, info(ref));
        int w = input.width, h = input.height, s = std::min(w, h);
        int side = int(std::nearbyint(s * .06)), bottom = int(std::nearbyint(s * .182));
        Image a(w - 2 * side - 6, h - side - bottom - 6), b = a;
        for (int y = 0; y < a.height; ++y)
            for (int x = 0; x < a.width * 3; ++x) {
                size_t i = (size_t(y + side + 3) * w + side + 3) * 3 + x;
                a.data[size_t(y) * a.width * 3 + x] = out.data[i], b.data[size_t(y) * a.width * 3 + x] = ref.image.data[i];
            }
        CHECK(compare(a, b, "instant print").max <= LEVEL);
        for (int c = 0; c < 3; ++c) {
            double m1, s1, m2, s2;
            rowStats(out, h - bottom + 3, h, c, m1, s1);
            rowStats(ref.image, h - bottom + 3, h, c, m2, s2);
            std::printf("  paper ch%d mean %.2f/%.2f sd %.2f/%.2f (levels, 2.0/1.0)\n", c, m1, m2, s1, s2);
            CHECK(std::fabs(m1 - m2) < 1 && s1 > .5 * s2 && s1 < 2 * s2);
        }
    }
    for (const char* name : {"rough_stat", "super8_stat", "instant_stat"}) {
        // Same layout, different draws (rough edges, hole flicker, stains, scratches): the drawn
        // effect, measured against the render with those controls at 0, has a similar size.
        Reference ref = loadReference(dir + name);
        auto base = ref.settings.numbers();
        for (const char* k : {"Gate roughness", "Gate flicker", "Instant chemistry", "Instant scratches"}) base[k] = 0;
        Image out = frames.apply(input, ref.settings, info(ref)), plain = frames.apply(input, Settings(base, {}), info(ref));
        compare(out, ref.image, name);
        double c = meanAbs(out, plain), p = meanAbs(ref.image, plain);
        std::printf("    effect %.4f (1.0 %.4f)\n", c, p);
        CHECK(c > .5 * p && c < 2 * p);
    }
    std::puts("temporal");
    CHECK(temporal::exposure(1001, 24000, 1001, Settings({{"Film fps", 24}}, {})) == 1002);
    CHECK(temporal::exposure(100, 30, 1, Settings({{"Film fps", 24}}, {})) == 80);
    CHECK(temporal::exposure(7, 30000, 1001, Settings({{"Film fps", 18}}, {})) == 4);
    CHECK(temporal::exposure(7, 30, 1, Settings()) == 7);
    {
        Reference ref = loadReference(dir + "dust_stat");
        Image out = DustStage().apply(small, ref.settings, info(ref));
        int c = changed(out, small), p = changed(ref.image, small);
        std::printf("  dust specks: %d px (1.0 %d)\n", c, p);
        CHECK(c > .6 * p && c < 1.6 * p);
        for (size_t i = 0; i < out.data.size(); ++i)
            if (out.data[i] != small.data[i]) CHECK(out.data[i] == 33 / 255.f || out.data[i] == 223 / 255.f);
        // Without a film clock the specks change every frame.
        auto plain = ref.settings.numbers();
        plain["Film fps"] = 0;
        FrameInfo f = info(ref);
        Image a = DustStage().apply(small, Settings(plain, {}), f);
        f.frame++;
        CHECK(changed(DustStage().apply(small, Settings(plain, {}), f), a) > 0);
        // Dust life 6: consecutive exposures replace about one speck in six.
        f = info(ref);
        f.frame++;
        int moved = changed(DustStage().apply(small, ref.settings, f), out);
        std::printf("  dust next exposure: %d px differ\n", moved);
        CHECK(moved > 0 && moved < .6 * c);
    }
    {
        Reference ref = loadReference(dir + "scratches_stat");
        Image out = ScratchStage().apply(small, ref.settings, info(ref));
        auto columns = [&](const Image& x) {
            int n = 0;
            for (int xx = 0; xx < x.width; ++xx) {
                bool d = false;
                for (int y = 0; y < x.height; ++y) d |= x.data[(size_t(y) * x.width + xx) * 3] != small.data[(size_t(y) * x.width + xx) * 3];
                n += d;
            }
            return n;
        };
        int c = columns(out), p = columns(ref.image);
        std::printf("  scratch columns %d (1.0 %d), mean change %.4f (1.0 %.4f)\n", c, p, meanAbs(out, small), meanAbs(ref.image, small));
        CHECK(c >= 1 && c <= 5 && p >= 1 && p <= 5);
        CHECK(meanAbs(out, small) < 4 * meanAbs(ref.image, small) + 1e-3);
    }
    for (const char* name : {"weave", "weave_plain"}) {
        Reference ref = loadReference(dir + name);
        Plane out = temporal::weaveImage(pil::fromImage(small), ref.settings, ref.frame, ref.settings.number("weave.a"),
                                         ref.settings.number("weave.b"));
        CHECK(compare(pil::toImage(out), ref.image, name).max <= LEVEL);
    }
    {
        // Hash noise: unit normal, uncorrelated; value noise smooth along exposures.
        double s = 0, s2 = 0, lag = 0, prev = 0;
        const int N = 200000;
        uint64_t k = rnd::key({1, 2, 3});
        for (int i = 0; i < N; ++i) {
            double v = rnd::normal(k, i);
            s += v, s2 += v * v, lag += v * prev, prev = v;
        }
        double mean = s / N, sd = std::sqrt(s2 / N - mean * mean), corr = lag / N;
        std::printf("  hash normal mean %.4f sd %.4f lag-1 %.4f\n", mean, sd, corr);
        CHECK(std::fabs(mean) < .01 && std::fabs(sd - 1) < .01 && std::fabs(corr) < .01);
        Settings p({{"Seed", 11}, {"Weave", 100}}, {});
        // 1.0 (Seed 11, 3000 exposures): mean -0.008, SD 0.82, mean step 0.35.
        double f0 = temporal::flicker(p, 0), fs = 0, fs2 = 0, step = 0;
        for (int e = 1; e <= 3000; ++e) {
            double v = temporal::flicker(p, e);
            fs += v, fs2 += v * v, step += std::fabs(v - f0) / 3000, f0 = v;
        }
        double fm = fs / 3000, fsd = std::sqrt(fs2 / 3000 - fm * fm);
        std::printf("  flicker mean %.3f sd %.3f mean step %.3f\n", fm, fsd, step);
        CHECK(std::fabs(fm) < .1 && fsd > .6 && fsd < 1.0 && step > .25 && step < .45);
        for (int e = 0; e < 500; ++e) {
            double a, b, m = .008;
            temporal::weave(p, e, m, a, b);
            CHECK(a >= 0 && a <= 2 * m && b >= .6 * m - 1e-12 && b <= 1.4 * m + 1e-12);
        }
    }
    {
        // Seeking: every motion and frame effect is a pure function of (Seed, exposure).
        Settings p({{"Film fps", 24}, {"Seed", 9}, {"Dust", 80}, {"Dust life", 4}, {"Scratches", 70}, {"Scratch drift", 60},
                    {"Weave", 80}, {"Jitter", 30}, {"Breathing", 40}, {"Frame style", 3}, {"Gate flicker", 100}}, {});
        Graph g;
        std::vector<Image> forward;
        FrameInfo f;
        for (f.frame = 0; f.frame < 12; ++f.frame) forward.push_back(g.run(small, p, f));
        for (int e : {7, 2, 11, 0, 5}) {
            f.frame = e;
            CHECK(g.run(small, p, f).data == forward[e].data);
        }
        CHECK(forward[3].data != forward[4].data);
    }

    std::puts("tube vs 1.0");
    {
        Reference ref = loadReference(dir + "tube");
        CHECK(compare(TubeStage().apply(small, ref.settings, info(ref)), ref.image, "tube").max <= LEVEL);
        // Renderer 2 ends the graph with the tube read, as engine.render returns it.
        CHECK(Graph().run(small, ref.settings, info(ref)).data == TubeStage().apply(small, ref.settings, info(ref)).data);
        Tube t;
        for (int i = 0; i < 3; ++i) {
            Reference r = loadReference(dir + "tube_seq" + std::to_string(i));
            std::string label = "tube read " + std::to_string(i);
            CHECK(compare(t.read(small, r.settings, r.settings.number("dt")), r.image, label.c_str()).max <= LEVEL);
        }
        Reference wide = loadReference(dir + "tube_wide");
        CHECK(compare(TubeStage().apply(loadReference(dir + "input_wide").image, wide.settings, info(wide)), wide.image,
                      "tube downscaled").max <= LEVEL);
    }

    std::puts("damage vs 1.0");
    for (const char* name : {"damage", "damage_iso"}) {
        Reference ref = loadReference(dir + name);
        CHECK(compare(DamageStage().apply(small, ref.settings, info(ref)), ref.image, name).max <= LEVEL);
    }
    {
        Reference ref = loadReference(dir + "damage_stat");
        Image out = DamageStage().apply(small, ref.settings, info(ref));
        double c = meanAbs(out, small), p = meanAbs(ref.image, small);
        std::printf("  damage_stat change %.4f (1.0 %.4f), difference mean %.4f\n", c, p, meanAbs(out, ref.image));
        // Mottle and edge-fog weights are drawn; the effect size stays within a factor of two.
        CHECK(c > .5 * p && c < 2 * p);
        // The tone stage's luma (1.0 `y`) passes through to the grain stage.
        Image lit = small;
        lit.luma.assign(size_t(lit.width) * lit.height, .5f);
        CHECK(DamageStage().apply(lit, ref.settings, info(ref)).luma == lit.luma);
        // Out-of-range choices from a grade throw instead of reading past the tables.
        for (const char* key : {"Storage", "Character"}) {
            auto numbers = ref.settings.numbers();
            numbers[key] = 7;
            bool threw = false;
            try { DamageStage().apply(small, Settings(numbers, ref.settings.texts()), info(ref)); } catch (const std::exception&) { threw = true; }
            CHECK(threw);
        }
    }
    {
        Image a(2, 1), b(2, 1);
        a.data[4] = NAN;
        CHECK(!(compare(a, b, "NaN pixel").max <= 1));  // a NaN pixel fails every tolerance
    }
    std::puts("PASS frames");
}
