// Renderer 1 (gold.comp) on Vulkan against its CPU path; Renderer 2 must stop the graph. Skips without a device.
#include <string>
#include "film/gold.h"
#include "frames.h"
#include "gpu_check.h"
#include "graph.h"

int main() {
    if (!haveGpu("gpu_renderers")) return 0;
    const std::string dir = "tests/ref/gold/";
    const Image chart = loadReference(dir + "input").image, frame = testFrame();
    GoldStage gold;
    const Settings grain = loadReference(dir + "grain").settings;
    Settings every = loadReference(dir + "colour").settings;  // halation, push, illuminant, dev, mix, exposure
    every = every.with("Grain", 45).with("Size", 7).with("Gauge", 0);
    FrameInfo region;  // pitch, reflect edges and noise counters of a tile in a larger frame
    region.x = 37, region.y = 11, region.fullWidth = 1400, region.fullHeight = 900, region.frame = 2;
    struct Case { const char* name; Image in; Settings s; FrameInfo f; bool random; } cases[] = {
        {"nograin", chart, loadReference(dir + "nograin").settings, {}, false},
        {"colour", chart, loadReference(dir + "colour").settings, {}, false},
        {"grain", chart, grain, {}, true},
        {"colour 1023x767", frame, loadReference(dir + "colour").settings, {}, false},
        {"grain, no blur 1023x767", frame, grain.with("Gauge", 0).with("Size", 1), {}, true},
        {"grain + halation 1023x767", frame, every, {}, true},
        {"grain + halation, region", frame, every, region, true},
        {"gauge 5.8, grain + halation", frame, every.with("Gauge", 3).with("Size", 4), {}, true},
        {"mix 0, exposure", frame, every.with("Mix", 0).with("Exposure", -7), {}, false},
    };
    std::puts("gold, CPU vs Vulkan");
    for (const Case& c : cases) {
        const Levels l = levels(onGpu(gold, c.in, c.s, c.f).data, gold.apply(c.in, c.s, c.f).data, c.name);
        CHECK(c.random ? sampled(l) : deterministic(l));
    }
    // Discrete sites: the same hashed draws on the device.
    const Settings discrete = loadReference(dir + "discrete").settings;
    CHECK(sampled(levels(onGpu(gold, chart, discrete, {}).data, gold.apply(chart, discrete, {}).data, "discrete sites (sidecar)")));
    CHECK(sampled(levels(onGpu(gold, testFrame(), discrete, {}).data, gold.apply(testFrame(), discrete, {}).data, "discrete sites 1023x767")));
    for (const char* key : {"Seed", "Push pull", "Halation"}) {
        const Settings crystals = discrete.with("Discrete sites", 2).with(key, 2);
        CHECK(sampled(levels(onGpu(gold, testFrame(), crystals, {}).data, gold.apply(testFrame(), crystals, {}).data, (std::string("crystal statistics, ") + key).c_str())));
    }
    // A Vulkan graph with Renderer 1: tone and gold share the resident frame.
    const Settings look = every.with("Contrast", 20).with("Warmth", 15);
    CHECK(sampled(levels(Graph(Backend::Vulkan).run(frame, look, {}).data, Graph().run(frame, look, {}).data,
                         "graph, Renderer 1")));
    // Renderer 2 must return immediately after TubeStage even when it queues on Vulkan.
    const Settings tube = Settings().with("Renderer", 2).with("Traps", 80).with("Fatigue", 70)
                                    .with("Exposure", -15).with("Contrast", 50);
    CHECK(Graph(Backend::Vulkan).run(chart, tube, {}).data == onGpu(TubeStage(), chart, tube, {}).data);
    std::puts("PASS gpu_renderers");
}
