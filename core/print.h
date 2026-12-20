#pragma once
// Expired stock (1.0 lab.age, lab.damage), prints and viewing modes (lab.finish), saturation and
// the final encode of 1.0 engine.render. Grade keys hold 1.0 ticks (lab.ticks).
#include "stage.h"

// Expired film exposure response: speed loss, flattening and fog. Before the film stage.
class AgeStage : public Stage {
public:
    std::string name() const override { return "age"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};

// "Output": Direct, Cinema, Darkroom, Scanner, Optical, LED Table, Projector.
class PrintStage : public Stage {
public:
    std::string name() const override { return "print"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};

// End of the float pipeline: precise clips to 0..1 (1.0 precise renders); otherwise 8-bit
// levels as 1.0 to_image, returned as level/255 for the 8-bit steps after it.
Image encode(const Image& in, bool precise);

