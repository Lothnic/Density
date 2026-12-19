// Tonal path against 1.0 references (tools/ref_tone.py). Run from the repository root.
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "check.h"
#include "tone.h"

static Json readJson(const std::string& path) {
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return Json::parse(text.str());
}

struct Stats { double mean = 0, sd = 0, lag1 = 0, lag3 = 0; };

static Stats stats(const std::vector<double>& v) {
    Stats s;
    for (double a : v) s.mean += a / v.size();
    for (double a : v) s.sd += (a - s.mean) * (a - s.mean) / v.size();
    s.sd = std::sqrt(s.sd);
    auto lag = [&](size_t k) {
        double c = 0;
        for (size_t i = 0; i + k < v.size(); ++i) c += (v[i] - s.mean) * (v[i + k] - s.mean);
        return c / (v.size() - k) / (s.sd * s.sd);
    };
    s.lag1 = lag(1), s.lag3 = lag(3);
    return s;
}

int main() {
    const std::string dir = "tests/ref/tone/";
    const double level = 1 / 255.;
    const Image chart = loadReference(dir + "input").image;
    ToneStage tone;
    SaturationStage saturation;
    std::puts("engine.render tonal path vs 1.0");
    for (const char* name : {"render_defaults", "render_look", "render_high", "render_low"}) {
        Reference ref = loadReference(dir + name);
        Image out = saturation.apply(tone.apply(chart, ref.settings, {}), ref.settings, {});
        for (float& v : out.data) v = std::clamp(v, 0.f, 1.f);  // render(precise=True) clips
        CHECK(compare(out, ref.image, name).max <= level);
    }
    std::puts("curves.apply / hsl.apply vs 1.0");
    const Image sweep = loadReference(dir + "sweep").image;
    for (const char* name : {"curves_mixed", "curves_invert", "hsl_mixed", "hsl_extreme"}) {
        Reference ref = loadReference(dir + name);
        Image out = sweep;
        (ref.stage == "curves" ? curves : hsl)(out, ref.settings);
        CHECK(compare(out, ref.image, name).max <= level);
    }
    // Neutral grade passes through bit-exact.
    CHECK(saturation.apply(tone.apply(chart, {}, {}), {}, {}).data == chart.data);

    // Flash is placed in the full frame: a region with its offset matches the full render.
    Settings flash({{"Flash", 100}}, {});
    Image full = tone.apply(chart, flash, {}), region(64, 96);
    for (int y = 0; y < 96; ++y)
        for (int x = 0; x < 64 * 3; ++x) region.data[y * 64 * 3 + x] = chart.data[y * 128 * 3 + 64 * 3 + x];
    FrameInfo at;
    at.x = 64, at.fullWidth = 128, at.fullHeight = 96;
    region = tone.apply(region, flash, at);
    for (int y = 0; y < 96; ++y)
        for (int x = 0; x < 64 * 3; ++x) CHECK(region.data[y * 64 * 3 + x] == full.data[y * 128 * 3 + 64 * 3 + x]);

    // Flicker: 1.0 draws from NumPy's generator, 2.0 from a counter hash. Compare statistics over 4000 exposures.
    Json py = readJson(dir + "flicker.json");
    auto ref = [&](const char* k) { return py.get(k)->number; };
    for (int film : {0, 24}) {
        Settings s({{"Flicker", 1 / .0012}, {"Film fps", film}, {"Seed", 5}}, {});
        std::vector<double> v;
        for (int e = 0; e < 4000; ++e) {
            FrameInfo f;
            f.frame = e;
            v.push_back(exposureEv(s, f));
            CHECK(exposureEv(s, f) == v.back());  // pure function of seed and exposure
        }
        Stats c = stats(v);
        const char* tag = film ? "film" : "legacy";
        std::printf("  flicker %-7s mean %.3f (1.0 %.3f)  sd %.3f (%.3f)  lag1 %.3f (%.3f)\n", tag, c.mean,
                    ref(film ? "film_mean" : "legacy_mean"), c.sd, ref(film ? "film_sd" : "legacy_sd"), c.lag1,
                    ref(film ? "film_lag1" : "legacy_lag1"));
        // Bounds: about four standard errors of 4000 draws (fewer independent samples for the smooth noise).
        CHECK(std::fabs(c.mean - ref(film ? "film_mean" : "legacy_mean")) < (film ? .12 : .07));
        CHECK(std::fabs(c.sd - ref(film ? "film_sd" : "legacy_sd")) < .06);
        CHECK(std::fabs(c.lag1 - ref(film ? "film_lag1" : "legacy_lag1")) < .07);
        if (film) CHECK(std::fabs(c.lag3 - ref("film_lag3")) < .1);
    }
    std::puts("PASS tone");
}
