// Compare physical target history and readout on the two devices, including the device switch
// used by a failed Vulkan frame. A successful hidden CPU fallback cannot pass this test.
#include "frames.h"
#include "gpu_check.h"

namespace {
void checkImage(const Image& gpu, const Image& cpu, const char* label) {
    CHECK(gpu.width == cpu.width && gpu.height == cpu.height);
    const Levels l = levels(gpu.data, cpu.data, label);
    // Both outputs are quantised, and float32 representations of adjacent codes can differ by
    // slightly more than 1/255.
    CHECK(l.mean < .005 && l.max <= 1.00002);
}
}  // namespace

int main() {
    const Settings grade = Settings().with("Renderer", 2).with("Tube EV", 14).with("Traps", 92)
                                     .with("Beam", 7).with("Fatigue", 85);
    if (!haveGpu("gpu_tube")) {
        Tube t, reference;
        for (int k = 0; k < 4; ++k) {
            const Image frame = k ? Image(25, 31) : testFrame(25, 31);
            CHECK(t.read(frame, grade, .04, Backend::Vulkan).data == reference.read(frame, grade, .04).data);
            CHECK(t.lastBackend() == Backend::Cpu);
        }
        std::puts("PASS gpu_tube CPU fallback and charge continuity");
        return 0;
    }
    auto still = [&](const Image& in, const char* name) {
        Image out;
        GpuFrame g(out, &in);
        CHECK(TubeStage().gpu(g, grade, {}) && !g.empty());
        g.finish();
        checkImage(out, Tube().read(in, grade), name);
    };
    still(testFrame(55, 31), "unscaled");
    still(testFrame(1921, 1081), "landscape resize");
    still(testFrame(101, 1133), "portrait resize");
    still(Image(1201, 1), "one row");
    still(Image(1, 999), "one column");

    // Start with a bright field, then decay in the dark and expose another frame. Variable
    // intervals include a multi-step read; switching backend must carry exactly one target.
    Tube t, reference;
    const Image bright = testFrame(89, 47), dark(89, 47);
    const double dt[] = {1./30, 1./60, .12, .04, .015, .033, .018, .2, .049, .033};
    for (int i = 0; i < 10; ++i) {
        const Backend b = i == 3 || i == 4 ? Backend::Cpu : Backend::Vulkan;
        const Image& frame = (i == 0 || i == 6) ? bright : dark;
        const Image out = t.read(frame, grade, dt[i], b);
        CHECK(t.lastBackend() == b);
        checkImage(out, reference.read(frame, grade, dt[i]), "charge carried");
        if (i == 1) CHECK(*std::max_element(out.data.begin(), out.data.end()) > .1f);
    }
    // Same area, different width: the old scan lines must not be reinterpreted.
    const Image reset = t.read(Image(47, 89), grade, .04, Backend::Vulkan);
    CHECK(t.lastBackend() == Backend::Vulkan);
    CHECK(*std::max_element(reset.data.begin(), reset.data.end()) == 0.f);
    for (int i = 0; i < 3; ++i) {
        const Image frame = i ? Image(1151, 443) : testFrame(1151, 443);
        const Image out = t.read(frame, grade, .04, Backend::Vulkan);
        CHECK(t.lastBackend() == Backend::Vulkan);
        checkImage(out, reference.read(frame, grade, .04), "resize + charge carried");
    }
    std::puts("PASS gpu_tube");
}
