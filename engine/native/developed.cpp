#include "developed.h"
#include <algorithm>
#include <cmath>

namespace film {
namespace {
constexpr double cut = 2.5;
// Chance of four or more photons where x come on average.
double four(double x) {
    if (x > .1) return 1 - std::exp(-x) * (1 + x * (1 + x / 2 * (1 + x / 3)));
    double sum = 0, term = x * x * x * x / 24; for (int k = 5; k < 16; k++) sum += term, term *= x / k;           // without the loss of digits
    return sum * std::exp(-x);
}
}

Developed::Developed(const Profile &film) {
    const double size = film.layers[0].sizeSpread, speed = film.layers[0].speedSpread;
    for (const Layer &l : film.layers) if (l.sizeSpread != film.layers[0].sizeSpread || l.speedSpread != film.layers[0].speedSpread) throw Error("coatings of different spread");
    for (int i = 0; i < chances; i++) {                         // the average over all speeds, by Simpson's rule
        const double photons = std::exp2(lowest + (double)i / steps); double sum = 0, all = 0; constexpr int n = 200;
        for (int j = 0; j <= n; j++) { const double b = -cut + 2 * cut * j / n, w = std::exp(-.5 * b * b) * (j == 0 || j == n ? 1 : j % 2 ? 4 : 2); sum += w * four(photons * std::exp(speed * b)); all += w; }
        chance[i] = (float)std::log2(sum / all);
    }
    const double octaves = 2 / std::log(2.);                    // log2(size^2) = octaves * (size spread * b - its square / 2)
    for (int k = 0; k < nodes; k++) {
        const double at = first + (double)k / perOctave, line = k == nodes - 1 ? 0 : (logChance((float)(at + .25)) - logChance((float)(at - .25))) / .5; double top = k == nodes - 1 ? 0 : -1e9;
        // The table is a curve of short straight pieces: lift the line until it is above all of them, and a little for rounding.
        for (int j = 0; j <= 400 && k < nodes - 1; j++) { const double own = octaves * (size * cut * (j - 200) / 200 - size * size / 2); top = std::max(top, (double)logChance((float)(at + own)) - line * own); }
        height[k] = (float)(top + (k < nodes - 1 ? 1e-4 : 0)); slope[k] = (float)line;
        mass[k] = (float)(std::exp2(height[k]) * std::exp(2 * line * line * size * size - line * size * size) / std::erf(cut / std::sqrt(2.)));
    }
}

const Developed &developed(const Profile &film) { static const Developed table(film); return table; }

float Developed::logChance(float logPhotons) const {
    const float at = (logPhotons - lowest) * steps; if (at < 0) return chance[0] + at * (4.f / steps);          // four photons: the fourth power
    const int i = std::min((int)at, chances - 2); return chance[i] + std::min(at - (float)i, 1.f) * (chance[i + 1] - chance[i]);
}
}
