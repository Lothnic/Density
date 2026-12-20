#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "settings.h"

// Display-referred float32 RGB, interleaved, rows top to bottom (NumPy HxWx3 layout).
struct Image {
    int width = 0, height = 0;
    std::vector<float> data;  // width*height*3
    // 1.0 engine.render `y`: display luma taken after warmth, clipped to [0,1], width*height.
    // Bloom, halation and Python grain weight by it. Empty: those stages take it from their input.
    std::vector<float> luma;
    // 1.0 im.info['raw']: set on a RAW proof (api/media.h decodeStill). Redevelops the camera data at
    // (width, height) with the grade's RAW keys; Graph::run calls it first, as engine.render rawdev.apply.
    std::function<Image(int width, int height, const Settings&)> redevelop;
    Image() = default;
    Image(int w, int h) : width(w), height(h), data(size_t(w) * h * 3) {}
};

// Reference format: <base>.raw holds little-endian float32 RGB; <base>.json is the sidecar
// {"width","height","stage","seed","frame","settings":{...}} written by tools/refcommon.py.
struct Reference {
    Image image;
    std::string stage;
    Settings settings;
    uint32_t seed = 0;
    int frame = 0;
};
Reference loadReference(const std::string& base);
void saveReference(const std::string& base, const Reference& ref);
