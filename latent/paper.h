#pragma once
// The print: how the light that comes through a negative becomes dye on paper. docs/paper.md.
#include "recipe.h"

namespace latent {

// Scene light (.18 is grey, highlights exceed 1) to a finished print, linear sRGB 0..1: 0 is the deepest black, bare
// paper is 1. Grey stays grey. Smooth from 0 to 1000 and beyond, but the three colours depend on each other: a table
// of it needs three dimensions, evenly spaced in stops.
Vec3 paper(Film film, const Vec3& light);

// The three layers of a film do not climb quite together, so greys drift in colour from shadow to highlight.
// Takes that drift out of printLight(), each colour by itself, up to 7 stops over grey. Belongs before the print's own
// adjustments.
Vec3 neutral(Film film, const Vec3& light);

}  // namespace latent
