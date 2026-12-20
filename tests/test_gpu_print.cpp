// Age, print and damage stages on Vulkan (print.comp) against their CPU paths. Skips without a device.
#include <algorithm>
#include <chrono>
#include <string>
#include <tuple>
#include "frames.h"
#include "gpu_check.h"
#include "graph.h"
#include "print.h"

static double ms(auto&& run) {
    run();  // warm: pipelines, buffers
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 5; ++i) run();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5;
}

int main() {
    if (!haveGpu("gpu_print")) return 0;
    const std::string dir = "tests/ref/print/";
    const Image chart = loadReference(dir + "input").image, frame = testFrame(), wide = testFrame(4000, 300);
    AgeStage age;
    PrintStage print;
    DamageStage damage;
    auto ref = [&](const char* name) { return loadReference(dir + name).settings; };
    const Settings aged = Settings().with("Years", 25).with("Lab correction", 1).with("Character", 2);
    FrameInfo region;
    region.x = 37, region.y = 11, region.fullWidth = 1400, region.fullHeight = 900;
    struct Case { const char* name; const Stage& stage; Image in; Settings s; FrameInfo f; } cases[] = {
        {"age_warm", age, chart, ref("age_warm"), {}},
        {"age_hot_teal", age, chart, ref("age_hot_teal"), {}},
        {"age_mono", age, chart, ref("age_mono"), {}},
        {"age 1023x767, region", age, frame, aged, region},
        {"cinema_warm", print, chart, ref("cinema_warm"), {}},
        {"cinema_contrast 1023x767", print, frame, ref("cinema_contrast"), {}},
        {"darkroom_hard", print, chart, ref("darkroom_hard"), {}},
        {"darkroom_soft 1023x767", print, frame, ref("darkroom_soft"), {}},
        {"scanner (sharpen)", print, chart, ref("scanner"), {}},
        {"scanner 1023x767, region", print, frame, ref("scanner"), region},
        {"optical 1023x767", print, frame, ref("optical"), {}},
        {"led (sharpen) 1023x767", print, frame, ref("led"), {}},
        {"projector, no sharpen", print, chart, ref("projector").with("Sharpen", 0), {}},
        {"projector 1023x767", print, frame, ref("projector").with("Sharpen", 0), {}},
        {"damage_texture", damage, chart, ref("damage_texture"), {}},
        {"damage defaults 1023x767", damage, frame, aged, {}},
        {"damage roll 7, region", damage, frame, aged.with("Roll", 7).with("Edge Fog", 40), region},
        {"damage 4000x300 (small blur)", damage, wide, aged.with("Texture", 40), {}},
    };
    std::puts("age, print and damage, CPU vs Vulkan (8-bit levels)");
    for (const Case& c : cases) {
        const Image cpu = c.stage.apply(c.in, c.s, c.f), gpu = onGpu(c.stage, c.in, c.s, c.f);
        CHECK(deterministic(levels(gpu.data, cpu.data, c.name)));
        if (c.s.integer("Output") == 2) {  // the CPU darkroom drops luma: the device writes the print's own
            std::vector<float> y(cpu.data.size() / 3);
            for (size_t i = 0; i < y.size(); ++i) {
                const float* p = &cpu.data[3 * i];
                y[i] = std::clamp(p[0] * .2126f + p[1] * .7152f + p[2] * .0722f, 0.f, 1.f);
            }
            CHECK(deterministic(levels(gpu.luma, y, "  luma")));
        }
    }
    // Kept on the CPU: gpu() declines before queuing anything.
    for (auto [stage, in, s] : {std::tuple<const Stage*, Image, Settings>{&print, chart, ref("projector")},
                                {&print, testFrame(300, 200), ref("projector").with("Sharpen", 0)},
                                {&damage, testFrame(2600, 100), aged},
                                {&print, chart, ref("scanner").with("White point", 20)}}) {
        GpuFrame g(in);
        CHECK(!stage->gpu(g, s, {}) && g.empty());
    }
    // Graph: age, damage and darkroom on the resident frame, then classic grain on the CPU reading luma.
    const Settings look = ref("darkroom_soft").with("Years", 20).with("Grain", 30).with("Physical", 0);
    CHECK(sampled(levels(Graph(Backend::Vulkan).run(frame, look, {}).data, Graph().run(frame, look, {}).data,
                         "graph, aged darkroom + grain")));

    // Deterministic graph split by a CPU stage: tone and age on the device, the projector's sharpen on the
    // CPU, saturation re-uploading the frame and its luma. Every part deterministic: the tight bound.
    const Settings split = ref("projector").with("Exposure", 10).with("Contrast", 20).with("Years", 20).with("Saturation", 30);
    const Image gs = Graph(Backend::Vulkan).run(frame, split, {}), cs = Graph().run(frame, split, {});
    CHECK(deterministic(levels(gs.data, cs.data, "graph, tone | projector | sat")));
    CHECK(gs.luma.size() == cs.luma.size());
    if (!cs.luma.empty()) CHECK(deterministic(levels(gs.luma, cs.luma, "  luma")));

    std::puts("1920x1080, ms: CPU apply / Vulkan (one upload, stage, one download)");
    const Image hd = testFrame(1920, 1080);
    struct Timing { const char* name; const Stage& stage; Settings s; } timings[] = {
        {"age", age, aged},
        {"cinema", print, ref("cinema_warm")},
        {"darkroom", print, ref("darkroom_soft")},
        {"scanner (sharpen)", print, ref("scanner")},
        {"projector", print, ref("projector").with("Sharpen", 0)},
        {"damage", damage, aged},
    };
    for (const Timing& t : timings)
        std::printf("  %-20s %7.1f / %5.1f\n", t.name, ms([&] { t.stage.apply(hd, t.s, {}); }),
                    ms([&] { onGpu(t.stage, hd, t.s, {}); }));
    std::puts("PASS gpu_print");
}
