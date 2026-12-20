#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "stage.h"

// Input and output colour spaces (1.0 colour.py). The grade runs in sRGB display RGB; OpenColorIO
// converts in and out with a config built in code. Index 0 (sRGB) never touches OCIO.
// Settings: "Input space" indexes colourInputs(), "Output space" indexes colourOutputs().
const std::vector<std::string>& colourInputs();   // sRGB, Rec.709, Display P3, Adobe RGB, Linear, ACEScg
const std::vector<std::string>& colourOutputs();  // the first four

// Float RGB from one named space to another, clipped to 0..1.
Image convertColour(const Image& in, const std::string& src, const std::string& dst);
// Graded sRGB to the chosen output space (1.0 colour.to_output, without its 8-bit rounding).
Image toOutput(const Image& in, const Settings& s);
// ICC v4 matrix/TRC profile for an output space, built with LittleCMS.
std::vector<uint8_t> iccProfile(const std::string& space);
// Writes a still in the output space with its ICC profile embedded (1.0 colour.save), via OpenImageIO.
void saveStill(const std::string& path, const Image& graded, const Settings& s);
// FFmpeg filter suffix that tags video frames for the output space (1.0 colour.video_filter).
std::string videoFilter(const Settings& s);
// "Input  →  Output" label (1.0 colour.describe).
std::string describeColour(const Settings& s);

// 1.0 colour.to_working: source pixels in the chosen input space to sRGB for the grade.
// 1.0 rounds the result to 8 bits; 2.0 keeps float (within 0.5/255 of 1.0).
class InputSpaceStage : public Stage {
public:
    std::string name() const override { return "colour.to_working"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};
