// Crystals and scan on the processor, for computers without a usable graphics card. Slow, and in the last bits not the same
// picture as the card's: it rounds elsewhere and has another cosine.
#pragma once
#include "film.h"

namespace film {
struct Tile { int x, y, w, h; };                                // output pixels
// Scan density of a tile's pixels into `out`, `stride` pixels a row. Several threads may work on different tiles.
void scanTile(const Field &light, const Profile &, float pitch, uint32_t seed, const Tile &, Rgb *out, size_t stride, bool fast = false);
}
