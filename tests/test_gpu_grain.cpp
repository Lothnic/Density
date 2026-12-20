// Classic grain (grain.comp) and the input space (colour.comp) on Vulkan against their CPU paths.
// Skips without a device.
#include <string>
#include "colour.h"
#include "gpu_check.h"
#include "grain.h"
#include "graph.h"

// A luma plane unlike the RGB's own, so the test sees which one the shader read.
static Image withLuma(Image im) {
    im.luma.resize(size_t(im.width) * im.height);
    for (size_t i = 0; i < im.luma.size(); ++i) im.luma[i] = float(i * 7919 % 1000) / 999;
    return im;
}

// deterministic() for an 8-bit-rounded output: a rounding flip is exactly one level, which the float
// difference (n/255 * 255) puts a few ulp either side of 1.
static bool oneLevel(const Levels& l) { return l.max <= 1 + 1e-4 && l.mean < .05; }

int main() {
    if (!haveGpu("gpu_grain")) return 0;
    const std::string dir = "tests/ref/grain/";
    const Image chart = withLuma(loadReference(dir + "input").image), frame = withLuma(testFrame());
    GrainStage grain;
    Settings every({{"Grain", 80}, {"Chroma", 45}, {"Size", 1.5}, {"Grain ISO", 16}, {"Dye diffusion", 30},
                    {"Crispness", 20}, {"Grain shadows", 140}, {"Grain midtones", 70}, {"Grain highlights", 120},
                    {"Seed", 9}, {"Gauge", 1}},
                   {});
    FrameInfo region;
    region.frame = 5, region.x = 37, region.y = 11, region.fullWidth = 1400, region.fullHeight = 900;
    FrameInfo proxy;
    proxy.frame = 2, proxy.span = 3840;
    Image noLuma = frame;
    noLuma.luma.clear();
    struct Case { const char* name; Image in; Settings s; FrameInfo f; } cases[] = {
        {"default", chart, loadReference(dir + "default").settings, {}},
        {"chroma", chart, loadReference(dir + "chroma").settings, {}},
        {"fine", chart, loadReference(dir + "fine").settings, {}},
        {"coarse", chart, loadReference(dir + "coarse").settings, {}},
        {"every control 1023x767", frame, every, {}},
        {"mono, proxy 1023x767", frame, every.with("Chroma", 0), proxy},
        {"full chroma, region", frame, every.with("Chroma", 100), region},
        {"darkroom (own luma)", noLuma, every.with("Output", 2), region},
    };
    std::puts("classic grain, CPU vs Vulkan");
    for (const Case& c : cases) CHECK(sampled(levels(onGpu(grain, c.in, c.s, c.f).data, grain.apply(c.in, c.s, c.f).data, c.name)));

    std::puts("input space, CPU vs Vulkan (8-bit levels)");
    InputSpaceStage space;
    const Image colourChart = loadReference("tests/ref/colour/input").image;
    for (int i = 1; i < int(colourInputs().size()); ++i) {
        const Settings s = Settings().with("Input space", i);
        for (const auto& [label, in, f] : {std::tuple{"", colourChart, FrameInfo{}}, {" 1023x767", testFrame(), FrameInfo{}},
                                           {" region", testFrame(), region}}) {
            const std::string name = colourInputs()[i] + label;
            CHECK(oneLevel(levels(onGpu(space, in, s, f).data, space.apply(in, s, f).data, name.c_str())));
        }
    }

    // One resident frame: input space, tone, grain; the darkroom print splits it.
    const Settings look = every.with("Input space", 2).with("Exposure", 10).with("Contrast", 20);
    FrameInfo f;
    f.frame = 3;
    for (const Settings& s : {look, look.with("Output", 2)})
        CHECK(sampled(levels(Graph(Backend::Vulkan).run(frame, s, f).data, Graph().run(frame, s, f).data,
                            s.integer("Output") ? "graph, darkroom" : "graph, P3 + grain")));
    std::puts("PASS gpu_grain");
}
