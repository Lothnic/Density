#pragma once
// Closer: any spot of a developed negative at any magnification, down to single crystals. Simulated again from the
// photo and the Shot, so it needs the photo's full picture and the emulsion version the negative was made with.
#include <functional>
#include <memory>
#include <vector>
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

struct Grain {  // one silver halide crystal
    float x, y;              // its centre, um from the top left corner of the window asked for
    float depth;             // 0 at the film's surface, where the light comes in, 1 at its base
    float size, thick;       // um: diameter of the circle with its face's area, and thickness
    float angle, random;     // how it lies, 0..2 pi, and a number 0..1 to draw it by. The film has no use for them; they
                             // come from the crystal's place, so they are always the same
    uint8_t dye;             // what its layer makes: 0 cyan, 1 magenta, 2 yellow
    bool plate;              // flat, else a cube with edges of `thick`
    bool latent;             // it caught enough light to develop
    bool reached, developed;  // development has got here; and made dye of it: of nearly every latent one, and a few others
};
// The negative's crystals one by one, deepest first: those centred in width x height um around (x, y), 0..1 of the
// picture. Of each of the three layers the uppermost `slice` um, over 0 and up to 3, as a thin cut under a microscope
// shows them: the large, fast crystals lie in the first um, smaller and many more below. Always on the processor, a few
// ms for 20 x 20 x 1 um. A window of more than 30 000 um^3 a layer is narrowed around its middle, x and y stay as asked.
std::vector<Grain> grains(const Image& linear, const Shot& shot, double x, double y, double width, double height, double slice,
                          const gold::Veil* glow = nullptr);

}  // namespace latent
