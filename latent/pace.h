#pragma once
// How long a film still takes, by the pace of its last tiles.
#include <vector>

namespace latent {

struct Paced { double seconds, done; };  // a tile: how long it took, and how much of the film was done with it, 0..1
// -1 until a second of tiles has shown the pace, then by the last three seconds or so: the small tiles at the start take
// long for their size. The first counts for nothing, most of its time is the photo loading and the card waking up.
inline double secondsLeft(const std::vector<Paced>& tiles) {
    double seconds = 0;
    size_t from = tiles.size();
    while (from > 1 && seconds < 3) seconds += tiles[--from].seconds;
    return seconds < 1 ? -1 : seconds * (1 - tiles.back().done) / (tiles.back().done - tiles[from - 1].done);
}

}  // namespace latent
