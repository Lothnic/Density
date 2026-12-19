#include "graph.h"
#include "frames.h"

// One ordered list mirroring 1.0 engine.render. Lines marked "todo" are not ported yet:
// a lane replaces its line with list.push_back(...) in place, keeping the order.
Graph::Graph(Backend backend) {
    // todo filmlab.effective, then identity when the grade equals defaults
    // todo rawdev.apply
    list.push_back(std::make_unique<TubeStage>());  // tube (Renderer 2): run() returns its output
    // todo colour.to_working
    // todo exposure, warmth, shadows/highlights, midtones/whites/blacks, tint, vibrance, push, flash, analogize
    // todo contrast, fade
    // todo curves.apply
    // todo hsl.apply
    // todo vintage lens
    // todo lab.diffuse
    // todo straylight.apply
    // todo bloom, and Python halation when the native core is off
    // todo vignette
    // todo acutance
    // todo lab.age
    // todo gold_physics.render (Renderer 1)
    list.push_back(std::make_unique<FilmStage>(backend));  // filmcore.process: halation, physical grain, stock cube
    // todo stocks.apply when the native core is off
    list.push_back(std::make_unique<DamageStage>());  // lab.damage
    // todo lab.finish
    // todo Python grain (non-physical)
    // todo saturation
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
