#include "graph.h"
#include "optics.h"

// One ordered list mirroring 1.0 engine.render. Lines marked "todo" are not ported yet:
// a lane replaces its line with list.push_back(...) in place, keeping the order.
Graph::Graph(Backend backend) {
    // todo filmlab.effective, then identity when the grade equals defaults
    // todo rawdev.apply
    // todo tube (Renderer 2) returns here
    // todo colour.to_working
    // todo exposure, warmth, shadows/highlights, midtones/whites/blacks, tint, vibrance, push, flash, analogize
    // todo contrast, fade
    // todo curves.apply
    // todo hsl.apply
    list.push_back(std::make_unique<OpticsStage>());  // vintage lens, lab.diffuse, straylight, bloom (+ Python halation), vignette, acutance
    // todo lab.age
    // todo gold_physics.render (Renderer 1)
    list.push_back(std::make_unique<FilmStage>(backend));  // filmcore.process: halation, physical grain, stock cube
    // todo stocks.apply when the native core is off
    // todo lab.damage, lab.finish
    // todo Python grain (non-physical)
    // todo saturation
    // todo dust, scratches
    // todo weave, jitter, breathing
    // todo frames.apply
}

Image Graph::run(const Image& in, const Settings& s, const FrameInfo& f) const {
    Image x = in;
    for (const auto& stage : list) x = stage->apply(x, s, f);
    return x;
}
