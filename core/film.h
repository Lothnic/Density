#pragma once
// Native film stage: halation, physical grain and stock cube, ported from 1.0 native/.
// The kernel (pixel.inc) is shared verbatim by the CPU path and film.comp.
#include <cstdint>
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
    Image apply(const Image& in, const Settings& s, const FrameInfo& f) const override;

private:
    Backend backend;
    int tile;
};

#ifdef WITH_VULKAN
std::string deviceName(bool hardware);
void dispatch(float* host, int total, int start, int rgb, const std::vector<Params>& passes);
#endif
