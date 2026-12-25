// Light that goes through the emulsion of a film, comes back from behind and exposes it again (docs/silver.md; with an
// anti-halation layer, docs/gold.md). Each round: the emulsion lets light into the clear base at every angle; the back
// surface reflects a few percent of the steep light and, past the critical angle, all of it; the pressure plate
// returns a little of what got out. Light at angle a to the normal lands 2 x thickness x tan(a) away. So there is a
// core, a ring that begins at the critical angle, and a skirt; what the emulsion scatters back down goes round again.
#include <algorithm>
#include <cmath>
#include <utility>
#include "film/gold.h"

namespace gold {
namespace {
constexpr double pi = 3.14159265358979323846;
constexpr double cell = 20;  // um, grid of the returned light: the ring is a dozen cells wide
constexpr int rounds = 3;    // through the base; a fourth would carry 0.1% of the light

// Share of the light at cos(angle) c that the back of the film sends up again.
double back(const Glow& g, double c) {
    const double s2 = (1 - c * c) * g.index * g.index;
    if (s2 >= 1) return 1;
    const double out = std::sqrt(1 - s2);
    const double s = (g.index * c - out) / (g.index * c + out), p = (c - g.index * out) / (c + g.index * out);
    const double fresnel = (s * s + p * p) / 2;
    return fresnel + (1 - fresnel) * (1 - fresnel) * g.plate / (1 - g.plate * fresnel);
}
// Light entering the base per steradian: diffuse (cosine law), and a cone of about 15 degrees that was hardly scattered.
double entering(const Glow& g, double c) { return (1 - g.narrow) * c / pi + g.narrow * 21 / (2 * pi) * std::pow(c, 20); }
// Share left by the anti-halation layer, down and up, and by what slants through the emulsion below `layer`. Both are
// gelatin, where light runs a little steeper than in the base.
double passed(const Glow& g, double c, int layer) {
    constexpr double gelatin = 1.54;
    const double bent = g.index / gelatin, up = 1 - (1 - c * c) * bent * bent;
    if (up <= 0) return 0;  // no light from gelatin runs that flat in a denser base
    const double slant = 1 / std::sqrt(up), density = 2 * g.undercoat[layer] * slant + g.above[layer] * (slant - 1);
    return density > 0 ? std::pow(10., -density) : 1;
}
// Share of the light that comes back per steradian of angles whose cosine is c.
double comes(const Glow& g, double c, int layer) {
    return entering(g, c) * back(g, c) * std::pow(10., -2 * g.absorption / c) * passed(g, c, layer);
}
// How far a kernel is drawn: until 1% of the light is left, which is given to the rest. An anti-halation layer takes most
// from the light that slants most, so with one that is sooner than glowReach.
double farthest(const Glow& g, int layer) {
    if (!(g.undercoat[layer] > 0)) return glowReach;
    constexpr int n = 4000;
    const double enough = .01 * returned(g, layer) * n / (2 * pi);
    double sum = 0, c = 0;
    for (int i = 0; i < n && sum < enough; ++i) sum += comes(g, c = (i + .5) / n, layer);
    return std::min(glowReach, 2 * g.thickness * std::sqrt(1 / (c * c) - 1));
}

// The kernel over a grid of `size` um cells as a sum of separable ones: K(i, j) = sum of value * v[|i|] * v[|j|].
// It is symmetric, so its eigenvectors are the best such sum, and it is even, so half of each will do.
struct Separable { int reach = 0; std::vector<float> value; std::vector<std::vector<float>> v; };

Separable separate(const Glow& g, double size, int layer) {
    const int reach = std::max(1, int(farthest(g, layer) / size)), n = reach + 1, sub = std::max(4, int(std::ceil(size / 5)));
    std::vector<double> a(size_t(n) * n), q(a);
#pragma omp parallel for schedule(dynamic)
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            double k = 0;
            for (int y = 0; y < sub; ++y)
                for (int x = 0; x < sub; ++x)
                    k += glowKernel(g, size * std::hypot(i + (x + .5) / sub - .5, j + (y + .5) / sub - .5), layer);
            const double twins = (i ? 2 : 1) * (j ? 2 : 1);
            q[size_t(j) * n + i] = k * twins;
            a[size_t(j) * n + i] = k * std::sqrt(twins);  // a cell and its mirror image as one, still symmetric
        }
    double sum = 0;
    for (double& v : q) sum += std::exchange(v, 0.);  // in order: threads would change its last bit from run to run
    for (double& v : a) v /= sum;
    for (int i = 0; i < n; ++i) q[size_t(i) * n + i] = 1;
    // Jacobi rotations.
    for (int sweep = 0; sweep < 12; ++sweep)
        for (int i = 0; i < n; ++i)
            for (int j = i + 1; j < n; ++j) {
                const double off = a[size_t(i) * n + j];
                if (std::fabs(off) < 1e-14) continue;
                const double t0 = (a[size_t(j) * n + j] - a[size_t(i) * n + i]) / (2 * off);
                const double t = (t0 < 0 ? -1 : 1) / (std::fabs(t0) + std::sqrt(t0 * t0 + 1)), c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < n; ++k) {
                    double &x = a[size_t(k) * n + i], &y = a[size_t(k) * n + j];
                    const double u = x;
                    x = c * u - s * y, y = s * u + c * y;
                }
                for (int k = 0; k < n; ++k) {
                    double &x = a[size_t(i) * n + k], &y = a[size_t(j) * n + k], &u = q[size_t(i) * n + k], &v = q[size_t(j) * n + k];
                    const double x0 = x, u0 = u;
                    x = c * x0 - s * y, y = s * x0 + c * y;
                    u = c * u0 - s * v, v = s * u0 + c * v;
                }
            }
    std::vector<int> order(n);
    for (int i = 0; i < n; ++i) order[i] = i;
    const auto value = [&](int i) { return a[size_t(i) * n + i]; };
    std::sort(order.begin(), order.end(), [&](int x, int y) { return std::fabs(value(x)) > std::fabs(value(y)); });
    Separable out;
    out.reach = reach;
    double total = 0;
    for (int i : order) {
        if (std::fabs(value(i)) < .002 * std::fabs(value(order[0]))) break;
        std::vector<float> v(n);
        double reads = 0;
        for (int k = 0; k < n; ++k) {
            const double e = q[size_t(i) * n + k];
            v[k] = float(k ? e * std::sqrt(.5) : e);
            reads += k ? 2 * v[k] : v[k];
        }
        out.value.push_back(float(value(i)));
        out.v.push_back(std::move(v));
        total += value(i) * reads * reads;
    }
    for (float& v : out.value) v = float(v / total);  // to the last bit, all of the light
    return out;
}

int mirrored(int i, int n) {
    const int m = ((i % (2 * n)) + 2 * n) % (2 * n);
    return m < n ? m : 2 * n - 1 - m;
}

// One plane, w x h, spread by the kernel. Beyond its edges the picture goes on as its mirror image.
std::vector<float> spread(const std::vector<float>& in, int w, int h, const Separable& k) {
    std::vector<float> out(in.size()), half(in.size());
    const int r = k.reach;
    for (size_t t = 0; t < k.value.size(); ++t) {
        const std::vector<float>& v = k.v[t];
#pragma omp parallel
        {
            std::vector<float> line(size_t(w) + 2 * r);
#pragma omp for schedule(static)
            for (int y = 0; y < h; ++y) {
                for (int x = -r; x < w + r; ++x) line[size_t(x + r)] = in[size_t(y) * w + mirrored(x, w)];
                float* to = &half[size_t(y) * w];
                const float* mid = &line[size_t(r)];
                for (int x = 0; x < w; ++x) to[x] = v[0] * mid[x];
                for (int d = 1; d <= r; ++d) {
                    const float *left = mid - d, *right = mid + d, part = v[size_t(d)];
                    for (int x = 0; x < w; ++x) to[x] += part * (left[x] + right[x]);
                }
            }
            constexpr int strip = 512;  // columns at a time: the rows they read then fit the processor's cache
#pragma omp for schedule(static) collapse(2)
            for (int x0 = 0; x0 < w; x0 += strip)
                for (int y = 0; y < h; ++y) {
                    const int n = std::min(strip, w - x0);
                    float sum[strip];
                    const float* mid = &half[size_t(y) * w + x0];
                    for (int x = 0; x < n; ++x) sum[x] = v[0] * mid[x];
                    for (int d = 1; d <= r; ++d) {
                        const float *up = &half[size_t(mirrored(y - d, h)) * w + x0], *down = &half[size_t(mirrored(y + d, h)) * w + x0], part = v[size_t(d)];
                        for (int x = 0; x < n; ++x) sum[x] += part * (up[x] + down[x]);
                    }
                    for (int x = 0; x < n; ++x) out[size_t(y) * w + x0 + x] += k.value[t] * sum[x];
                }
        }
    }
    for (float& v : out) v = std::max(v, 0.f);  // the sum of separable parts strays below 0 by 1e-4 of its peak
    return out;
}

struct Way { Mat3 matrix; double part[3][rounds], all[3]; };  // RGB to the light on its first way back; each round's share
Way way(const Stock& film, double kelvin) {
    Way w{};
    const auto ill = illuminant(kelvin > 0 ? kelvin : film.unknown);
    for (int k = 0; k < 3; ++k) {
        const double once = returned(film.glow, k);
        for (int c = 0; c < 3; ++c) {
            double sum = 0;
            for (int i = 0; i < bands; ++i) sum += film.basis[i][c] * ill[i] * film.glow.weight[i][k];
            w.matrix[c][k] = float(sum);
        }
        double left = once;
        for (int r = 0; r < rounds; ++r, left *= once * film.glow.again[k]) w.all[k] += w.part[k][r] = left;
    }
    return w;
}

// Weight of the pixel `d` away in a Gaussian of `sigma` pixels, before they are made to add up to 1. Samples of a narrow
// one would blur too little. Its counterpart on a grid, exp(-sigma^2) I_d(sigma^2), is as wide as it should be.
double weight(int d, double sigma) {
    const double t = sigma * sigma / 2;
    if (sigma > 2) return std::exp(-d * d / (4 * t));
    double term = 1, sum = 0;
    for (int k = 1; k <= d; ++k) term *= t / k;
    for (int k = 0; k < 30; ++k) sum += term, term *= t * t / ((k + 1) * (k + 1 + d));
    return sum;
}

// Gaussian along columns, then rows, one sigma per channel; both in place, a strip of columns at a time.
void scatter(std::vector<float>& rgb, int w, int h, const double sigma[3]) {
    int r = 0;
    for (int k = 0; k < 3; ++k) r = std::max(r, int(std::ceil(3 * sigma[k])));
    std::vector<float> taps(size_t(r + 1) * 3);
    for (int k = 0; k < 3; ++k) {
        double sum = 0;
        for (int d = -r; d <= r; ++d) sum += weight(std::abs(d), sigma[k]);
        for (int d = 0; d <= r; ++d) taps[size_t(d) * 3 + k] = float(weight(d, sigma[k]) / sum);
    }
    constexpr int strip = 16;
#pragma omp parallel if (size_t(w) * h > few)
    {
        std::vector<float> from(size_t(h + 2 * r) * strip * 3), row(size_t(w + 2 * r) * 3);
#pragma omp for schedule(static)
        for (int x0 = 0; x0 < w; x0 += strip) {
            const int n = std::min(strip, w - x0) * 3;
            for (int y = -r; y < h + r; ++y) std::copy_n(&rgb[(size_t(mirrored(y, h)) * w + x0) * 3], n, &from[size_t(y + r) * strip * 3]);
            for (int y = 0; y < h; ++y) {
                float sum[strip * 3];
                const float* mid = &from[size_t(y + r) * strip * 3];
                for (int i = 0; i < n; ++i) sum[i] = taps[size_t(i % 3)] * mid[i];
                for (int d = 1; d <= r; ++d) {
                    const float *up = mid - size_t(d) * strip * 3, *down = mid + size_t(d) * strip * 3, *t = &taps[size_t(d) * 3];
                    for (int i = 0; i < n; i += 3)
                        for (int k = 0; k < 3; ++k) sum[i + k] += t[k] * (up[i + k] + down[i + k]);
                }
                std::copy_n(sum, n, &rgb[(size_t(y) * w + x0) * 3]);
            }
        }
#pragma omp for schedule(static)
        for (int y = 0; y < h; ++y) {
            float* to = &rgb[size_t(y) * w * 3];
            for (int x = -r; x < w + r; ++x) std::copy_n(&to[size_t(mirrored(x, w)) * 3], 3, &row[size_t(x + r) * 3]);
            const float* mid = &row[size_t(r) * 3];
            for (int i = 0; i < w * 3; ++i) to[i] = taps[size_t(i % 3)] * mid[i];
            for (int d = 1; d <= r; ++d) {
                const float *left = mid - d * 3, *right = mid + d * 3, *t = &taps[size_t(d) * 3];
                for (int i = 0; i < w * 3; i += 3)
                    for (int k = 0; k < 3; ++k) to[i + k] += t[k] * (left[i + k] + right[i + k]);
            }
        }
    }
}
// Share of what lamp() adds that is believed, for a film that says how much light lamps may bring (Glow::lampLight).
double believed(const float* rgb, int w, int h, float top, double most) {
    std::vector<double> rows(static_cast<size_t>(h));
#pragma omp parallel for schedule(static)
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            const float* p = &rgb[(size_t(j) * w + i) * 3];
            rows[size_t(j)] += (lamp(p, top) - 1) * (p[0] + p[1] + p[2]) / 3;
        }
    double sum = 0;  // row by row, so that threads do not change its last bit
    for (double r : rows) sum += r;
    return std::min(1., most * w * h / std::max(sum, 1e-9));
}
// Pixels per cell with an anti-halation layer: the ring's edge is most of what is left then, so cells are as small as a
// second or so of work allows, down to 4 um. That is 4 um on Super 8 and 12 to 18 on 35 mm.
int fineStep(int w, int h, double pitch) {
    constexpr double work = 1.4e9;  // cells times how many a kernel reaches
    return std::max({1, int(std::lround(4 / pitch)), int(std::ceil(std::cbrt(double(w) * h * glowReach / (pitch * work))))});
}
int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
// The spread inside the emulsion is made of two Gaussians: their share of the light, and how much of the tail each has.
// Together they are within .7% of contrast of the law in gold.h.
struct Part { double share, tail; };
constexpr Part parts[2] = {{.4612, .4068}, {.5388, 3.0482}};
double sigma(const Glow& g, int layer, const Part& p) { return std::hypot(g.scatter[layer], std::sqrt(p.tail) * g.tail[layer]); }
}  // namespace

double glowKernel(const Glow& g, double r, int layer) {
    const double straight = 2 * g.thickness, path = std::sqrt(straight * straight + r * r), c = straight / path;
    return entering(g, c) * back(g, c) * c / (path * path) * std::pow(10., -g.absorption * path / g.thickness) * passed(g, c, layer);
}

double returned(const Glow& g, int layer) {
    double sum = 0;
    constexpr int n = 4000;
    for (int i = 0; i < n; ++i) {
        sum += comes(g, (i + .5) / n, layer) * 2 * pi / n;
    }
    return sum;
}

float lamp(const float* rgb, float top) {
    // A bare lamp is 5 to 15 stops brighter than what it lights, but a sensor stops at `top` and a JPEG folds what is
    // above white into its last few values. An estimate: 6.5 stops over grey. All three channels must be near the end:
    // a yellow wall ends one or two.
    constexpr float bare = 16, knee = .8f;
    if (!(top > 0 && top < bare)) return 1;
    const float t = std::clamp(((rgb[0] + rgb[1] + rgb[2]) / 3 / top - knee) / (1 - knee), 0.f, 1.f);
    return 1 + (bare / top - 1) * t * t * t;
}

Veil veil(const float* rgb, int w, int h, const Stock& film, double kelvin, double pitch, int x, int y, double white) {
    const Way way = gold::way(film, kelvin);
    const bool coated = film.glow.lampLight > 0;
    Veil v;
    v.step = coated ? fineStep(w, h, pitch) : std::max(1, int(std::lround(cell / pitch)));
    v.cx = floorDiv(x, v.step), v.cy = floorDiv(y, v.step);
    v.width = floorDiv(x + w - 1, v.step) - v.cx + 1, v.height = floorDiv(y + h - 1, v.step) - v.cy + 1;
    float top = std::max(float(white), 0.f);
    if (!(white > 0)) {
#pragma omp parallel for reduction(max : top)
        for (size_t p = 0; p < size_t(w) * h; ++p) top = std::max(top, (rgb[p * 3] + rgb[p * 3 + 1] + rgb[p * 3 + 2]) / 3);
        if (!(top > .99f)) top = 0;
    }
    v.top = top;
    const size_t n = size_t(v.width) * v.height;
    const float share = coated ? float(believed(rgb, w, h, top, film.glow.lampLight)) : 1;
    std::vector<float> plane[3];
    for (auto& p : plane) p.resize(n);
#pragma omp parallel for schedule(static)
    for (int j = 0; j < v.height; ++j)
        for (int i = 0; i < v.width; ++i) {
            const int x0 = std::max((v.cx + i) * v.step - x, 0), x1 = std::min((v.cx + i + 1) * v.step - x, w);
            const int y0 = std::max((v.cy + j) * v.step - y, 0), y1 = std::min((v.cy + j + 1) * v.step - y, h);
            double sum[3] = {};
            for (int b = y0; b < y1; ++b)
                for (int a = x0; a < x1; ++a) {
                    const float* p = &rgb[(size_t(b) * w + a) * 3];
                    const float whole = lamp(p, top), gain = share < 1 ? 1 + share * (whole - 1) : whole;
                    for (int c = 0; c < 3; ++c) sum[c] += gain * p[c];
                }
            const double count = double(x1 - x0) * (y1 - y0);
            for (int k = 0; k < 3; ++k)
                plane[k][size_t(j) * v.width + i] =
                    float(std::max(0., sum[0] * way.matrix[0][k] + sum[1] * way.matrix[1][k] + sum[2] * way.matrix[2][k]) / count);
        }
    v.light.assign(n * 3, 0);
    for (int k = 0; k < 3; ++k) {
        // Hardly any blue gets through and back: it is left where it is (docs/silver.md).
        const bool faint = way.all[k] * (way.matrix[0][k] + way.matrix[1][k] + way.matrix[2][k]) < (coated ? 1e-5 : 2e-3);
        Separable kernel;
        if (!faint) kernel = separate(film.glow, v.step * pitch, k);
        for (int r = 0; r < rounds && way.part[k][r] > 0; ++r) {
            if (!faint) plane[k] = spread(plane[k], v.width, v.height, kernel);
            for (size_t i = 0; i < n; ++i) v.light[i * 3 + k] += float(way.part[k][r]) * plane[k][i];
        }
        plane[k] = {};
    }
    return v;
}

int scatterReach(const Stock& film, double pitch) {
    double most = 0;
    for (int k = 0; k < 3; ++k) most = std::max(most, sigma(film.glow, k, parts[1]));
    return int(std::ceil(3 * most / pitch));
}

void exposeGlowing(std::vector<float>& rgb, int w, int h, const Stock& film, double kelvin, float scale, double strength,
                   double pitch, const Veil& back, int x, int y) {
    const Way way = gold::way(film, kelvin);
    const Mat3 all = projection(kelvin, film);
    Mat3 stays;  // what is left at once when the light that comes back lands elsewhere
    for (int c = 0; c < 3; ++c)
        for (int k = 0; k < 3; ++k) stays[c][k] = float(all[c][k] - strength * way.all[k] * way.matrix[c][k]);
    const float top = strength > 0 && !(film.glow.lampLight > 0) ? back.top : 0;
#pragma omp parallel for schedule(static) if (size_t(w) * h > few)
    for (size_t p = 0; p < size_t(w) * h; ++p) {
        float* v = &rgb[p * 3];
        const float gain = scale * lamp(v, top);
        const Vec3 l = {v[0], v[1], v[2]};
        for (int k = 0; k < 3; ++k) v[k] = std::max(0.f, l[0] * stays[0][k] + l[1] * stays[1][k] + l[2] * stays[2][k]) * gain;
    }
    if (!(strength > 0)) return;
    double near[3], far[3];
    for (int k = 0; k < 3; ++k) near[k] = std::max(sigma(film.glow, k, parts[0]) / pitch, .05), far[k] = std::max(sigma(film.glow, k, parts[1]) / pitch, .05);
    if (std::max({far[0], far[1], far[2]}) > .3) {
        std::vector<float> wide = rgb;
        scatter(wide, w, h, far);
        if (std::max({near[0], near[1], near[2]}) > .3) scatter(rgb, w, h, near);
#pragma omp parallel for schedule(static) if (size_t(w) * h > few)
        for (size_t i = 0; i < rgb.size(); ++i) rgb[i] = float(parts[0].share) * rgb[i] + float(parts[1].share) * wide[i];
    }
#pragma omp parallel for schedule(static) if (size_t(w) * h > few)
    for (int j = 0; j < h; ++j) {
        const float v = std::clamp((y + j + .5f) / back.step - .5f - back.cy, 0.f, back.height - 1.f);
        const int j0 = std::min(int(v), std::max(back.height - 2, 0)), j1 = std::min(j0 + 1, back.height - 1);
        for (int i = 0; i < w; ++i) {
            const float u = std::clamp((x + i + .5f) / back.step - .5f - back.cx, 0.f, back.width - 1.f);
            const int i0 = std::min(int(u), std::max(back.width - 2, 0)), i1 = std::min(i0 + 1, back.width - 1);
            const float *a = &back.light[(size_t(j0) * back.width + i0) * 3], *b = &back.light[(size_t(j0) * back.width + i1) * 3];
            const float *c = &back.light[(size_t(j1) * back.width + i0) * 3], *d = &back.light[(size_t(j1) * back.width + i1) * 3];
            const float fx = u - i0, fy = v - j0;
            float* to = &rgb[(size_t(j) * w + i) * 3];
            for (int k = 0; k < 3; ++k) {
                const float top = a[k] + (b[k] - a[k]) * fx, low = c[k] + (d[k] - c[k]) * fx;
                to[k] += scale * float(strength) * (top + (low - top) * fy);
            }
        }
    }
}

}  // namespace gold
