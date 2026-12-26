// Grain without crystals (DENSITY_ENGINE_GRAIN=statistics): what the crystals of a film give on average at each light, and noise
// as strong, as skewed and as coarse as theirs. All of it follows from the film's coatings; statistics.cpp has the derivation.
#pragma once
#include "crystals_cpu.h"
#include <array>

namespace film {
struct Statistics {
    static constexpr int perStop = 8, darkest = -14, levels = 24 * perStop + 1;         // light 2^darkest, then in steps of 1/perStop stop
    // One record of the film at one light, as the shader reads it. Densities as the scanner's three channels see them.
    struct Level { float mean[3], side, grain[3], skew; };                              // side: weight of a neighbour's noise
    std::vector<Level> levelsOf;                                                        // record after record: red, green, blue, or Silver's one
    std::array<float, 4> points;                                                        // where a pixel samples the light along a side, from its centre
    float rim, thinned;                                                                 // an outermost pixel: this share of it has that share less dye
    Statistics(const Profile &, float pitch);                                           // pitch: um of film per pixel
};
// Scan density of a tile's pixels like scanTile, from the statistics.
void statisticsTile(const Field &light, const Profile &, const Statistics &, uint32_t seed, const Tile &, Rgb *out, size_t stride);
}
