// DENSITY_ENGINE_GRAIN=fast: only the crystals that develop, straight from their distribution. The exact path places every crystal and
// throws away those that got too little light. Crystals are placed independently of each other (a Poisson process), so throwing some away
// by a chance of their own leaves a Poisson process again, with fewer crystals: exactly as many, as large and as scattered as if they had
// been picked out one by one. The chance depends on one number, the photons a crystal gets on average:
//     light * gain * radius^2 * size^2,   size = exp(sizeSpread * b - sizeSpread^2 / 2),   b from a bell curve cut at 2.5
//
// So a cell makes a few more crystals than can develop and keeps each with (its chance) / (the chance it was made for). What they are made
// for has to be easy to draw from and never less than the chance. On two logarithmic scales the chance over the photons is a curve that
// only bends down, so a line that touches it lies above it. A line there is a power of the size, and a bell curve times a power of the
// size is the same bell, shifted. No crystal's size comes from a table, and nothing is lost by the line being only close.
#pragma once
#include "film.h"

namespace film {
struct Developed {
    static constexpr int perOctave = 8, nodes = 124, steps = 16, chances = 304; static constexpr float first = -6, lowest = -8;
    // For light * gain * radius^2 up to 2^(first + k / perOctave), the line is height + slope * log2(size^2). The last node is for any
    // amount of light: all may develop. mass: how many crystals to make, as a share of all there are.
    float mass[nodes], height[nodes], slope[nodes];
    float chance[chances];                                      // its base 2 logarithm, at 2^(lowest + i / steps) photons
    explicit Developed(const Profile &);                        // throws Error if the film's coatings differ in their spreads
    float logChance(float logPhotons) const;                    // between the entries; the shader does the same
};
const Developed &developed(const Profile &);                    // made once; a run has one film
}
