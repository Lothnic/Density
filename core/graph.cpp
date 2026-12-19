#include "graph.h"
#include "colour.h"
#include "tone.h"
#include "optics.h"
#include "grain.h"
#include "frames.h"

// One ordered list mirroring 1.0 engine.render. Lines marked "todo" are not ported yet:
// a lane replaces its line with list.push_back(...) in place, keeping the order.
Graph::Graph(Backend backend) {
    // todo filmlab.effective, then identity when the grade equals defaults
    // todo rawdev.apply
    list.push_back(std::make_unique<TubeStage>());  // tube (Renderer 2): run() returns its output
    list.push_back(std::make_unique<InputSpaceStage>());  // colour.to_working
    list.push_back(std::make_unique<ToneStage>());  // exposure .. analogize, contrast, fade, curves.apply, hsl.apply
    list.push_back(std::make_unique<OpticsStage>());  // vintage lens, lab.diffuse, straylight, bloom (+ Python halation), vignette, acutance
    // todo lab.age
    // todo gold_physics.render (Renderer 1)
    list.push_back(std::make_unique<FilmStage>(backend));  // filmcore.process: halation, physical grain, stock cube
    // stocks.apply (Pillow 8-bit cube) only ran when the native core was off; 2.0 always has it, so
    // FilmStage applies the stock table (lut.h stockTable). Callers resolve "Stock" with withStock first.
    list.push_back(std::make_unique<DamageStage>());  // lab.damage
    // todo lab.finish
    list.push_back(std::make_unique<GrainStage>());  // Python classic grain (non-physical)
    list.push_back(std::make_unique<SaturationStage>());
    list.push_back(std::make_unique<DustStage>());
    list.push_back(std::make_unique<ScratchStage>());
    list.push_back(std::make_unique<WeaveStage>());  // weave, jitter, breathing
    list.push_back(std::make_unique<FrameStage>());  // frames.apply
}

Image Graph::run(const Image& in, const Settings& s, const FrameInfo& f) const {
    Image x = in;
    for (const auto& stage : list) {
        x = stage->apply(x, s, f);
        if (stage->name() == "tube" && s.integer("Renderer") == 2) break;  // 1.0 returns the tube read
    }
    return x;
}
