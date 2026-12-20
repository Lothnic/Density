// Graph(Backend::Vulkan) never fails where the CPU graph renders: no device, or a frame the device
// cannot hold (maxStorageBufferRange), falls back to the CPU. ctest runs it on the default device,
// on llvmpipe (128 MiB range) and with no device (docs/gpu.md "Check").
#include <cstdio>
#include "gpu_check.h"
#include "graph.h"

int main() {
    size_t range = 0;
    try {
        Image probe(1, 1);
        range = GpuFrame(probe).range();
    } catch (const std::exception& e) {
        std::printf("no device (%s): every Vulkan graph must equal the CPU graph\n", e.what());
    }
    std::printf("maxStorageBufferRange %zu MiB\n", range >> 20);
    const Settings film({{"Grain", 32}, {"Physical", 1}, {"Halation", 30}, {"Chroma", 40}}, {});
    const Settings tone({{"Exposure", 10}}, {});
    FrameInfo f;
    f.frame = 3;
    struct Case { const char* name; int w, h; Settings s; bool random; } cases[] = {
        {"film 1023x767", 1023, 767, film, true},
        {"film 2560x1440", 2560, 1440, film, true},  // one-tile scratch past 128 MiB: tiles instead
        {"tone 4000x3000", 4000, 3000, tone, false},  // RGB past 128 MiB: CPU fallback
    };
    for (const Case& c : cases) {
        const Image in = testFrame(c.w, c.h);
        const Image gpu = Graph(Backend::Vulkan).run(in, c.s, f), cpu = Graph().run(in, c.s, f);
        if (!range) {
            CHECK(gpu.data == cpu.data);
            std::printf("  %-28s identical\n", c.name);
            continue;
        }
        const Levels l = levels(gpu.data, cpu.data, c.name);
        CHECK(c.random ? sampled(l) : deterministic(l));
        // The film stage alone takes the GPU (no fallback hides a frame that does not fit).
        if (c.random) CHECK(sampled(levels(onGpu(FilmStage(Backend::Vulkan), in, c.s, f).data, FilmStage().apply(in, c.s, f).data, "  film stage alone")));
    }
    std::puts("PASS gpu_fallback");
}
