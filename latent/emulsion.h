#pragma once
// What the film does: light in, dye out, and what that dye looks like. Pictures going in are linear sRGB
// (grey .18, highlights may exceed 1); negatives are dye density above base, cyan magenta yellow per pixel.
#include "paper.h"
#include "recipe.h"
#include "image.h"
#include "stage.h"  // CrystalWatch, CrystalProgress

namespace latent {

// Raise when the same Shot of the same photo gives a different negative (crystals, curves, glow).
inline constexpr int emulsionVersion = 1;
// Raise when the same negative gives a different print. Old prints keep their pixels (room.h).
inline constexpr int paperVersion = 1;

// Develops every crystal of the frame. `watch` sees each finished tile on this thread; throwing from it stops the
// work (throw something that is not a std::exception). Needs the graphics card unless `cpu`, which takes about 60
// times longer: tests only. Seconds follow the film area, not the pixels; peak memory is two frames of floats,
// up to four on medium format below 13 MP or so, where the glow is worked out at the picture's own pixels.
Image develop(Image linear, const Shot& shot, const CrystalWatch& watch = {}, bool cpu = false);

// The hint before developing: light and colour only, no grain, no glow. Display sRGB, same size; meant for a small
// picture (about 480 px), where it takes a few milliseconds.
Image proof(const Image& linear, const Shot& shot);
Image sketch(const Image& linear, const Shot& shot);  // the negative of that proof, dye density

// The way back from a negative. printLight() is the scene light the paper receives (.18 is grey, highlights exceed
// 1), paper() (paper.h) the print it leaves; a print's brightness, contrast and warmth act between the two.
Vec3 printLight(Film film, const Vec3& density);

// The negative itself on a light table, orange base included, or the grey one of black-and-white film. Linear sRGB.
Vec3 lightTable(Film film, const Vec3& density, bool grey = false);

float encode(float linear);  // sRGB curve, clipped to 0..1
float decode(float srgb);

}  // namespace latent
