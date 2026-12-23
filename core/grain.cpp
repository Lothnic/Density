#include "grain.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <vector>
#include "film.h"
#include "gpu.h"
#ifdef WITH_VULKAN
#include "grain_comp.h"
#endif

static uint32_t scramble(uint32_t a) {  // MurmurHash3 finalizer, as pixel.inc
    a ^= a >> 16; a *= 0x85ebca6bu; a ^= a >> 13; a *= 0xc2b2ae35u; return a ^ (a >> 16);
}

float grainCell(uint32_t seed, int layer, int cx, int cy) {
    uint32_t key = scramble(seed ^ scramble(uint32_t(layer) + 0x6a09e667u));
    key = scramble(key ^ uint32_t(cx));
    key = scramble(key ^ uint32_t(cy));
    double u1 = ((key >> 8) + .5) / 16777216., u2 = (scramble(key ^ 0x9e3779b9u) >> 8) / 16777216.;
    return float(std::sqrt(-2 * std::log(u1)) * std::cos(6.283185307179586 * u2));  // Box-Muller
}

// 1.0: NumPy generator seeded 3481 + frame + Seed.
static uint32_t grainSeed(const Settings& s, const FrameInfo& f) { return f.seed + uint32_t(f.frame) + uint32_t(s.integer("Seed")); }

// PIL BILINEAR upscale of a cells-wide grid to `size` pixels: source position (X+.5)*cells/size-.5,
// clamped at the edges (PIL's renormalised triangle taps give the same).
struct Tap { int a, b; float w; };
static Tap tap(int X, int cells, int size) {
    double t = (X + .5) * cells / size - .5;
    if (t <= 0) return {0, 0, 0.f};
    if (t >= cells - 1) return {cells - 1, cells - 1, 0.f};
    int a = int(t);
    return {a, a + 1, float(t - a)};
}

// Everything classicGrain derives from the grade and the frame before touching pixels; the Vulkan path
// (GrainStage::gpu) uses the same plan.
struct GrainPlan {
    std::vector<Tap> tx, ty;
    float c, amount;
    double gs, gm, gh2;
};
static GrainPlan grainPlan(const Settings& s, const FrameInfo& f, int width, int height) {
    const int W = f.fullWidth ? f.fullWidth : width, H = f.fullHeight ? f.fullHeight : height;
    const double longSide = std::max(W, H), ref = f.span ? f.span : longSide;
    const int gauge = s.integer("Gauge");
    if (gauge < 0 || gauge >= int(std::size(gates))) throw std::invalid_argument("Gauge out of range");
    const double gate = gates[gauge];
    const double iso = s.number("Grain ISO") ? 50 * s.number("Grain ISO") : s.number("profile.iso", 200);
    const double diffusion = s.number("Dye diffusion") / 100;
    const double control = (1 + diffusion) / (1 + s.number("Crispness") / 100);  // grainctl.step
    const double step = std::max(1., (36 / gate) * s.number("Size") * .00065 * ref * std::pow(iso / 200, .25) * control) *
                        (longSide / ref);
    // Python round(): half to even, as nearbyint in the default rounding mode.
    const int gw = std::max(1, int(std::nearbyint(W / step))), gh = std::max(1, int(std::nearbyint(H / step)));

    GrainPlan q;
    q.tx.resize(width), q.ty.resize(height);
    for (int x = 0; x < width; ++x) q.tx[x] = tap(f.x + x, gw, W);
    for (int y = 0; y < height; ++y) q.ty[y] = tap(f.y + y, gh, H);
    q.c = float(s.number("Chroma") / 100);
    q.gs = s.number("Grain shadows") / 100 - 1, q.gm = s.number("Grain midtones") / 100 - 1,
    q.gh2 = s.number("Grain highlights") / 100 - 1;
    q.amount = float(s.number("Grain") * .0011 * s.number("profile.grain_coeff", 1) * std::sqrt(iso / 200) / (1 + diffusion));
    return q;
}

static bool grainIdle(const Settings& s) { return s.number("Renderer") || !s.number("Grain") || s.number("Physical"); }

Image classicGrain(Image in, const Settings& s, const FrameInfo& f, const GrainCells& cells) {
    if (grainIdle(s)) return in;
    const GrainPlan q = grainPlan(s, f, in.width, in.height);
    const std::vector<Tap>&tx = q.tx, &ty = q.ty;
    // Cell window this region touches; taps are monotonic.
    const int cx0 = tx.front().a, cx1 = tx.back().b, cy0 = ty.front().a, cy1 = ty.back().b;
    const int cw = cx1 - cx0 + 1, ch = cy1 - cy0 + 1;
    const float c = q.c;
    std::vector<float> grid(size_t(4) * cw * ch);
    for (int l = 0; l < 4; ++l) {
        if ((l == 0 && c >= 1) || (l > 0 && c <= 0)) continue;
        for (int j = 0; j < ch; ++j)
            for (int i = 0; i < cw; ++i) grid[(size_t(l) * ch + j) * cw + i] = cells(l, cx0 + i, cy0 + j);
    }
    auto sample = [&](int l, int x, int y) {
        const Tap &u = tx[x], &v = ty[y];
        const float* g = &grid[size_t(l) * ch * cw];
        auto row = [&](int j) { return g[(j - cy0) * cw + u.a - cx0] * (1 - u.w) + g[(j - cy0) * cw + u.b - cx0] * u.w; };
        return row(v.a) * (1 - v.w) + row(v.b) * v.w;
    };

    const double gs = q.gs, gm = q.gm, gh2 = q.gh2;
    const float amount = q.amount;
    Image out = std::move(in);
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            float* p = &out.data[(size_t(y) * out.width + x) * 3];
            const float t = out.luma.empty() ? std::clamp(.2126f * p[0] + .7152f * p[1] + .0722f * p[2], 0.f, 1.f)
                                             : out.luma[size_t(y) * out.width + x];  // 1.0 `y`
            const float tone = float(1 + gs * (1 - t) * (1 - t) + gm * 2 * t * (1 - t) + gh2 * t * t);  // grainctl.tone
            const float shape = (.22f + 3.12f * t * (1 - t)) * tone * amount;
            const float mono = c < 1 ? sample(0, x, y) * (1 - c) : 0.f;
            for (int k = 0; k < 3; ++k) p[k] += (c > 0 ? mono + c * sample(k + 1, x, y) : mono) * shape;
        }
    return out;
}

bool GrainStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const {
    if (grainIdle(s)) return true;
    const GrainPlan q = grainPlan(s, f, g.width(), g.height());
    struct {
        int w, h, ownLuma;
        uint32_t seed;
        float c, amount, gs, gm, gh;
    } push{g.width(), g.height(), s.integer("Output") == 2, grainSeed(s, f), q.c, q.amount,
           float(q.gs), float(q.gm), float(q.gh2)};
    // The darkroom print (PrintStage Output 2) returns a new image without luma, so the CPU stage takes
    // luma from its own input; every other graph path carries tone's luma to here.
    std::vector<float> taps;
    taps.reserve(3 * (q.tx.size() + q.ty.size()));
    for (const auto* v : {&q.tx, &q.ty})
        for (const Tap& t : *v) taps.insert(taps.end(), {float(t.a), float(t.b), t.w});
#ifdef WITH_VULKAN
    g.pass(grain_comp, sizeof grain_comp, push, uint32_t(g.width() + 15) / 16, uint32_t(g.height() + 15) / 16, std::move(taps));
#endif
    return true;
}

Image GrainStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    const uint32_t seed = grainSeed(s, f);
    return classicGrain(std::move(in), s, f, [seed](int l, int x, int y) { return grainCell(seed, l, x, y); });
}

// grain_meter.py ---------------------------------------------------------------------------------

using Plane = std::vector<double>;  // row-major h x w

static double correlation(const Plane& a, const Plane& b) {
    double ma = 0, mb = 0;
    for (size_t i = 0; i < a.size(); ++i) ma += a[i], mb += b[i];
    ma /= a.size(), mb /= b.size();
    double ab = 0, aa = 0, bb = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        double u = a[i] - ma, v = b[i] - mb;
        ab += u * v, aa += u * u, bb += v * v;
    }
    const double n = double(a.size()), denom = std::sqrt(aa / n * (bb / n));
    if (denom < 1e-14) return std::numeric_limits<double>::quiet_NaN();
    return std::clamp(ab / n / denom, -1., 1.);
}

// Columns [x0, x0+cols) and rows [y0, y0+rows) of a w-wide plane.
static Plane window(const Plane& a, int w, int x0, int y0, int cols, int rows) {
    Plane out;
    out.reserve(size_t(cols) * rows);
    for (int y = y0; y < y0 + rows; ++y) out.insert(out.end(), a.begin() + size_t(y) * w + x0, a.begin() + size_t(y) * w + x0 + cols);
    return out;
}

// Orthonormal-ish sampled polynomials 1, v, v^2-mean (grain_meter.residual axis()).
static std::array<std::vector<double>, 3> axis(int n) {
    std::vector<double> v(n), q(n), one(n, 1.);
    for (int i = 0; i < n; ++i) v[i] = i == n - 1 ? 1. : -1 + i * (2. / (n - 1));  // np.linspace
    double mean = 0;
    for (double t : v) mean += t * t;
    mean /= n;
    for (int i = 0; i < n; ++i) q[i] = v[i] * v[i] - mean;
    for (auto* b : {&v, &q}) {
        double norm = 0;
        for (double t : *b) norm += t * t;
        norm = std::sqrt(norm);
        for (double& t : *b) t = t / norm * std::sqrt(double(n));
    }
    return {one, v, q};
}

static int splitStart(int n, int k) {  // np.array_split(n, 4) boundary k
    int base = n / 4, extra = n % 4;
    return k * base + std::min(k, extra);
}

GrainStats measureGrain(const Image& patch) {
    const int w = patch.width, h = patch.height;
    if (std::min(w, h) < 64 || std::max(w, h) > 2048)
        throw std::runtime_error("Choose a patch 64 to 2048 pixels on each side using --crop");
    const auto ys = axis(h), xs = axis(w);
    const size_t n = size_t(w) * h;
    GrainStats stats{};
    std::array<Plane, 3> planes;
    for (int c = 0; c < 3; ++c) {
        const char label = "RGB"[c];
        Plane a(n);
        double mean = 0, clipped = 0;
        for (size_t i = 0; i < n; ++i) {
            a[i] = double(patch.data[i * 3 + c]) * 255;
            mean += a[i];
            clipped += a[i] <= 0 || a[i] >= 255;
        }
        mean /= n, clipped /= n;
        if (clipped > .01) {
            char message[96];
            std::snprintf(message, sizeof message, "%c has %.1f%% clipped pixels. Choose a patch below 1%%", label, clipped * 100);
            throw std::runtime_error(message);
        }
        // Quadratic surface: terms of total degree <= 2, projected one by one as 1.0.
        Plane trend(n, 0.);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3 - i; ++j) {
                double coef = 0;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) coef += ys[i][y] * xs[j][x] * a[size_t(y) * w + x];
                coef /= n;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) trend[size_t(y) * w + x] += ys[i][y] * xs[j][x] * coef;
            }
        const auto [lo, hi] = std::minmax_element(trend.begin(), trend.end());
        const double span = *hi - *lo;
        double rms = 0;
        for (size_t i = 0; i < n; ++i) a[i] -= trend[i], rms += a[i] * a[i];
        rms = std::sqrt(rms / n);
        // Screening for shading and scene structure: spread of 4x4 block means.
        double cells[16], cm = 0, cv = 0;
        for (int by = 0; by < 4; ++by)
            for (int bx = 0; bx < 4; ++bx) {
                const int x0 = splitStart(w, bx), x1 = splitStart(w, bx + 1), y0 = splitStart(h, by), y1 = splitStart(h, by + 1);
                double sum = 0;
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x) sum += a[size_t(y) * w + x];
                cells[by * 4 + bx] = sum / ((x1 - x0) * (y1 - y0));
                cm += cells[by * 4 + bx] / 16;
            }
        for (double v : cells) cv += (v - cm) * (v - cm) / 16;
        if (span > 24 || std::sqrt(cv) > std::max(1.5, .6 * rms))
            throw std::runtime_error(std::string(1, label) + " has excessive shading or structure. Choose a more uniform patch");
        if (rms < 1e-7) rms = 0, std::fill(a.begin(), a.end(), 0.);
        GrainChannel& out = stats.channels[c];
        out.mean = mean, out.rms = rms, out.trendSpan = span, out.clippedFraction = clipped;
        const int lags[] = {1, 2, 4, 8};
        for (int k = 0; k < 4; ++k) {
            const int d = lags[k];
            out.acfX[k] = correlation(window(a, w, 0, 0, w - d, h), window(a, w, d, 0, w - d, h));
            out.acfY[k] = correlation(window(a, w, 0, 0, w, h - d), window(a, w, 0, d, w, h - d));
        }
        planes[c] = std::move(a);
    }
    stats.rg = correlation(planes[0], planes[1]);
    stats.rb = correlation(planes[0], planes[2]);
    stats.gb = correlation(planes[1], planes[2]);
    return stats;
}
