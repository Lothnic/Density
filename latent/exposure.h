#pragma once
// How the engine sets a Shot up. develop(), proof() and closer() must agree to the bit, so only this knows it.
#include "film/gold.h"
#include "recipe.h"

namespace latent {
inline const gold::Stock& stock(Film f) { return f == Film::Silver ? gold::silverStock() : gold::stillStock(); }
gold::RenderOptions exposure(const Shot& shot, bool glow);  // glow: light coming back through the base
}
