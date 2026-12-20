#pragma once
// Expired stock (1.0 lab.age, lab.damage), prints and viewing modes (lab.finish), saturation and
// the final encode of 1.0 engine.render. Grade keys hold 1.0 ticks (lab.ticks).
#include <vector>
#include "stage.h"

// Expired film exposure response: speed loss, flattening and fog. Before the film stage.
class AgeStage : public Stage {
public:
    std::string name() const override { return "age"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;
};

// "Output": Direct, Cinema, Darkroom, Scanner, Optical, LED Table, Projector.
class PrintStage : public Stage {
public:
    std::string name() const override { return "print"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    // Projector with Sharpen, and sizes where the blur does not fit, stay on the CPU (docs/gpu.md).
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;
};

// print.comp on the device (print.cpp), shared with DamageStage::gpu. Push constants in shader order.
struct PrintPush {
    enum { SMALL = 1, SHARPEN = 2, TEXTURE = 4, MOTTLE = 8, EDGE = 16, FLARE = 32, LUMA = 64 };
    int mode, W, H, w, h, sw, sh, r, flags, sub, dH, dV, uH, uV, mH, mV, grid;
    float v[15];
};
// One W x H dispatch of print.comp `mode`.
void printPass(GpuFrame& g, PrintPush q, int mode, int W, int H, const std::vector<float>& t, bool swap = false,
               bool luma = false);
// Appends Pillow bilinear resize taps (in -> out samples) to `t`; returns their offset.
int printTaps(std::vector<float>& t, int in, int out);
// lab.blur(frame, sigma) for the final pass to read (print.comp blurred()): writes the kernel at the start of
// the empty `t` and queues the blur passes. false, with nothing queued: the downscaled blur does not fit
// beside the frame.
bool printBlur(GpuFrame& g, PrintPush& q, std::vector<float>& t, double sigma);

// End of the float pipeline: precise clips to 0..1 (1.0 precise renders); otherwise 8-bit
// levels as 1.0 to_image, returned as level/255 for the 8-bit steps after it.
Image encode(const Image& in, bool precise);

