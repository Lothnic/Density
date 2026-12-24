// Fits the colour stock's coatings (crystal sizes, silver, coupler limits and sensitivity classes of the fast,
// medium and slow part of each layer) so that the crystal engine's 48 um RMS granularity follows a data sheet's
// curves over density while calibrate() keeps the characteristic curve on the gold model's. Prints the table
// for goldStock() in core/film/gold.cpp or silverStock() in core/film/silver.cpp, then the simulated granularity as a check (docs/crystal.md).
// Run from the build tree: ./crystal_fit [generations] [silver], default 200 and Gold, about a minute on 16 threads;
// ./crystal_fit 0 only checks the stock as it is.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <tuple>
#include "film/crystal.h"
#include "film/silver.h"

namespace {
constexpr double pi = 3.14159265358979323846, aperture = pi * 24 * 24;  // um^2, 48 um circle
using silver::Reading;  // net density, diffuse RMS granularity x 1000

// Read off the granularity curves of Kodak's technical information sheet for VERITA 200D 5206/7206, an
// ISO 200 daylight colour negative. A stand-in of the same speed: Gold 200 has no published RMS values.
const std::vector<Reading> daylight[3] = {
    {{.07, 11.5}, {.17, 13}, {.32, 14}, {.49, 11.4}, {.66, 8.3}, {.80, 7}, {1.07, 7.4}, {1.32, 7.7}, {1.61, 7.6}, {1.86, 6.8}},
    {{.05, 8.5}, {.14, 9.9}, {.28, 9.2}, {.41, 8.3}, {.56, 7.6}, {.70, 6.9}, {.94, 6.6}, {1.17, 6.5}, {1.42, 6.6}, {1.64, 5.8}},
    {{.06, 15.3}, {.15, 17.1}, {.28, 19.4}, {.42, 20.1}, {.57, 19.3}, {.73, 18.3}, {1.05, 17.8}, {1.34, 16.2}, {1.64, 15.2}, {1.98, 13.3}}};
const std::vector<Reading>* sheet = daylight;
// Modulation transfer of that sheet and of Silver's, %, at 20, 30 ... 80 cycles/mm.
using Sharpness = double[3][7];
const Sharpness sharpDaylight = {{72, 50.9, 35.6, 24.8, 16.5, 11.1, 7.9}, {89.1, 74.9, 56.7, 42.9, 31.9, 24.1, 19}, {77, 60.9, 47.2, 36.9, 28.5, 22.2, 18}};
const Sharpness sharpTungsten = {{104.2, 86.7, 70.7, 59.1, 50.2, 43.4, 38.3}, {98.6, 79.6, 64.5, 52.9, 42.8, 35, 29.4}, {78.5, 57.3, 42.7, 32.8, 25.4, 20, 16.3}};
const gold::Stock* film = &gold::goldStock();

// Granularity at a net density from the grain record (Selwyn: variance = power / aperture area).
double predicted(const CrystalLayer& l, double net) {
    int i = 1;
    while (i < grainCount - 1 && l.mean[i] - l.mean[0] < net) ++i;
    const double low = l.mean[i - 1] - l.mean[0], step = l.mean[i] - l.mean[i - 1];
    const double f = std::clamp(step > 0 ? (net - low) / step : 0., 0., 1.);
    // Clouds on the aperture's edge count in part, so grain as wide as film's reads a few percent lower. The share
    // of a Gaussian's noise that a disc of radius 24 holds is 1 - exp(-u) (I0(u) + I1(u)), here for large u.
    const double u = 24 * 24 / (2. * l.sigma[i] * l.sigma[i]), lost = std::sqrt(2 / (pi * u)) * (1 - 1 / (8 * u));
    return 1000 * std::sqrt((l.power[i - 1] * (1 - f) + l.power[i] * f) / aperture * (1 - lost));
}

// RMS difference between the expected and the film's curve over +-2 log exposure around grey.
double curveError(const CrystalLayer& l) {
    double sum = 0;
    int n = 0;
    for (int i = 0; i < grainCount; ++i) {
        const double lh = grainLogH0 + i * grainStep;
        if (std::fabs(lh - film->reference) > 2) continue;
        const float h = float(std::pow(10., lh));
        gold::Vec3 g;
        gold::latent({h, h, h}, g, nullptr, *film);
        sum += (l.mean[i] - g[l.dye]) * (l.mean[i] - g[l.dye]), ++n;
    }
    return std::sqrt(sum / n);
}

// Genes: log fast diameter, log diameter ratios, log silver fractions, log coupler limits, first class of the
// fast and the medium coating, size spread of the fast and of the other two, classes shared with the next coating.
constexpr int genes = 15;
using Genome = std::array<double, genes>;
const double low[genes] = {.35, 1.15, 1.15, .03, .03, .05, .1, .1, .3, 8.6, 3.6, .15, .18, .6, .6};
double high[genes] = {1.3, 2.6, 2.6, .4, .4, .4, 1.5, 2, 20, 13.4, 8.4, .5, .5, 5.4, 5.4};
bool logarithmic(int g) { return g < 9; }
double bound(const double* b, int g) { return logarithmic(g) ? std::log(b[g]) : b[g]; }

CrystalStock build(const CrystalLayer& base, const Genome& x) {
    CrystalStock s;
    s.film = film;
    s.layers = {base};
    double diameter = 0;
    const int fast = int(std::lround(x[9])), medium = int(std::lround(x[10]));
    for (int k = 0; k < 3; ++k) {
        CrystalPart& p = s.layers[0].parts[k];
        diameter = k ? diameter / std::exp(x[k]) : std::exp(x[0]);
        p.diameter = float(diameter);
        p.fraction = float(std::exp(x[3 + k]));
        p.limit = float(std::exp(x[6 + k]));
        p.spread = float(x[k ? 12 : 11]);
        p.slowest = k == 0 ? fast : k == 1 ? medium : 0;
        p.fastest = k == 0 ? 15 : k == 1 ? std::min(15, fast + int(std::lround(x[13])) - 1) : std::min(15, medium + int(std::lround(x[14])) - 1);
        // Class 0 is the most sensitive, and the largest crystals are, as in a real film.
        std::tie(p.slowest, p.fastest) = std::pair(15 - p.fastest, 15 - p.slowest);
    }
    if (diameter >= .25) calibrate(s);  // too near the engine's 0.2 um clamp otherwise
    return s;
}

// Curve within .008 density weighs as much as granularity within 10% at every reading.
double cost(const CrystalLayer& base, const Genome& x) {
    const CrystalStock s = build(base, x);
    const CrystalLayer& l = s.layers[0];
    if (l.parts[2].diameter < .25) return 1e9;
    double c = std::pow(curveError(l) / .008, 2);
    for (const Reading& r : sheet[l.dye])
        c += std::pow(std::log(predicted(l, r.density) / r.rms) / .1, 2) / double(sheet[l.dye].size());
    for (const CrystalPart& p : l.parts) {
        c += std::pow(std::max(p.yield - 12, 0.), 2);  // dye per silver stays plausible
        // From 30 crystals per cell on, the graphics card draws them in double: ten times slower (crystal.inc, poisson()).
        const double volume = (.696 * (1 - l.tabular) + .785 / l.aspect * l.tabular) * std::pow(p.diameter, 3) * std::exp(4.5 * p.spread * p.spread);
        c += std::pow(std::max(p.fraction / volume - 27, 0.), 2);
    }
    return std::isfinite(c) ? c : 1e9;
}

// Prints how light has to spread inside the emulsion (gold::Glow::scatter, tail) for the film to be as sharp as its
// sheet: the dye clouds take their part of the contrast after it.
void spread(const CrystalStock& stock, int layer, const double* wanted) {
    double clouds[7], best = 1e9, sigma = 0, tail = 0;
    for (int i = 0; i < 7; ++i) clouds[i] = 100 * cloudResponse(stock, layer, std::pow(10., film->reference), 20 + 10 * i);
    const auto ours = [&](int i, double s, double l) {
        const double w = 2 * pi * (20 + 10 * i) / 1000;
        return clouds[i] * std::exp(-w * w * s * s / 2) / (1 + w * w * l * l);
    };
    for (double s = 0; s < 6; s += .05)
        for (double l = 0; l < 8; l += .05) {
            double miss = 0;
            for (int i = 0; i < 7; ++i) miss += std::pow(ours(i, s, l) - wanted[i], 2);
            if (miss < best) best = miss, sigma = s, tail = l;
        }
    std::printf("    light spreads by %.2f um with a tail of %.2f um. Sharpness, %%: sheet / film / dye clouds alone\n", sigma, tail);
    for (int i = 0; i < 7; ++i) std::printf("    %d cycles/mm: %.0f / %.0f / %.0f\n", 20 + 10 * i, wanted[i], ours(i, sigma, tail), clouds[i]);
}

// Differential evolution.
Genome search(const CrystalLayer& base, int generations) {
    constexpr int people = 48;
    std::vector<Genome> all(people), next;
    std::vector<double> value(people), trial(people);
    std::mt19937 rng(5u + unsigned(base.dye));
    std::uniform_real_distribution<double> u;
    const auto any = [&](int g) { return bound(low, g) + (bound(high, g) - bound(low, g)) * u(rng); };
    for (Genome& x : all)
        for (int g = 0; g < genes; ++g) x[g] = any(g);
    for (int step = 0; step <= generations; ++step) {
        next = all;
        const Genome& best = all[size_t(std::min_element(value.begin(), value.end()) - value.begin())];
        if (step)
            for (int i = 0; i < people; ++i) {
                const Genome &a = all[rng() % people], &b = all[rng() % people];
                const int always = int(rng() % genes);
                const double f = .4 + .5 * u(rng);
                for (int g = 0; g < genes; ++g) {
                    if (g != always && u(rng) >= .8) continue;
                    const double v = all[i][g] + .6 * f * (best[g] - all[i][g]) + f * (a[g] - b[g]);
                    next[i][g] = v < bound(low, g) || v > bound(high, g) ? any(g) : v;
                }
            }
#pragma omp parallel for schedule(dynamic)
        for (int i = 0; i < people; ++i) trial[i] = cost(base, next[i]);
        for (int i = 0; i < people; ++i)
            if (!step || trial[i] < value[i]) value[i] = trial[i], all[i] = next[i];
    }
    return all[size_t(std::min_element(value.begin(), value.end()) - value.begin())];
}
}  // namespace

int main(int argc, char** argv) {
    const int generations = argc > 1 ? std::atoi(argv[1]) : 200;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc > 2 && !std::strcmp(argv[2], "silver")) {
        film = &gold::silverStock(), sheet = silver::grain;
        high[0] = 1.7, high[9] = 13.9;  // a faster film has larger crystals
    }
    CrystalStock stock = colourStock(*film);
    const char* names[3] = {"red/cyan", "green/magenta", "blue/yellow"};
    for (int L = 0; L < 3; ++L) {
        if (generations > 0) stock.layers[L] = build(stock.layers[L], search(stock.layers[L], generations)).layers[0];
        const CrystalLayer& l = stock.layers[L];
        std::printf("%s: curve rms %.4f\n        {", names[L], curveError(l));
        for (const CrystalPart& p : l.parts)
            std::printf("{%.3ff, %.3ff, %.2ff, %.2ff, %d, %d}%s", p.fraction, p.diameter, p.spread, p.limit, p.slowest, p.fastest,
                        &p == &l.parts.back() ? "},\n" : ", ");
        std::printf("    yields %.2f %.2f %.2f\n", l.parts[0].yield, l.parts[1].yield, l.parts[2].yield);
        // Simulated: 256 apertures per seed, so average four seeds (about 2% noise).
        std::vector<double> rms(sheet[L].size());
#pragma omp parallel for schedule(dynamic)
        for (int i = 0; i < int(rms.size()) * 4; ++i) {
            const double v = granularity(stock, L, uint32_t(11 + i % 4), {}, sheet[L][size_t(i / 4)].density).rms / 4;
#pragma omp atomic
            rms[size_t(i / 4)] += v;
        }
        std::printf("    net density: sheet / predicted / simulated granularity\n");
        for (size_t i = 0; i < rms.size(); ++i)
            std::printf("    %.2f: %.1f / %.1f / %.1f\n", sheet[L][i].density, sheet[L][i].rms, predicted(l, sheet[L][i].density), rms[i]);
        spread(stock, L, (film == &gold::goldStock() ? sharpDaylight : sharpTungsten)[L]);
    }
}
