// The light transport worked out as a list of steps, so that the processor (transport.cpp) and the card (light_card.cpp) do the same ones.
#pragma once
#include "film.h"

namespace film {
constexpr int margin = 8;                                   // a halved copy reaches so far beyond the picture on every side
constexpr int half(int n, int had) { return (n + 1) / 2 + 2 * margin - had; }           // length of the halved copy of a side with n pixels, which has a margin of `had`
constexpr int firstOfTwelve(int i, int had) { return had + 2 * (i - margin) - 5; }      // the pixels a halved pixel comes from; those outside are dark
extern const float halving[12];                             // and their weights

// Where a full-size pixel lies on a smaller copy, and how it is mixed from four neighbours there: 1 first, then 0, 2, 3, each sum rounded once.
struct Mix { int first; float w[4]; };
struct LightPlan {
    // One copy of the scene, each half the size of the one before; the first is the scene. No taps: it only leads to the next.
    struct Level { std::vector<Tap> taps; std::vector<Mix> columns, rows; };            // no columns and rows for the scene
    std::vector<Level> levels; float exposure = 1; bool neverBelowZero = false;
};
LightPlan planLight(int w, int h, const Profile &, float pitch, float exposure);
Field carryOut(const LightPlan &, const Field &scene, const std::function<void()> &pulse, Convolver * = nullptr);
}
