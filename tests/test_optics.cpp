// Optics stage against 1.0 engine.render references (tools/ref_optics.py), plus the NumPy
// generator and the Pillow/SciPy primitives it rests on. Run from the repository root.
#include <cstdio>
#include <string>
#include "check.h"
#include "graph.h"
#include "numpyrng.h"
#include "optics.h"

static Image withLuma(Image x) {
    // 1.0 takes y after warmth, before the tone controls; with those at defaults it is the input's luma.
    x.luma.resize(size_t(x.width) * x.height);
    for (size_t p = 0; p < x.luma.size(); ++p) {
        const float* v = &x.data[p * 3];
        x.luma[p] = std::clamp(v[0] * .2126f + v[1] * .7152f + v[2] * .0722f, 0.f, 1.f);
    }
    return x;
}

int main() {
    const std::string dir = "tests/ref/optics/";
    const Image input = withLuma(loadReference(dir + "input").image);
    const Image wide = withLuma(loadReference(dir + "wide_input").image);
    OpticsStage optics;

    // straylight seeds default_rng(74811 + Roll): draw for draw as NumPy 2.3.
    NumpyRng rng(74811);
    CHECK(rng.integers(2) == 0 && rng.integers(2) == 0);
    CHECK(rng.uniform(0, 6.28) == 3.3609001897903377 && rng.random() == 0.4886475204961056);

    // Grade at defaults: the input comes back untouched.
    CHECK(optics.apply(input, Settings(), FrameInfo()).data == input.data);

    const char* sets[] = {"lens", "mist", "cinebloom", "leak", "burn", "bloom", "halation", "halation_max", "wide"};
    std::puts("CPU vs 1.0 reference");
    double worst = 0;
    for (const char* name : sets) {
        Reference ref = loadReference(dir + name);
        CHECK(ref.stage == "optics");
        FrameInfo f;
        f.frame = ref.frame;
        Image out = optics.apply(std::string(name) == "wide" ? wide : input, ref.settings, f);
        Error e = compare(out, ref.image, name);
        worst = std::max(worst, e.max);
        CHECK(e.max <= 1e-5);  // policy is 1/255; the port matches to float rounding, so hold it there
    }
    std::printf("  worst max %.3g (1/255 = %.3g)\n", worst, 1 / 255.);

    // The graph runs the stage in place: only optics is active in the "bloom" grade.
    Reference bloom = loadReference(dir + "bloom");
    CHECK(Graph().run(input, bloom.settings, FrameInfo()).data == optics.apply(input, bloom.settings, FrameInfo()).data);
    // Halation outside Renderer 1 belongs to the native film stage, not here.
    Settings native(std::map<std::string, double>{{"Halation", 100}}, {});
    CHECK(optics.apply(input, native, FrameInfo()).data == input.data);

    // Per-pixel effects (lens edge, leak, burn, vignette) place a region by FrameInfo offset.
    Settings placed(std::map<std::string, double>{{"Vignette", 100}, {"Leak", 100}, {"Burn", 60}, {"Roll", 3}}, {});
    FrameInfo f;
    f.frame = 4;
    const Image full = optics.apply(input, placed, f);
    Image region(40, 30);
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 40 * 3; ++x) region.data[size_t(y) * 120 + x] = input.data[size_t(y + 50) * 128 * 3 + 70 * 3 + x];
    f.fullWidth = 128, f.fullHeight = 96, f.x = 70, f.y = 50;
    const Image part = optics.apply(region, placed, f);
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 40 * 3; ++x) CHECK(part.data[size_t(y) * 120 + x] == full.data[size_t(y + 50) * 128 * 3 + 70 * 3 + x]);
    std::puts("PASS optics");
}
