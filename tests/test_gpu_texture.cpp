// Dust, scratches and weave on Vulkan (texture.comp) against their CPU paths. Skips without a device.
// FrameStage stays on the CPU (docs/gpu.md, texture lane).
#include <string>
#include "frames.h"
#include "gpu_check.h"
#include "graph.h"

int main() {
    if (!haveGpu("gpu_texture")) return 0;
    const std::string dir = "tests/ref/frames/";
    const Image frame = testFrame(), wide = testFrame(1920, 1080);
    DustStage dust;
    ScratchStage scratch;
    WeaveStage weave;
    FrameInfo region;  // a tile of a larger frame
    region.x = 37, region.y = 11, region.fullWidth = 1400, region.fullHeight = 900, region.frame = 5;
    FrameInfo late;
    late.frame = 131;
    const Settings film({{"Film fps", 24}, {"Seed", 9}, {"Dust", 100}, {"Dust life", 4}, {"Scratches", 100},
                         {"Scratch drift", 60}, {"Weave", 100}, {"Jitter", 60}, {"Breathing", 80}},
                        {});
    const Settings plain({{"Seed", 4}, {"Dust", 40}, {"Scratches", 30}, {"Jitter", 25}}, {});
    struct Case { const char* name; const Stage& stage; Image in; Settings s; FrameInfo f; } cases[] = {
        {"dust dust_stat 1023x767", dust, frame, loadReference(dir + "dust_stat").settings, {}},
        {"dust film 1023x767", dust, frame, film, late},
        {"dust plain 1920x1080", dust, wide, plain, {}},
        {"dust film, region", dust, frame, film, region},
        {"scratches scratches_stat", scratch, frame, loadReference(dir + "scratches_stat").settings, {}},
        {"scratches film 1023x767", scratch, frame, film, late},
        {"scratches plain 1920x1080", scratch, wide, plain, {}},
        {"scratches film, region", scratch, frame, film, region},
        {"weave weave 1023x767", weave, frame, loadReference(dir + "weave").settings, {}},
        {"weave weave_plain 1023x767", weave, frame, loadReference(dir + "weave_plain").settings, {}},
        {"weave film 1023x767", weave, frame, film, late},
        {"weave plain 1920x1080", weave, wide, plain, {}},
        {"weave film, region", weave, frame, film, region},
    };
    std::puts("dust, scratches, weave: CPU vs Vulkan");
    for (const Case& c : cases)
        CHECK(deterministic(levels(onGpu(c.stage, c.in, c.s, c.f).data, c.stage.apply(c.in, c.s, c.f).data, c.name)));
    // A Vulkan graph runs the three stages on one resident frame after the tone and film stages.
    const Settings look = film.with("Grain", 32).with("Physical", 1).with("Exposure", 10);
    CHECK(sampled(levels(Graph(Backend::Vulkan).run(frame, look, late).data, Graph().run(frame, look, late).data,
                        "graph, film + texture")));
    std::puts("PASS gpu_texture");
}
