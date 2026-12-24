#pragma once
// Closer: any spot of a developed negative at any magnification, down to single crystals. Simulated again from the
// photo and the Shot, so it needs the photo's full picture and the emulsion version the negative was made with.
#include <functional>
#include <memory>
#include "recipe.h"
#include "image.h"

namespace gold { struct Veil; }

namespace latent {

// Dye density of width x height points of `pitch` um, centred on (x, y) in 0..1 of the picture. These are the very
// crystals of the negative: averaged as light over its pixels, the density is the negative's own.
// `linear` is the photo as it was developed (all of it; only the neighbourhood is read).
// `pitch` goes from .05 um up to the negative's own pixel, where this is develop() itself; a whole number of points to
// that pixel is quickest. Points lie on whole multiples of `pitch`, so views that overlap agree to the bit, and the
// centre is off by up to half a point. Off the picture the film is clear: 0.
// 1400 x 900 points at .2 um take about a quarter of a second on the graphics card; from 1 um up the area counts.
// `between` is called at least every .05 s or so of work; throw something that is not a std::exception to give up.
// `glow` is glowOf() the same picture and Shot; without it, it is worked out again for every view.
Image closer(const Image& linear, const Shot& shot, double x, double y, double pitch, int width, int height, bool cpu = false,
             const gold::Veil* glow = nullptr, const std::function<void()>& between = {});
// The light the film's base sends back, from the whole picture: about a second for a large one. Null for a film
// without a glow.
std::shared_ptr<const gold::Veil> glowOf(const Image& linear, const Shot& shot);

}  // namespace latent
