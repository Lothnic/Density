// From the density a scanner sees to the light of the finished picture. Reference: 0x9fbec, glow strength 0x92b48-0x92cac.
#pragma once
#include "film.h"
#include <algorithm>
#include <array>
#include <bit>

// The coloured dyes overlap: how much each scanner channel sees of the red, green and blue record's dye.
// `stained` is the reference's order of additions; the scan and the proof both use it.
film::Rgb stained(film::Rgb dye);

// An 8-bit value that only grows with x, looked up instead of computed: which value begins where is found once, by trying the function itself.
// ../test_tone.cpp compares it with the function, with `all` for every number there is.
class Steps {
    std::array<float, 257> begin{}; std::vector<uint8_t> near; uint32_t first = 0;         // near: the value at the start of each 256th of an octave
public:
    explicit Steps(const std::function<uint8_t(float)> &);
    uint8_t operator()(float x) const { if (!(x >= begin[1])) return 0; int v = near[std::min<size_t>((std::bit_cast<uint32_t>(x) >> 15) - first, near.size() - 1)]; while (x >= begin[v + 1]) v++; return (uint8_t)v; }
};

struct Positive {
    // scanStops: brightening of the scan in stops, all in all: normally profile.lift. glow: Helium's smooth blue glow is added.
    Positive(const film::Profile &, float scanStops, bool glow);
    // Linear sRGB, not limited to 1. glowStrength: from the function below; without it 0. Silver looks at the red channel only.
    film::Rgb operator()(film::Rgb scanDensity, float glowStrength) const;
    // The same for a row of the finished picture, as displayByte gives it: RGB, 8 bits. glowStrength: one for each pixel, or null.
    void row(const film::Rgb *scanDensity, const float *glowStrength, int width, uint8_t *rgb) const;
private:
    void dyes(film::Rgb, float (&)[3]) const;                   // what is left of the scanner's densities when the film's base and the overlap are gone
    float light(float dye, int channel) const;
    film::Rgb glowing(const float (&light)[3], float strength) const;
    const film::Profile &film; float base[3], balance, scan, usualScan; bool glow; std::vector<Steps> steps;          // steps: from a channel's dye to its 8 bits, for pixels without glow
};

// Helium only: the strength of the smooth blue glow at one pixel, 0 to 0.132. sceneLight: the scene BEFORE transport and exposure;
// transportedBlue: the same pixel's blue after film::transport (exposure included); exposure: 2^(film - 1).
float glowStrength(const film::Rgb &sceneLight, float transportedBlue, float exposure);

// 8-bit sRGB of linear light, limited to 0..1, no dither.
uint8_t displayByte(float light);
