// Tone and saturation stages on Vulkan (tone.comp) against their CPU paths. Skips without a device.
#include <string>
#include "gpu_check.h"
#include "graph.h"
#include "tone.h"

int main() {
    if (!haveGpu("gpu_tone")) return 0;
    const std::string dir = "tests/ref/tone/";
    const Image chart = loadReference(dir + "input").image, frame = testFrame();
    ToneStage tone;
    SaturationStage saturation;
    Settings every({{"Exposure", 12}, {"Warmth", 40}, {"Shadows", 30}, {"Highlights", -25}, {"Midtones", 20},
                    {"Whites", -15}, {"Blacks", 10}, {"Tint", 30}, {"Vibrance", 40}, {"Push", 8}, {"Flash", 60},
                    {"Analogize", 120}, {"Contrast", 25}, {"Fade", 20}, {"Curve Master 64", 12},
                    {"Curve Green 192", -20}, {"Curve Blue 128", 15}, {"Red Hue", 30}, {"Aqua Saturation", -60},
                    {"Blue Lightness", 40}, {"Saturation", 35}},
                   {});
    FrameInfo region;  // flash placed in a larger frame, as a tiled render
    region.x = 37, region.y = 11, region.fullWidth = 1400, region.fullHeight = 900;
    struct Case { const char* name; Image in; Settings s; FrameInfo f; } cases[] = {
        {"render_defaults", chart, loadReference(dir + "render_defaults").settings, {}},
        {"render_look", chart, loadReference(dir + "render_look").settings, {}},
        {"render_high", chart, loadReference(dir + "render_high").settings, {}},
        {"render_low", chart, loadReference(dir + "render_low").settings, {}},
        {"hsl_extreme 1023x767", frame, loadReference(dir + "hsl_extreme").settings, {}},
        {"curves_mixed 1023x767", frame, loadReference(dir + "curves_mixed").settings, {}},
        {"every control 1023x767", frame, every, {}},
        {"every control, region", frame, every, region},
    };
    std::puts("tone + saturation, CPU vs Vulkan");
    for (const Case& c : cases) {
        const Image cpu = saturation.apply(tone.apply(c.in, c.s, c.f), c.s, c.f);
        const Image gpu = onGpu(saturation, onGpu(tone, c.in, c.s, c.f), c.s, c.f);
        CHECK(deterministic(levels(gpu.data, cpu.data, c.name)));
        CHECK(deterministic(levels(gpu.luma, cpu.luma, "  luma")));
    }
    // A Vulkan graph runs tone, saturation and the film stage on one resident frame; others on the CPU.
    const Settings look = every.with("Grain", 32).with("Physical", 1).with("Halation", 30).with("Chroma", 40);
    FrameInfo f;
    f.frame = 3;
    CHECK(sampled(levels(Graph(Backend::Vulkan).run(frame, look, f).data, Graph().run(frame, look, f).data,
                        "graph, grain + halation")));
    std::puts("PASS gpu_tone");
}
