// Optics stage on Vulkan (optics.comp) against its CPU path. Skips without a device.
#include <string>
#include "gpu_check.h"
#include "graph.h"
#include "optics.h"

static Image withLuma(Image x) {  // the 1.0 `y` ToneStage leaves at binding 2
    x.luma.resize(size_t(x.width) * x.height);
    for (size_t p = 0; p < x.luma.size(); ++p) {
        const float* v = &x.data[p * 3];
        x.luma[p] = std::clamp(v[0] * .2126f + v[1] * .7152f + v[2] * .0722f, 0.f, 1.f);
    }
    return x;
}

int main() {
    if (!haveGpu("gpu_optics")) return 0;
    const std::string dir = "tests/ref/optics/";
    const Image chart = withLuma(loadReference(dir + "input").image), frame = withLuma(testFrame()),
                big = withLuma(testFrame(3500, 1401));
    OpticsStage optics;
    auto ref = [&](const char* name) { return loadReference(dir + name).settings; };
    auto with = [](std::map<std::string, double> m) { return Settings(m, {}); };
    const Settings every = with({{"Vintage Lens", 80}, {"Filter", 2}, {"Filter warmth", -30}, {"Strength", 60},
                                 {"Leak", 70}, {"Leak spread", 30}, {"Leak warmth", 20}, {"Burn", 50}, {"Burn reach", 30},
                                 {"Burn warmth", -20}, {"Roll", 5}, {"Bloom", 80}, {"Vignette", 60}, {"Acutance", 70}});
    FrameInfo region, moving;  // placed in a larger frame, as a tiled render; a later frame for the drift
    region.x = 37, region.y = 11, region.fullWidth = 1400, region.fullHeight = 900;
    moving.frame = 17;
    struct Case { const char* name; Image in; Settings s; FrameInfo f; } cases[] = {
        {"lens (+vignette, acutance)", chart, ref("lens"), {}},
        {"leak", chart, ref("leak"), {}},
        {"burn", chart, ref("burn"), moving},
        {"bloom", chart, ref("bloom"), {}},
        {"lens 1023x767", frame, ref("lens"), {}},
        {"mist 1023x767", frame, ref("mist"), {}},
        {"cinebloom 1023x767", frame, ref("cinebloom"), {}},
        {"leak 1023x767", frame, ref("leak"), moving},
        {"burn 1023x767", frame, ref("burn"), {}},
        {"bloom 1023x767", frame, ref("bloom"), {}},
        {"every control 1023x767", frame, every, {}},
        {"every control, region", frame, every, region},
        {"lens 3500x1401 (downscaled)", big, ref("lens"), {}},
        {"mist 3 + bloom 3500x1401", big, with({{"Filter", 3}, {"Strength", 100}, {"Bloom", 100}}), {}},
        {"mist 4 3500x1401", big, with({{"Filter", 4}, {"Strength", 70}, {"Filter warmth", 40}}), {}},
    };
    std::puts("optics, CPU vs Vulkan");
    for (const Case& c : cases) {
        const Image cpu = optics.apply(c.in, c.s, c.f), gpu = onGpu(optics, c.in, c.s, c.f);
        CHECK(deterministic(levels(gpu.data, cpu.data, c.name)));
    }
    // CPU-only grades (docs/gpu.md): Renderer 1 halation, and mist blurred at full size (small frames).
    Image probe = chart;
    GpuFrame g(probe);
    CHECK(!optics.gpu(g, ref("halation"), {}) && !optics.gpu(g, ref("wide"), {}) && !optics.gpu(g, ref("mist"), {}));
    CHECK(g.empty());
    // A Vulkan graph keeps tone, optics and the film stage on one resident frame.
    const Settings look = every.with("Grain", 32).with("Physical", 1).with("Halation", 30);
    CHECK(sampled(levels(Graph(Backend::Vulkan).run(frame, look, moving).data, Graph().run(frame, look, moving).data,
                        "graph, optics + grain + halation")));
    std::puts("PASS gpu_optics");
}
