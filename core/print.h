#pragma once
// Expired stock (1.0 lab.age, lab.damage), prints and viewing modes (lab.finish), saturation and
// the final encode of 1.0 engine.render. Grade keys hold 1.0 ticks (lab.ticks).
#include "stage.h"

// Expired film exposure response: speed loss, flattening and fog. Before the film stage.
class AgeStage : public Stage {
public:
    std::string name() const override { return "age"; }
    Image apply(const Image& in, const Settings& s, const FrameInfo& f) const override;
};

// Expired film texture, mottle and edge fog, clipped to 0..1. After the film stage.
// Mottle and edge fog use a counter hash keyed by "Roll", not NumPy's generator: same statistics,
// different pattern (docs/2.0.md).
class DamageStage : public Stage {
public:
    std::string name() const override { return "damage"; }
    Image apply(const Image& in, const Settings& s, const FrameInfo& f) const override;
};

// "Output": Direct, Cinema, Darkroom, Scanner, Optical, LED Table, Projector.
class PrintStage : public Stage {
public:
    std::string name() const override { return "print"; }
    Image apply(const Image& in, const Settings& s, const FrameInfo& f) const override;
};

class SaturationStage : public Stage {
public:
    std::string name() const override { return "saturation"; }
    Image apply(const Image& in, const Settings& s, const FrameInfo& f) const override;
};

// End of the float pipeline: precise clips to 0..1 (1.0 precise renders); otherwise 8-bit
// levels as 1.0 to_image, returned as level/255 for the 8-bit steps after it.
Image encode(const Image& in, bool precise);

// 1.0 lab.blur: Gaussian (scipy, mode nearest), through a PIL bilinear downscale when sigma > 3.
Image labBlur(const Image& in, double sigma);
// 1.0 lab.resize: PIL BILINEAR resize of float channels.
Image resizeBilinear(const Image& in, int w, int h);
