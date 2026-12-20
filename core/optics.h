#pragma once
#include "stage.h"

// 1.0 engine.render from the vintage lens through acutance, in its order: vintage lens,
// lab.diffuse (mist filters), straylight.apply (leaks, burns), bloom plus the Python halation
// (Renderer 1 only: everywhere else the native film stage owns halation), vignette, acutance.
// Coordinates use FrameInfo full size and offset; blurs and the bloom downscale use the input's
// own size, so a region render of a blurring effect approximates the full frame.
class OpticsStage : public Stage {
public:
    std::string name() const override { return "optics"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};
