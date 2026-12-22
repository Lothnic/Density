#pragma once
// Microscope workspace: a region of the frame rendered by the crystal engine (core/film/crystal.h,
// docs/crystal.md) with inspection buffers, plus 1.0's grain inspector (inspector.py: the same grade
// with and without grain, side by side or as an amplified difference, at 100/200/400 %).
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "film/crystal.h"
#include "image.h"
#include "settings.h"

enum class MicroscopeMode {
    Render,       // crystal engine sRGB of the region (renderRegion)
    Statistical,  // full-frame statistical model of the same region (renderStatistical)
    Density,      // per-layer dye density above base (CrystalInspect::density), one layer shown
    Developed,    // developed-crystal mask per layer (CrystalInspect::developed)
    Crystals,     // crystal listing inside the inspection box (positions, sizes, latent/developed)
    Compare,      // 1.0 inspect_grain: grade without grain | grade with physical grain
    Difference,   // 1.0 inspector difference view: 128 + 8 x (with - without), clipped
};

struct MicroscopeRequest {
    std::shared_ptr<const Image> linear;  // linear RGB of the full frame (or of region + margin, see crystalMargin)
    int fullWidth = 0, fullHeight = 0;
    CrystalRegion region;    // image pixels; scale = output pixels per image pixel (zoom)
    Settings grade;          // ev, development, push, halation and gate come from the grade
    MicroscopeMode mode = MicroscopeMode::Render;
    int layer = 0;           // Density/Developed
    uint32_t seed = 3481;    // + grade "Seed", as the film stage
    int frame = 0;
    CrystalDevice device = CrystalDevice::Auto;
    // Crystals listed (CrystalInspect::box/limit): um from the full frame's top-left and the base.
    // An empty box lists none, except in Crystals mode: an 8 um square at the region centre, every layer.
    float box[6] = {};
    size_t limit = 20000;
};

struct MicroscopeResult {
    Image image;             // what the mode shows (Compare: the two halves side by side)
    CrystalInspect inspect;  // filled for Render/Density/Developed/Crystals
    std::string device;      // "CPU" or the Vulkan device used
};

// The grade's crystal settings: ev from Exposure, kelvin from Illuminant, Dev time/temp, Push pull,
// Halation x AH backing transmission, gate from Gauge. Colour stock unless the stock is monochrome.
CrystalSettings crystalSettings(const Settings& grade);
const CrystalStock& crystalStockFor(const Settings& grade);
MicroscopeResult inspect(const MicroscopeRequest& r);
