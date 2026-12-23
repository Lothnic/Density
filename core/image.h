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

// The same frame at 8 bits. Stills, RAW proofs and video frames are 8-bit sources, and the screen, JPEG and
// video take 8 bits: Graph::run8 moves a quarter of the bytes of an Image.
struct Rgb8 {
    int width = 0, height = 0;
    std::vector<uint8_t> data;  // width*height*3
    std::function<Image(int width, int height, const Settings&)> redevelop;  // as Image
    Rgb8() = default;
    Rgb8(int w, int h) : width(w), height(h), data(size_t(w) * h * 3) {}
};
Image toImage(const Rgb8& x);  // k/255
Rgb8 toRgb8(const Image& x);   // clipped to [0, 1] and rounded; NaN is 0

// Process setup for render loops (app, CLI, bench), called first in main:
// - glibc returns every freed frame-sized buffer to the OS and faults it in again on the next
//   allocation, which costs more than the stage maths at 1080p: buffers up to 128 MB stay in the heap
//   and up to 256 MB of free heap stays resident.
// - OpenMP spins one thread per logical CPU; beside FFmpeg's decode threads (playback) or other load,
//   preempted spinners stall every parallel loop. One thread per physical core (SMT 2 assumed).
void setupRendering();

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
