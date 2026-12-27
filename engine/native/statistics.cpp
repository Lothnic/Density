// Developed crystals are a Poisson process: independent, scattered evenly, each with a size, a speed and so a chance to develop.
// For such a process the averages of the light behind the film have closed forms (Campbell's theorem). With n crystals per um2, chance p,
// and s(x) the share of light that a crystal's cloud takes away at distance x, all averaged over the sizes and speeds of a coating:
//   mean light       exp(-n E[p S1]),             S1 = integral of s
//   two places       mean^2 (exp(K(d)) - 1),      K(d) = n E[p integral of s(x) s(x + d)]
//   a pixel          sums of the above over its samples and their weights in the scanner. Averaging light and not density is in it.
//   skew of a pixel  n E[p S1^3] x integral of (pixel's shape)^3, and a little of the fourth power. That is for the logarithm of light,
//                    whose bend cancels that of overlapping clouds.
// Coatings and records add up in K. A cloud is a bell curve, and 1 - exp(-a bell) is a sum of bell curves, so every integral is a sum.
#include "statistics.h"
#include "rows.h"
#include <algorithm>
#include <cmath>

namespace film {
namespace {
constexpr double tenth = 2.302585092994046, turn = 6.283185307179586;                   // log(10), 2 pi
constexpr int sizes = 16, speeds = 32, terms = 10, reach = 20;                          // reach: samples of 0.5 um between which clouds still agree
const double stain[3][3] = {{.84, .015, .002}, {.08, .98, .04}, {.025, .17, .92}};      // positive.cpp: scanner channel, dye

struct Node { double at, share; };
std::vector<Node> bell(int n) {                                                         // a normal distribution cut at 2.5 sigma, in n equal steps
    std::vector<Node> v; double sum = 0; for (int i = 0; i < n; i++) { const double z = -2.5 + 5. * (i + .5) / n; v.push_back({z, std::exp(-.5 * z * z)}); sum += v.back().share; }
    for (auto &x : v) x.share /= sum; return v;
}
double below(double x) { return .5 * std::erfc(-x * M_SQRT1_2); }

// How the scanner weighs samples 0.5 um apart in a pixel from `corner` on: its square blurred by 1 um.
std::vector<double> weights(double corner, double pitch, int from, int count) {
    std::vector<double> w(count); double sum = 0; for (int i = 0; i < count; i++) { const double x = corner - .5 * (from + i + .5); sum += w[i] = below(x + pitch) - below(x); }
    for (double &x : w) x /= sum; return w;
}
// Integral of a power of a pixel's shape, seen through a blur, over the film.
double shape(double pitch, double blur, int power) {
    const double step = blur / 8, end = pitch + 6 * blur; double sum = 0; for (double x = -6 * blur + step / 2; x < end; x += step) { const double a = (below(x / blur) - below((x - pitch) / blur)) / pitch; sum += std::pow(a, power); }
    return sum * step * sum * step;
}
// Crystals of one size: what one of them does, and how fast it is.
struct Kind { double perUm2, catches, once[3], third, fourth; std::vector<float> twice[3]; };    // twice: K by distance, own channel with each channel
}

Statistics::Statistics(const Profile &film, float pitch) : levelsOf((film.silver ? 1 : 3) * levels) {
    const auto spread = bell(sizes), speed = bell(speeds);
    std::vector<int> squares, place((reach + 1) * (reach + 1));                         // the distances between samples, each once
    for (int y = 0; y <= reach; y++) for (int x = 0; x <= reach; x++) squares.push_back(x * x + y * y);
    std::sort(squares.begin(), squares.end()); squares.erase(std::unique(squares.begin(), squares.end()), squares.end());
    for (int y = 0; y <= reach; y++) for (int x = 0; x <= reach; x++) place[y * (reach + 1) + x] = (int)(std::lower_bound(squares.begin(), squares.end(), x * x + y * y) - squares.begin());

    std::vector<Kind> kinds(film.layers.size() * sizes);
    eachRow((int)kinds.size(), [&](int i, int) {
        const Layer &l = film.layers[i / sizes]; const Node z = spread[i % sizes]; Kind &k = kinds[i];
        const double r = l.radius * std::exp(l.sizeSpread * (z.at - .5 * l.sizeSpread)), variance = 1.21 * r * r + l.cloud * l.cloud, peak = l.mass * r * r * l.thickness / (turn * variance);
        k.perUm2 = l.perSquareUm * z.share; k.catches = l.gain * r * r; double sum[3][terms + 1];      // 1 - exp(-a bell) = sum of sum[n] bell^n
        for (int c = 0; c < 3; c++) {
            const double a = tenth * peak * (film.silver ? 1 : stain[c][l.channel]); double term = -1; k.once[c] = 0;
            for (int n = 1; n <= terms; n++) sum[c][n] = term *= -a / n, k.once[c] += term * turn * variance / n;
        }
        k.third = std::pow(k.once[l.channel], 3) * shape(pitch, std::sqrt(1 + variance), 3); k.fourth = std::pow(k.once[l.channel], 4) * shape(pitch, std::sqrt(1 + variance), 4);
        std::vector<double> both(squares.size() * terms * terms);                       // the integral of bell^n x bell^m, that far apart
        for (size_t d = 0; d < squares.size(); d++) for (int n = 1; n <= terms; n++) for (int m = n; m <= terms; m++) {
            const double v = turn * variance / (n + m) * std::exp(-.125 * squares[d] / variance * n * m / (n + m)); both[(d * terms + n - 1) * terms + m - 1] = both[(d * terms + m - 1) * terms + n - 1] = v;
        }
        for (int c = 0; c < (film.silver ? 1 : 3); c++) for (size_t d = 0; d < squares.size(); d++) {
            double v = 0; for (int n = 1; n <= terms; n++) for (int m = 1; m <= terms; m++) v += sum[l.channel][n] * sum[c][m] * both[(d * terms + n - 1) * terms + m - 1]; k.twice[c].push_back((float)v);
        }
    });

    // How often two samples of one pixel, and of neighbours, lie so far apart.
    const int from = -8, count = (int)std::ceil(2 * pitch) + 16; const auto here = weights(0, pitch, from, count), next = weights(pitch, pitch, from, count + (int)std::ceil(2 * pitch));
    double same[2 * reach + 1], beside[2 * reach + 1];
    for (int d = -reach; d <= reach; d++) { double s = 0, b = 0; for (int i = 0; i < count; i++) { if (i + d >= 0 && i + d < count) s += here[i] * here[i + d]; if (i + d >= 0 && i + d < (int)next.size()) b += here[i] * next[i + d]; } same[d + reach] = s; beside[d + reach] = b; }
    std::vector<double> pixel(squares.size()), neighbour(squares.size());
    for (int y = -reach; y <= reach; y++) for (int x = -reach; x <= reach; x++) { const int d = place[std::abs(y) * (reach + 1) + std::abs(x)]; pixel[d] += same[y + reach] * same[x + reach]; neighbour[d] += same[y + reach] * beside[x + reach]; }

    eachRow((int)levelsOf.size(), [&](int i, int) {
        const int record = i / levels; const double light = std::exp2(darkest + (double)(i % levels) / perStop); double mean[3] = {}, third = 0, fourth = 0; std::vector<double> together[3]; for (auto &t : together) t.resize(squares.size());
        for (size_t j = 0; j < kinds.size(); j++) {
            const Layer &l = film.layers[j / sizes]; if (l.channel != record) continue; const Kind &k = kinds[j];
            double chance = 0; for (const Node &z : speed) { const double x = light * k.catches * std::exp(l.speedSpread * z.at); chance += z.share * (x < .02 ? x * x * x * x / 24 * (1 - .8 * x) : 1 - std::exp(-x) * (1 + x * (1 + x * (.5 + x / 6)))); }      // four photons or more
            const double hit = l.fog + (1 - l.fog) * chance, developed = k.perUm2 * (film.reversal ? 1 - hit : hit); third += developed * k.third; fourth += developed * k.fourth;
            for (int c = 0; c < (film.silver ? 1 : 3); c++) { mean[c] += developed * k.once[c]; for (size_t d = 0; d < squares.size(); d++) together[c][d] += developed * k.twice[c][d]; }
        }
        double strength[3] = {}, along = 0;
        for (int c = 0; c < (film.silver ? 1 : 3); c++) for (size_t d = 0; d < squares.size(); d++) { const double v = std::expm1(together[c][d]); strength[c] += pixel[d] * v; if (c == record) along += neighbour[d] * v; }
        const double own = strength[record], sigma = std::sqrt(std::log1p(own) + third + 11. / 12 * fourth); Level &out = levelsOf[i];      // of -log(light), where a crystal's s counts as s + s^2/2 + s^3/3
        for (int c = 0; c < 3; c++) { const int from = film.silver ? 0 : c; out.mean[c] = (float)(mean[from] / tenth); out.grain[c] = (float)(sigma * strength[from] / own / tenth); }
        out.skew = (float)((third + 1.5 * fourth) / (sigma * sigma * sigma));
        // Weights side, middle, side whose squares add up to 1 and that make neighbours agree as much as the crystals do.
        out.side = (float)(std::sin(.5 * std::asin(std::clamp(M_SQRT2 * along / own, 0., 1.))) * M_SQRT1_2);
    });

    // Light reaches the scan through the crystals' clouds and the scanner's blur, and between pixel centres it is mixed: four places a side,
    // each for a quarter of what a pixel sees.
    double cloud = 0, dye = 0; for (const Layer &l : film.layers) { const double r2 = l.radius * l.radius, m = l.perSquareUm * l.mass * l.thickness * r2; cloud += m * (1.21 * r2 + l.cloud * l.cloud); dye += m; }
    const double blur = std::sqrt(1 + cloud / dye) / pitch;
    for (int i = 0; i < 4; i++) {
        double low = -4 * blur - 1, high = 4 * blur + 1; auto share = [&](double x) { double s = 0; for (int j = 0; j < 64; j++) s += below((x - (j + .5) / 64 + .5) / blur); return s / 64; };
        for (int k = 0; k < 40; k++) { const double m = (low + high) / 2; (share(m) < (i + .5) / 4 ? low : high) = m; } points[i] = (float)std::clamp(low, -1., 1.);
    }
    // No light falls beyond the picture, so clouds are missing at its rim: g of them at x um from it, as the scanner sees the outermost pixel.
    const double soft = std::sqrt(cloud / dye); double once = 0, twice = 0;
    for (double x = -8, step = .05; x < pitch + 8; x += step) { const double seen = (below(x) - below(x - pitch)) / pitch * step, g = below(-x / soft); once += seen * g; twice += seen * g * g; }
    rim = film.reversal ? 0 : (float)(once * once / twice); thinned = (float)(twice / once);
}

namespace {
struct Four { uint32_t v[4]; };
Four pcg4d(uint32_t x, uint32_t y, uint32_t z, uint32_t w) {                            // Jarzynski and Olano, Hash Functions for GPU Rendering, 2020
    auto step = [](uint32_t v) { return v * 1664525u + 1013904223u; }; x = step(x); y = step(y); z = step(z); w = step(w);
    auto round = [&] { x += y * w; y += z * x; z += x * y; w += y * z; }; round(); x ^= x >> 16; y ^= y >> 16; z ^= z >> 16; w ^= w >> 16; round(); return {{x, y, z, w}};
}
}

// The same steps as shaders/statistics.comp, which has the comments.
void statisticsTile(const Field &light, const Profile &film, const Statistics &s, uint32_t seed, const Tile &t, Rgb *out, size_t stride) {
    const int records = film.silver ? 1 : 3, wide = t.w + 2; std::vector<std::array<float, 3>> dice((size_t)wide * (t.h + 2));
    for (int y = 0; y < t.h + 2; y++) for (int x = 0; x < wide; x++) {
        const Four r = pcg4d(t.x + x - 1, t.y + y - 1, seed, 0x6772616e); auto unit = [&](int i) { return ((float)(r.v[i] >> 8) + .5f) * 0x1p-24f; };
        const float a = std::sqrt(-2 * std::log(unit(0))), b = 6.2831853f * unit(1), c = std::sqrt(-2 * std::log(unit(2))), d = 6.2831853f * unit(3); dice[(size_t)y * wide + x] = {a * std::cos(b), a * std::sin(b), c * std::cos(d)};
    }
    auto level = [&](int record, float light, float &part) {
        const float at = std::clamp((std::log2(std::max(light, 1e-20f)) - Statistics::darkest) * Statistics::perStop, 0.f, (float)(Statistics::levels - 1)); const int i = std::min((int)at, Statistics::levels - 2);
        part = at - (float)i; return &s.levelsOf[record * Statistics::levels + i];
    };
    auto mix = [](float a, float b, float part) { return a + (b - a) * part; };
    for (int y = 0; y < t.h; y++) for (int x = 0; x < t.w; x++) {
        const int px = t.x + x, py = t.y + y; const Rgb *near[3][3];
        for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) near[j][i] = &light.px[(size_t)std::clamp(py + j - 1, 0, light.h - 1) * light.w + std::clamp(px + i - 1, 0, light.w - 1)];
        float through[3] = {}, middle[3] = {}, part;
        for (float v : s.points) for (float u : s.points) {
            const int i = u > 0 ? 2 : 0, j = v > 0 ? 2 : 0; float density[3] = {};
            for (int k = 0; k < records; k++) {
                auto at = [&](int j, int i) { return (&near[j][i]->r)[k]; }; const float e = mix(mix(at(1, 1), at(1, i), std::abs(u)), mix(at(j, 1), at(j, i), std::abs(u)), std::abs(v)); middle[k] += e / 16;
                const auto *l = level(k, e, part); for (int c = 0; c < 3; c++) density[c] += mix(l[0].mean[c], l[1].mean[c], part);
            }
            for (int c = 0; c < 3; c++) through[c] += std::exp(-2.30258509f * density[c]) / 16;
        }
        for (int sides = (px == 0 || px == light.w - 1) + (py == 0 || py == light.h - 1); sides > 0; sides--) for (float &v : through) v = mix(v, std::pow(v, 1 - s.thinned), s.rim);
        float d[3], lift[3] = {}, noise[3] = {};
        for (int c = 0; c < 3; c++) d[c] = -.434294482f * std::log(through[c]);
        for (int k = 0; k < records; k++) {
            const auto *l = level(k, middle[k], part); const float side = mix(l[0].side, l[1].side, part), skew = std::max(mix(l[0].skew, l[1].skew, part), .02f), g[3] = {side, std::sqrt(1 - 2 * side * side), side};
            float n = 0; for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) n += g[j] * g[i] * dice[(size_t)(y + j) * wide + x + i][k];
            const float shape = 4 / (skew * skew), more = shape < .3f ? shape + 1 : shape, root = std::max(0.f, 1 - 1 / (9 * more) + n / (3 * std::sqrt(more))); n = more * root * root * root;
            if (shape < .3f) n *= std::exp(std::log(((float)(pcg4d(px, py, seed, 0x73706563).v[k] >> 8) + .5f) * 0x1p-24f) / shape);
            n = (n - shape) / std::sqrt(shape);
            for (int c = 0; c < 3; c++) { const float a = mix(l[0].grain[c], l[1].grain[c], part); noise[c] += a * n; lift[c] += a * a * (1.15129255f - .88365f * a * skew); }
        }
        for (int c = 0; c < 3; c++) d[c] += lift[c] + noise[c];
        out[(size_t)y * stride + x] = {d[0], d[1], d[2]};
    }
}
}
