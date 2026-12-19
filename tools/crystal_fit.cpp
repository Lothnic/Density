// Fits the colour stock's crystal population (median diameter, size spread and silver halide
// fraction per layer) so that the crystal engine's expected characteristic curve
// matches the gold model's curve and its 48 um RMS granularity at net density 1.0 matches the
// target. Prints the fitted values for colourStock() in core/film/crystal.cpp and the simulated
// granularity. Run from the build tree: ./crystal_fit [target], default 5 (see docs/crystal.md).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "film/crystal.h"

namespace {
constexpr double pi = 3.14159265358979323846;
constexpr double aperture = pi * 24 * 24;  // um^2, 48 um circle

double lookup(const std::vector<float>& t, double h) {
    double x = std::clamp((std::log10(h) - grainLogH0) / grainStep, 0., grainCount - 1.);
    int i = std::min(int(x), grainCount - 2);
    return t[i] + (t[i + 1] - t[i]) * (x - i);
}

// Exposure giving net density 1.0 above fog, from the expected curve.
double unitDensity(const CrystalStock& st) {
    double fog = expectedDensity(st, 0, 0), lo = -6, hi = 3;
    for (int i = 0; i < 50; ++i) {
        double mid = (lo + hi) / 2;
        (expectedDensity(st, 0, std::pow(10., mid)) - fog < 1 ? lo : hi) = mid;
    }
    return std::pow(10., (lo + hi) / 2);
}

// Granularity predicted from the grain record (Selwyn: variance = power / aperture area).
double predicted(const CrystalStock& st) {
    return 1000 * std::sqrt(lookup(st.layers[0].power, unitDensity(st)) / aperture);
}

// RMS difference between the crystal and gold expected curves over +-2 log exposure around grey.
double curveError(const CrystalStock& st, int dye) {
    double sum = 0;
    int n = 0;
    for (double lh = gold::reference - 2; lh <= gold::reference + 2 + 1e-9; lh += .25, ++n) {
        float h = float(std::pow(10., lh));
        gold::Vec3 g;
        gold::latent({h, h, h}, g);
        double d = expectedDensity(st, 0, h) - g[dye];
        sum += d * d;
    }
    return std::sqrt(sum / n);
}

struct Fit { double curve, grain, cost; };

// p: log diameter, log spread, log fraction.
Fit evaluate(const CrystalLayer& base, const double* p, double target, double ratio, CrystalStock* out = nullptr) {
    const double d0 = std::log(base.diameter), f0 = std::log(base.fraction);
    CrystalStock st;
    st.layers = {base};
    CrystalLayer& l = st.layers[0];
    l.diameter = float(std::exp(p[0]));
    l.spread = float(std::exp(p[1]));
    l.fraction = float(std::exp(p[2]));
    if (l.diameter < .25 || l.diameter > 1.5 || l.spread < .08 || l.spread > .7 || l.fraction < .03 || l.fraction > .4)
        return {1, 1, 1e9};
    calibrate(st);
    Fit f{curveError(st, base.dye), predicted(st) * ratio, 0};
    // Curve within 0.01 density weighs as much as granularity within 5%. The weak pull towards
    // the starting population breaks the size/fraction trade-off that granularity alone leaves open.
    double g = std::log(f.grain / target) / .05, c = f.curve / .01;
    f.cost = c * c + g * g + .01 * ((p[0] - d0) * (p[0] - d0) + (p[2] - f0) * (p[2] - f0));
    if (out) *out = st;
    return f;
}
}  // namespace

int main(int argc, char** argv) {
    const double target = argc > 1 ? std::atof(argv[1]) : 5;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    const CrystalStock start = colourStock();
    const char* names[3] = {"red/cyan", "green/magenta", "blue/yellow"};
    std::printf("target 48 um RMS granularity %.1f at net density 1.0\n", target);
    for (int L = 0; L < 3; ++L) {
        const CrystalLayer& base = start.layers[L];
        double p[3] = {std::log(base.diameter), std::log(base.spread), std::log(base.fraction)};
        double ratio = 1;  // simulated / predicted granularity (aperture transmittance averaging)
        CrystalStock st;
        for (int round = 0; round < 2; ++round) {
            // Coordinate search with shrinking steps.
            double step[3] = {.3, .3, .3};
            Fit best = evaluate(base, p, target, ratio);
            for (int iter = 0; iter < 60 && step[0] > .005; ++iter) {
                bool moved = false;
                for (int k = 0; k < 3; ++k)
                    for (double sign : {1., -1.}) {
                        double q[3] = {p[0], p[1], p[2]};
                        q[k] += sign * step[k];
                        Fit f = evaluate(base, q, target, ratio);
                        if (f.cost < best.cost) {
                            best = f;
                            std::copy(q, q + 3, p);
                            moved = true;
                        }
                    }
                if (!moved)
                    for (double& s : step) s /= 2;
            }
            evaluate(base, p, target, ratio, &st);
            // Simulated granularity: 256 apertures per seed, so average four seeds (about 2% noise).
            double rms = 0;
            for (uint32_t seed : {11, 12, 13, 14}) rms += granularity(st, 0, seed).rms / 4;
            ratio = rms / predicted(st);
            std::printf("  %s round %d: diameter %.3f spread %.3f fraction %.3f | curve rms %.4f"
                        " | granularity simulated %.2f predicted %.2f\n",
                        names[L], round, st.layers[0].diameter, st.layers[0].spread, st.layers[0].fraction,
                        best.curve, rms, predicted(st));
        }
        const CrystalLayer& l = st.layers[0];
        std::printf("layer %d: diameter %.3f, spread %.3f, fraction %.3f\n", L, l.diameter, l.spread, l.fraction);
    }
}
