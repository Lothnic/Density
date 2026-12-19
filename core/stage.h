#pragma once
#include <cstdint>
#include <string>
#include "image.h"
#include "settings.h"

// Where the image sits in time and in the full frame.
struct FrameInfo {
    int frame = 0;          // film exposure index (1.0: engine.render frame)
    uint32_t seed = 3481;   // base seed; stages add the grade's "Seed" the way 1.0 did
    int fullWidth = 0;      // full image size at this render scale; 0 = the input's own size
    int fullHeight = 0;
    int x = 0, y = 0;       // region offset inside the full image (tiled/region rendering)
    int span = 0;           // full-resolution long side when the input is a proxy; 0 = not a proxy
};

// One pipeline step. Pure: the input and settings are never modified.
// Region renders: the caller passes the region plus any context border; offsets only move
// position-dependent effects (the grain hash) into place.
class Stage {
public:
    virtual ~Stage() = default;
    virtual std::string name() const = 0;
    virtual Image apply(const Image& in, const Settings& s, const FrameInfo& f) const = 0;
};
