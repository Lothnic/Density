// Fits the colour stock's coatings (crystal sizes, silver, coupler limits and sensitivity classes of the fast,
// medium and slow part of each layer) so that the crystal engine's 48 um RMS granularity follows a data sheet's
// curves over density while calibrate() keeps the characteristic curve on the gold model's. Prints the table
// for colourStock() in core/film/crystal.cpp, then the simulated granularity as a check (docs/crystal.md).
// Run from the build tree: ./crystal_fit [generations], default 200, about a minute on 16 threads;
// ./crystal_fit 0 only checks the stock as it is.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include "film/crystal.h"

namespace {
constexpr double aperture = 3.14159265358979323846 * 24 * 24;  // um^2, 48 um circle
struct Reading { double density, rms; };  // net density, diffuse RMS granularity x 1000

// Read off the granularity curves of Kodak's technical information sheet for VERITA 200D 5206/7206, an
// ISO 200 daylight colour negative. A stand-in of the same speed: Gold 200 has no published RMS values.
const std::vector<Reading> sheet[3] = {
    {{.07, 11.5}, {.17, 13}, {.32, 14}, {.49, 11.4}, {.66, 8.3}, {.80, 7}, {1.07, 7.4}, {1.32, 7.7}, {1.61, 7.6}, {1.86, 6.8}},
    {{.05, 8.5}, {.14, 9.9}, {.28, 9.2}, {.41, 8.3}, {.56, 7.6}, {.70, 6.9}, {.94, 6.6}, {1.17, 6.5}, {1.42, 6.6}, {1.64, 5.8}},
    {{.06, 15.3}, {.15, 17.1}, {.28, 19.4}, {.42, 20.1}, {.57, 19.3}, {.73, 18.3}, {1.05, 17.8}, {1.34, 16.2}, {1.64, 15.2}, {1.98, 13.3}}};

// Granularity at a net density from the grain record (Selwyn: variance = power / aperture area).
double predicted(const CrystalLayer& l, double net) {
    int i = 1;
    while (i < grainCount - 1 && l.mean[i] - l.mean[0] < net) ++i;
    const double low = l.mean[i - 1] - l.mean[0], step = l.mean[i] - l.mean[i - 1];
    const double f = std::clamp(step > 0 ? (net - low) / step : 0., 0., 1.);
    return 1000 * std::sqrt((l.power[i - 1] * (1 - f) + l.power[i] * f) / aperture);
}

// RMS difference between the expected and gold's curve over +-2 log exposure around grey.
double curveError(const CrystalLayer& l) {
    double sum = 0;
    int n = 0;
    for (int i = 0; i < grainCount; ++i) {
        const double lh = grainLogH0 + i * grainStep;
        if (std::fabs(lh - gold::reference) > 2) continue;
        const float h = float(std::pow(10., lh));
        gold::Vec3 g;
        gold::latent({h, h, h}, g);
        sum += (l.mean[i] - g[l.dye]) * (l.mean[i] - g[l.dye]), ++n;
    }
    return std::sqrt(sum / n);
}

// Genes: log fast diameter, log diameter ratios, log silver fractions, log coupler limits, first class of the
// fast and the medium coating, size spread of the fast and of the other two, classes shared with the next coating.
constexpr int genes = 15;
using Genome = std::array<double, genes>;
const double low[genes] = {.35, 1.15, 1.15, .03, .03, .05, .1, .1, .3, 8.6, 3.6, .15, .18, .6, .6};
const double high[genes] = {1.3, 2.6, 2.6, .4, .4, .4, 1.5, 2, 20, 13.4, 8.4, .5, .5, 5.4, 5.4};
bool logarithmic(int g) { return g < 9; }
double bound(const double* b, int g) { return logarithmic(g) ? std::log(b[g]) : b[g]; }

CrystalStock build(const CrystalLayer& base, const Genome& x) {
    CrystalStock s;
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
    for (const CrystalPart& p : l.parts) c += std::pow(std::max(p.yield - 12, 0.), 2);  // dye per silver stays plausible
    return std::isfinite(c) ? c : 1e9;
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
    CrystalStock stock = colourStock();
    const char* names[3] = {"red/cyan", "green/magenta", "blue/yellow"};
    for (int L = 0; L < 3; ++L) {
        if (generations > 0) stock.layers[L] = build(stock.layers[L], search(stock.layers[L], generations)).layers[0];
        const CrystalLayer& l = stock.layers[L];
        std::printf("%s: curve rms %.4f\n        {", names[L], curveError(l));
        for (const CrystalPart& p : l.parts)
            std::printf("{%g, %g, %.3ff, %.3ff, %.2ff, %.2ff, %d, %d}%s", p.bottom - l.bottom, p.top - l.bottom, p.fraction, p.diameter,
                        p.spread, p.limit, p.slowest, p.fastest, &p == &l.parts.back() ? "},\n" : ", ");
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
    }
}
