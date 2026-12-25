#pragma once
// Native film stage: halation, physical grain and stock cube, ported from 1.0 native/.
// The kernel (pixel.inc) is shared verbatim by the CPU path and film.comp.
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#include "stage.h"

using uint = uint32_t;
struct Params {
#include "fields.inc"
};
static_assert(sizeof(Params) == 112);

// Same field order as 1.0 filmcore.Options.
struct Options {
    uint seed, frame;
    int tile, backend, layers, reversal;
    float intensity, amount, chroma, iso, size, coefficient;
    float radius, halo, red, green, blue, gate;
    float threshold, clip, keep, broad;
    float shadows, midtones, highlights, crisp, diffusion, span;
};

enum class Backend { Cpu, Vulkan };

// Active image width in mm, indexed by the grade's "Gauge" (1.0 filmcore.GATES).
inline constexpr double gates[] = {36., 24., 12.5, 5.8, 56., 10.26, 52.48, 48.59, 121.};

// Throws when Vulkan is unavailable or disabled in this build.
std::string vulkanDevice();

// Reads the grade keys of 1.0 engine.render plus the stock profile fields that
// tools/refcommon.py exports as "profile.*" (cube path is relative to the working directory).
class FilmStage : public Stage {
public:
    explicit FilmStage(Backend backend = Backend::Cpu, int tile = 512) : backend(backend), tile(tile) {}
    std::string name() const override { return "film"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;

private:
    Backend backend;
    int tile;
};

// The graphics card is gone, and five tries in 3 seconds did not bring it back.
struct CardLost : std::runtime_error {
    CardLost() : std::runtime_error("The graphics card stopped answering. Try again; if it keeps happening, restart the computer.") {}
};

#ifdef WITH_VULKAN
std::string deviceName(bool hardware);
// crystal.comp push constants: seed key and offsets into the buffer in elements of their type.
struct CrystalPush {
    uint64_t seedKey;
    int planes, density, mask, counts, rgb, tables;
    int list, room;  // crystals left for the exact pass: a count, then two words for each of `room`
};
// Runs crystal.comp on host[bytes] in place: the cell pass over cellsX x cellsY columns of cellsZ cells (all layers), then
// the scan over width x height. Throws when the device lacks 64-bit integers, doubles or int64 atomics.
// Survives a driver that loses the card, or throws CardLost.
void crystalDispatch(void* host, size_t bytes, const CrystalPush& push, uint32_t cellsX, uint32_t cellsY, uint32_t cellsZ,
                     uint32_t width, uint32_t height);
double longestDispatch();    // seconds: NVIDIA's cards interrupt one to draw the screen, on others the screen waits for its end
void loseDevice(int times);  // for tests: the next so many dispatches find the card lost
#endif
