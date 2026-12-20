#pragma once
// Classic (non-physical) grain from 1.0 engine.render, with the grainctl response controls,
// and the grain_meter.py patch statistics.
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include "stage.h"

// One grain cell's standard normal value: layer 0 is the shared (mono) field, 1-3 the per-channel
// chroma fields; cx, cy are cell coordinates in the full image. 1.0 drew these with NumPy's
// generator; 2.0 hashes them so regions and tiles reproduce a full render exactly.
using GrainCells = std::function<float(int layer, int cx, int cy)>;
float grainCell(uint32_t seed, int layer, int cx, int cy);

// 1.0 grain block with explicit cells (tests feed it the NumPy draws).
Image classicGrain(Image in, const Settings& s, const FrameInfo& f, const GrainCells& cells);

// Runs when "Grain" is set and "Physical" is not (physical grain is FilmStage's). 1.0 took the
// tone weighting luma right after warmth; this stage takes it from its own input (docs/2.0.md).
class GrainStage : public Stage {
public:
    std::string name() const override { return "grain"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};

// grain_meter.measure on an RGB patch given in display units (0-1, scaled to 0-255 levels as 1.0).
// Throws std::runtime_error on the same patch checks. An undefined correlation is NaN.
struct GrainChannel {
    double mean, rms, trendSpan, clippedFraction;
    std::array<double, 4> acfX, acfY;  // lags 1, 2, 4, 8 px
};
struct GrainStats {
    std::array<GrainChannel, 3> channels;  // R, G, B
    double rg, rb, gb;                     // residual correlation between channels
};
GrainStats measureGrain(const Image& patch);
