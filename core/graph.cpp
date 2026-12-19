#include "graph.h"
#include "colour.h"
#include "tone.h"
#include "optics.h"
#include "grain.h"

// One ordered list mirroring 1.0 engine.render. Lines marked "todo" are not ported yet:
// a lane replaces its line with list.push_back(...) in place, keeping the order.
Graph::Graph(Backend backend) {
    // todo filmlab.effective, then identity when the grade equals defaults
    // todo rawdev.apply
    // todo tube (Renderer 2) returns here
    list.push_back(std::make_unique<InputSpaceStage>());  // colour.to_working
    list.push_back(std::make_unique<ToneStage>());  // exposure .. analogize, contrast, fade, curves.apply, hsl.apply
    list.push_back(std::make_unique<OpticsStage>());  // vintage lens, lab.diffuse, straylight, bloom (+ Python halation), vignette, acutance
    // todo lab.age
    // todo gold_physics.render (Renderer 1)
    list.push_back(std::make_unique<FilmStage>(backend));  // filmcore.process: halation, physical grain, stock cube
    // stocks.apply (Pillow 8-bit cube) only ran when the native core was off; 2.0 always has it, so
    // FilmStage applies the stock table (lut.h stockTable). Callers resolve "Stock" with withStock first.
    // todo lab.damage, lab.finish
    list.push_back(std::make_unique<GrainStage>());  // Python classic grain (non-physical)
    list.push_back(std::make_unique<SaturationStage>());
    // todo dust, scratches
    // todo weave, jitter, breathing
    // todo frames.apply
}

Image Graph::run(const Image& in, const Settings& s, const FrameInfo& f) const {
    Image x = in;
    for (const auto& stage : list) x = stage->apply(x, s, f);
    return x;
}
