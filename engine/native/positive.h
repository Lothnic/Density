// From the density a scanner sees to the light of the finished picture. Reference: 0x9fbec, glow strength 0x92b48-0x92cac.
#pragma once
#include "film.h"

// The coloured dyes overlap: how much each scanner channel sees of the red, green and blue record's dye.
// `stained` is the reference's order of additions; the scan and the proof both use it.
film::Rgb stained(film::Rgb dye);

struct Positive {
    // scanStops: brightening of the scan in stops, all in all: normally profile.lift. glow: Helium's smooth blue glow is added.
    Positive(const film::Profile &, float scanStops, bool glow);
    // Linear sRGB, not limited to 1. glowStrength: from the function below; without it 0. Silver looks at the red channel only.
    film::Rgb operator()(film::Rgb scanDensity, float glowStrength) const;
private:
    const film::Profile &film; float base[3], balance, scan, usualScan; bool glow;
};

// Helium only: the strength of the smooth blue glow at one pixel, 0 to 0.132. sceneLight: the scene BEFORE transport and exposure;
// transportedBlue: the same pixel's blue after film::transport (exposure included); exposure: 2^(film - 1).
float glowStrength(const film::Rgb &sceneLight, float transportedBlue, float exposure);

// 8-bit sRGB of linear light, limited to 0..1, no dither.
uint8_t displayByte(float light);
