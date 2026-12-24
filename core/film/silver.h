#pragma once
// The published measurements Silver is built from (docs/silver.md), for the fit tool and the tests.
#include <vector>
#include "film/gold.h"

namespace silver {
// Status M density of a grey exposed `stop` stops from normal in 3200 K light.
struct Step { double stop, density[3]; };
extern const std::vector<Step> curve;
// RMS granularity x 1000 through a 48 um aperture of one layer's dye (cyan, magenta, yellow) at a density of it.
struct Reading { double density, rms; };
extern const std::vector<Reading> grain[3];
// What a densitometer reads through developed film with this much of each dye, orange mask included.
gold::Vec3 statusM(const gold::Vec3& dye);
}  // namespace silver
