#pragma once
// A negative on disk: the density of every pixel, for good. Written once, never changed.
#include <filesystem>
#include "recipe.h"
#include "image.h"

namespace latent {

struct NegativeInfo {
    int width = 0, height = 0;
    Shot shot;
    int emulsion = 0;                      // emulsionVersion it was developed with
    uint64_t crystals = 0, developed = 0;  // counted by the simulation
};

// Atomic: `file` appears complete, and on the disk itself, or not at all; an existing file is never replaced (throws).
// Density is kept in steps of 1/256, so within .002 (.0011 RMS; the finest grain, medium format at 12 MP, is .018 in
// the midtones). Below 0 it is stored as 0.
void writeNegative(const std::filesystem::path& file, const Image& density, const NegativeInfo& info);
// Everything about a negative but its pixels. Notices a file cut short, not every damaged pixel. Throws std::runtime_error.
NegativeInfo readInfo(const std::filesystem::path& file);
// Pixels x..x+w, y..y+h at 1 / 2^level of the size (level 0 is the negative). Smaller levels average the light that
// gets through, not the density, as a smaller print would. Only the needed parts are read. A damaged file throws.
Image readNegative(const std::filesystem::path& file, int level, int x, int y, int w, int h);
Image readNegative(const std::filesystem::path& file, int level = 0);  // all of it
int levels(const NegativeInfo& info);                                  // level 0 .. levels-1; the last fits in 512 px
inline int levelSide(int full, int level) { return int((int64_t(full) + (int64_t(1) << level) - 1) >> level); }  // rounded up

}  // namespace latent
