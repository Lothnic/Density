#include "graph.h"
#include <algorithm>
#include <iterator>
#include <optional>
#include "colour.h"
#include "gpu.h"
#include "tone.h"
#include "optics.h"
#include "grain.h"
#include "frames.h"
#include "film/gold.h"
#include "print.h"

// One ordered list mirroring 1.0 engine.render. Lines marked "todo" are not ported yet:
// a lane replaces its line with list.push_back(...) in place, keeping the order.
Graph::Graph(Backend backend) : backend(backend) {
    // filmlab.effective and the identity for a default grade: run() below
    // rawdev.apply: run() below, from Image::redevelop
    // colour.to_working. 1.0 calls it inside tube.Target.read too, so it sits ahead of the tube.
    list.push_back(std::make_unique<InputSpaceStage>());
    list.push_back(std::make_unique<TubeStage>());  // tube (Renderer 2): run() returns its output
    list.push_back(std::make_unique<ToneStage>());  // exposure .. analogize, contrast, fade, curves.apply, hsl.apply
    list.push_back(std::make_unique<OpticsStage>());  // vintage lens, lab.diffuse, straylight, bloom (+ Python halation), vignette, acutance
    list.push_back(std::make_unique<AgeStage>());  // lab.age: expired stock response
    list.push_back(std::make_unique<GoldStage>());  // gold_physics.render (Renderer 1)
    list.push_back(std::make_unique<FilmStage>(backend));  // filmcore.process: halation, physical grain, stock cube
    // stocks.apply (Pillow 8-bit cube) only ran when the native core was off; 2.0 always has it, so
    // FilmStage applies the stock table (lut.h stockTable). Callers resolve "Stock" with withStock first.
    list.push_back(std::make_unique<DamageStage>());  // lab.damage
    list.push_back(std::make_unique<PrintStage>());   // lab.finish: prints and viewing modes
    list.push_back(std::make_unique<GrainStage>());  // Python classic grain (non-physical)
    list.push_back(std::make_unique<SaturationStage>());
    list.push_back(std::make_unique<DustStage>());
    list.push_back(std::make_unique<ScratchStage>());
    list.push_back(std::make_unique<WeaveStage>());  // weave, jitter, breathing
    list.push_back(std::make_unique<FrameStage>());  // frames.apply
}

Image Graph::run(const Image& in, const Settings& grade, const FrameInfo& f) const {
    const Settings s = grade.effective();
    if (s.isDefault()) return in;  // 1.0: if p==defaults: return im.copy()
    Image x = in;
    static const char* const raw[] = {"RAW exposure", "RAW temp", "RAW tint"};  // rawdev.KEYS
    if (in.redevelop && std::any_of(std::begin(raw), std::end(raw), [&](const char* k) { return s.number(k) != 0; }))
        x = in.redevelop(in.width, in.height, s);
    // Vulkan (docs/gpu.md): consecutive GPU stages queue on one device-resident frame; the frame is
    // downloaded before the next CPU stage and at the end. No device: every stage runs apply().
    std::optional<GpuFrame> gpu;
    if (backend == Backend::Vulkan) try {
        gpu.emplace(x);
    } catch (const std::exception&) {
    }
    for (const auto& stage : list) {
        if (gpu && stage->gpu(*gpu, s, f)) continue;
        if (gpu) gpu->finish();
        x = stage->apply(std::move(x), s, f);
        if (stage->name() == "tube" && s.integer("Renderer") == 2) break;  // 1.0 returns the tube read
    }
    if (gpu) gpu->finish();
    return x;
}
