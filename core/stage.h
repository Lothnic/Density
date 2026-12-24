#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include "image.h"
#include "settings.h"

// What "Grain · every crystal" just did: one finished tile of the negative. Pointers last for the call.
struct CrystalProgress {
    double done = 0;                      // share of the negative finished, 0..1
    uint64_t crystals = 0, developed = 0;  // so far
    int x = 0, y = 0, width = 0, height = 0;  // the tile, in pixels of the input
    int fullWidth = 0, fullHeight = 0;        // the input
    const float* dye = nullptr;           // its dye density above base, cyan magenta yellow per pixel
    // Now and then (null otherwise): the same crystals at the tile's centre, magnified. Dye as above.
    const float* loupe = nullptr;
    int loupeWidth = 0, loupeHeight = 0;
    double loupePitch = 0;                // um per loupe pixel
};
using CrystalWatch = std::function<void(const CrystalProgress&)>;

// Where the image sits in time and in the full frame.
struct FrameInfo {
    int frame = 0;          // film exposure index (1.0: engine.render frame)
    uint32_t seed = 3481;   // base seed; stages add the grade's "Seed" the way 1.0 did
    int fullWidth = 0;      // full image size at this render scale; 0 = the input's own size
    int fullHeight = 0;
    int x = 0, y = 0;       // region offset inside the full image (tiled/region rendering)
    int span = 0;           // full-resolution long side when the input is a proxy; 0 = not a proxy
    // Photo exports and "Develop film" set this: "Grain · every crystal" then develops each crystal of the
    // negative (seconds to minutes) and reports every tile here. It may throw to stop; not a std::exception,
    // which means a failed device. Unset (previews, video): the same grain from the crystal statistics.
    const CrystalWatch* crystals = nullptr;
};

class GpuFrame;  // gpu.h

// One pipeline step. Pure: the input and settings are never modified.
// Region renders: the caller passes the region plus any context border; offsets only move
// position-dependent effects (the grain hash) into place.
class Stage {
public:
    virtual ~Stage() = default;
    virtual std::string name() const = 0;
    virtual Image apply(Image in, const Settings& s, const FrameInfo& f) const = 0;
    // Vulkan graphs (docs/gpu.md): queue this stage's work on the device-resident frame and return true,
    // or return true with nothing queued when the grade leaves the frame unchanged. false: the graph
    // downloads the frame and runs apply() on the CPU.
    virtual bool gpu(GpuFrame&, const Settings&, const FrameInfo&) const { return false; }
};
