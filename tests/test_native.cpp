// Native film stage against 1.0 filmcore references (tools/ref_native.py), CPU vs Vulkan as in
// 1.0 test_core.py, and exact tiling. Run from the repository root.
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include "check.h"
#include "film.h"
#include "graph.h"
#include "optics.h"

static FrameInfo info(const Reference& r) {
    FrameInfo f;
    f.frame = r.frame;
    f.seed = r.seed;
    return f;
}

int main() {
    const std::string dir = "tests/ref/native/";
    const Image input = loadReference(dir + "input").image;
    const char* sets[] = {"harvest", "slide", "mono"};
    FilmStage cpu(Backend::Cpu);
    Image outputs[3];
    std::puts("CPU vs 1.0 reference");
    for (int i = 0; i < 3; ++i) {
        Reference ref = loadReference(dir + sets[i]);
        CHECK(ref.stage == "film");
        outputs[i] = cpu.apply(input, ref.settings, info(ref));
        // Every set draws grain through the same hash, so the port must match to float rounding.
        CHECK(compare(outputs[i], ref.image, sets[i]).max <= 1e-5);
    }

    Reference harvest = loadReference(dir + "harvest");
    // Uneven tiles reproduce the untiled frame exactly, as 1.0 check_tiles.
    CHECK(compare(FilmStage(Backend::Cpu, 37).apply(input, harvest.settings, info(harvest)), outputs[0], "tile 37").max == 0);
    // The graph runs the film stage on the same image, after the look's bloom (optics stage).
    const Image optic = OpticsStage().apply(input, harvest.settings, info(harvest));
    CHECK(Graph().run(input, harvest.settings, info(harvest)).data == cpu.apply(optic, harvest.settings, info(harvest)).data);
    // Region offsets move the grain hash: a shifted region is a different draw.
    FrameInfo moved = info(harvest);
    moved.x = 64;
    CHECK(compare(cpu.apply(input, harvest.settings, moved), outputs[0], "offset region").max > 1e-3);

    std::string device;
    try {
        device = vulkanDevice();
    } catch (const std::exception& e) {
        std::printf("SKIP Vulkan unavailable (%s)\n", e.what());
        std::puts("PASS native");
        return 0;
    }
    std::printf("CPU vs %s, 8-bit levels\n", device.c_str());
    FilmStage gpu(Backend::Vulkan);
    for (int i = 0; i < 3; ++i) {
        Reference ref = loadReference(dir + sets[i]);
        Image vk = gpu.apply(input, ref.settings, info(ref));
        Error e = compare(vk, outputs[i], sets[i]);
        std::vector<double> levels(vk.data.size());
        for (size_t k = 0; k < levels.size(); ++k) levels[k] = std::fabs(double(vk.data[k]) - outputs[i].data[k]) * 255;
        std::sort(levels.begin(), levels.end());
        double p999 = levels[size_t(.999 * double(levels.size() - 1))];
        // 1.0 test_core tolerance: transcendental rounding moves rare samples into adjacent response bins.
        CHECK(e.mean * 255 < .01 && p999 < .15 && e.max * 255 < 4);
    }
    std::puts("PASS native");
}
