#include "optics.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>
#include "film.h"
#include "gpu.h"
#include "numpyrng.h"
#include "resample.h"

// Types follow NumPy: float32 arrays with Python scalars stay float32; anything touching a
// float64 NumPy scalar (straylight's centre and drift) runs in double and is stored as float32.
using namespace std;

namespace {

// np.linspace(a, b, n, dtype='f'), entries from..from+count.
vector<float> linspace(double a, double b, int n, int from, int count) {
    vector<float> v(count);
    const double step = n > 1 ? (b - a) / (n - 1) : 0;
    for (int i = 0; i < count; ++i) {
        const int k = from + i;
        v[i] = float(n > 1 && k == n - 1 ? b : k * step + a);
    }
    return v;
}

float luma(const float* p) { return p[0] * .2126f + p[1] * .7152f + p[2] * .0722f; }

// Lens and vignette radius: linspace(-1, 1)^2 over rows plus columns, in the full frame.
vector<float> radius(const Image& x, const FrameInfo& f) {
    const int W = f.fullWidth ? f.fullWidth : x.width, H = f.fullHeight ? f.fullHeight : x.height;
    const vector<float> u = linspace(-1, 1, W, f.x, x.width), v = linspace(-1, 1, H, f.y, x.height);
    vector<float> r(size_t(x.width) * x.height);
    for (int j = 0; j < x.height; ++j)
        for (int i = 0; i < x.width; ++i) r[size_t(j) * x.width + i] = v[j] * v[j] + u[i] * u[i];
    return r;
}

// lab.MIST: strength, luminance-weighted source, (radius / long side, share, tinted).
struct Mist {
    double power;
    bool mask;
    vector<array<double, 3>> parts;
};
const Mist mists[] = {
    {.15, false, {{.005, .6, 1}, {.025, .4, 0}}},
    {.12, true, {{.005, .6, 1}, {.025, .4, 0}}},
    {.12, true, {{.0015, .4, 0}, {.005, .5, 1}, {.025, .1, 0}}},
    {.2, false, {{.006, .2, 1}, {.04, .8, 0}}},
    {.1, true, {{.006, .5, 0}, {.02, .3, 0}, {.05, .2, 0}}},
};

// lab.diffuse
void diffuse(Image& x, const Settings& s) {
    const int filter = s.integer("Filter");
    if (!filter) return;
    if (filter < 1 || filter > int(size(mists))) throw invalid_argument("Invalid Filter");
    const Mist& m = mists[filter - 1];
    Image l = x, src = x;
    for (float& v : l.data) v = linear(v);
    for (size_t p = 0; p < l.data.size(); p += 3) {
        const float w = m.mask ? sqrt(luma(&l.data[p])) : 1.f;
        for (int c = 0; c < 3; ++c) {
            const float v = l.data[p + c];
            src.data[p + c] = v * w * (1 + 2 * pow(v, 6.f));
        }
    }
    const double warm = s.number("Filter warmth") / 20;
    float tint[3] = {float(1 + .12 * warm), 1, float(1 - .18 * warm)};
    const float ty = luma(tint);
    for (float& t : tint) t /= ty;
    Image glow(x.width, x.height);
    bool coloured = false;
    const int longSide = max(x.width, x.height);
    for (const auto& [r, amount, tinted] : m.parts) {
        const Image b = labBlur(src, max(.4, longSide * r));
        coloured |= tinted != 0;
        for (size_t i = 0; i < b.data.size(); ++i)
            glow.data[i] += b.data[i] * float(amount) * (tinted ? tint[i % 3] : 1.f);
    }
    if (!coloured)
        for (size_t i = 0; i < glow.data.size(); ++i) glow.data[i] *= tint[i % 3];
    const float k = float(m.power * s.number("Strength") * .025);
    for (size_t i = 0; i < x.data.size(); ++i) x.data[i] = display(l.data[i] + k * (glow.data[i] - src.data[i]));
}

// straylight.apply: one leak position per roll from NumPy's generator, drifting with the frame.
void straylight(Image& x, const Settings& s, const FrameInfo& f) {
    const double leak = s.number("Leak"), burn = s.number("Burn");
    if (!leak && !burn) return;
    const int W = f.fullWidth ? f.fullWidth : x.width, H = f.fullHeight ? f.fullHeight : x.height;
    NumpyRng rng(uint32_t(74811 + s.integer("Roll")));
    vector<float> a = linspace(0, 1, W, f.x, x.width), b = linspace(0, 1, H, f.y, x.height);
    if (rng.integers(2))
        for (float& v : a) v = 1 - v;
    if (rng.integers(2))
        for (float& v : b) v = 1 - v;
    const double phase = rng.uniform(0, 6.28);
    const double drift = .017 * sin(f.frame * .041 + phase);
    const float fphase = float(phase);
    for (float& v : x.data) v = linear(v);
    if (leak) {
        const double spread = s.number("Leak spread") / 20, temp = s.number("Leak warmth") / 20;
        const double center = .3 + .36 * rng.random() + drift;
        const float tint[3] = {float(1 + .7 * temp), float(.32 + .04 * temp), float(.16 - .15 * temp)};
        for (int j = 0; j < x.height; ++j) {
            const double db = double(b[j]) - center;
            const double bow = .058 * (db * db) + double(.012f * sin(10 * b[j] + fphase));
            const double across = db / (.48 * spread), off = (db + .14) / .36;
            for (int i = 0; i < x.width; ++i) {
                const double d = (double(a[i]) + bow) / spread, e = (d - .074) / .045;
                const double fog = exp(-max(0., d) * 9 - across * across);
                const double reflected = exp(-e * e - off * off);
                float* p = &x.data[(size_t(j) * x.width + i) * 3];
                for (int c = 0; c < 3; ++c) p[c] = float(p[c] + (fog + .34 * reflected) * tint[c] * (leak * .008));
            }
        }
    }
    if (burn) {
        const double reach = s.number("Burn reach") / 20, temp = s.number("Burn warmth") / 20;
        const float fringeTint[3] = {float(1 + .5 * temp), .12f, float(.05 - .04 * temp)};
        const float hotTint[3] = {.85f, .85f, float(.65 - .28 * temp)};
        const float phase17 = float(1.7 * phase);
        for (int j = 0; j < x.height; ++j) {
            const double v = b[j] + drift;
            for (int i = 0; i < x.width; ++i) {
                const float edge = .022f * sin(20 * a[i] + fphase) + .009f * cos(43 * a[i] - phase17);
                const float u = (1 - a[i]) * .72f;
                const double d = sqrt(double(u * u) + v * v) + edge;
                const double t = (d - .20 * reach) / (.055 * reach);
                const double fringe = exp(-max(t, 0.) * .63), hot = 1 / (1 + exp(clamp(t, -50., 50.)));
                float* p = &x.data[(size_t(j) * x.width + i) * 3];
                for (int c = 0; c < 3; ++c) p[c] = float(p[c] + burn * .01 * (fringe * fringeTint[c] + hot * hotTint[c]));
            }
        }
    }
    for (float& v : x.data) v = display(v);
}

// engine.render bloom block, with the Python halation that runs when the native core does not
// (in 2.0 only under Renderer 1). Glows are Pillow 8-bit: downscale, GaussianBlur, upscale.
void bloom(Image& x, const Settings& s, const vector<float>& y) {
    const double amount = s.number("Bloom"), halo = s.number("Renderer") == 1 ? s.number("Halation") : 0;
    if (!amount && !halo) return;
    const int w = x.width, h = x.height;
    const double scale = max(1., max(w, h) / 800.);
    const int sw = max(1, int(w / scale)), sh = max(1, int(h / scale));
    auto source = [&](auto weight) {  // toBytes of the weighted image, without the float copy
        Bytes m{w, h, vector<uint8_t>(x.data.size())};
#pragma omp parallel for schedule(guided)
        for (size_t p = 0; p < y.size(); ++p)
            for (int c = 0; c < 3; ++c) {
                const float v = weight(x.data[p * 3 + c], y[p]);
                m.data[p * 3 + c] = uint8_t(clamp(v * 255.f + .5f, 0.f, 255.f));
            }
        return resizeBicubic(m, sw, sh);
    };
    const Bytes sm = source([](float v, float l) { return v * clamp((l - .64f) / .36f, 0.f, 1.f); });
    // halation.options and halation.source_mask
    const double t = s.number("Halation threshold") / 100, boost = s.number("Clip boost") / 100 * 3;
    const double keep = 1 - s.number("AH backing") / 100, broad = s.number("Broad halo") / 100 * .5 * keep;
    const Bytes hs = !(t || boost) ? sm : source([&](float v, float l) {
        float m = clamp((l - float(.64 + .36 * t)) / float(.36 * (1 - t)), 0.f, 1.f);
        if (boost) {
            const float k = clamp(5 * linear(l) - 4, 0.f, 1.f);
            m = m * (1 + float(boost) * (k * k));
        }
        return v * m / float(1 + boost);
    });
    auto glow8 = [&](double rad, const Bytes& b) {
        return resizeBicubic(gaussianBlur(b, float(max(.6, rad * max(b.width, b.height) / 800))), w, h);
    };
    auto glow = [&](double rad, const Bytes& b) {
        const Bytes g = glow8(rad, b);
        vector<float> out(g.data.size());
#pragma omp parallel for schedule(guided)
        for (size_t i = 0; i < out.size(); ++i) out[i] = float(g.data[i]) / 255.f;
        return out;
    };
    if (amount) {
        const Bytes g = glow8(15, sm);
#pragma omp parallel for schedule(guided)
        for (size_t i = 0; i < g.data.size(); ++i) x.data[i] += float(g.data[i]) / 255.f * float(amount) * .009f;
    }
    if (halo) {
        const int gauge = s.integer("Gauge");
        if (gauge < 0 || gauge >= int(size(gates))) throw invalid_argument("Invalid Gauge");
        // Radius in micrometres on film; glow() takes 1/800ths of the long side.
        const double rad = s.number("profile.halation_radius", 80) / 1000 / gates[gauge] * 800 * 1.5;
        vector<float> spread = glow(rad, hs);
        if (broad) {
            const vector<float> wide = glow(rad * 6, hs);  // halation.BROAD
#pragma omp parallel for schedule(guided)
            for (size_t i = 0; i < spread.size(); ++i) spread[i] += float(broad) * wide[i];
        }
        const vector<float> core = glow(1, hs);
        const float tint[3] = {float(s.number("profile.halation_red", 1)), float(s.number("profile.halation_green", .35)),
                               float(s.number("profile.halation_blue", .12))};
#pragma omp parallel for schedule(guided)
        for (size_t i = 0; i < spread.size(); ++i)
            x.data[i] += max(0.f, spread[i] - core[i]) * float(1 + boost) * tint[i % 3] * float(halo) * .024f * float(keep);
    }
}

}  // namespace

namespace {
bool idle(const Settings& s) {
    return !s.number("Vintage Lens") && !s.number("Filter") && !s.number("Leak") && !s.number("Burn") &&
           !(s.number("Bloom") || (s.number("Renderer") == 1 && s.number("Halation"))) && !s.number("Vignette") &&
           !s.number("Acutance");
}
}  // namespace

#ifdef WITH_VULKAN
#include "optics_comp.h"
#endif

namespace {
// optics.comp push constants and flags.
struct OpticsPush {
    int mode, w, h, iw, ih, ow, oh, src, dst, flags, r, t0, t1, t2, t3;
    uint32_t ww, fw;
    float a, b, c, d, e, f, g, k;
};
enum { FROM_FRAME = 1, ROWS = 2, LENS = 4, COLUMNS = 8, LEAK = 16, BURN = 32, MASK = 64, COLOURED = 128 };

// The stage's passes, collected first: the stage takes the CPU when its planes do not fit binding 1.
struct Queue {
    int w, h, top = 0;  // floats of binding 1 the current effect uses
    bool fits = true;
    shared_ptr<vector<float>> t;  // the current effect's tables, shared by its passes
    vector<pair<OpticsPush, shared_ptr<vector<float>>>> passes;
    void effect() { t = make_shared<vector<float>>(), top = 0; }
    int table(const vector<float>& v) {
        t->insert(t->end(), v.begin(), v.end());
        return int(t->size() - v.size());
    }
    int plane(size_t floats) {
        const int at = top;
        top += int(floats);
        fits &= size_t(top) <= size_t(w) * h * 3;
        return at;
    }
    void add(OpticsPush q, int mode, int ow, int oh) {
        q.mode = mode, q.w = w, q.h = h, q.ow = ow, q.oh = oh;
        passes.push_back({q, t});
    }
    void kernel(OpticsPush& q, double sigma) {
        const vector<double> k = gaussKernel(sigma);
        q.t2 = table(vector<float>(k.begin(), k.end())), q.r = int(k.size() / 2);
    }
    // labBlur at the downscaled size: frame (mode 0) or mist source (10) -> plane `a` (scratch `b`).
    void downBlur(OpticsPush q, int mode, double sigma, double s, int sw, int sh, int a, int b) {
        q.t0 = table(resizeTable(w, sw, false)), q.t1 = table(resizeTable(h, sh, false)), q.dst = a;
        add(q, mode, sw, sh);
        q.flags &= ~FROM_FRAME, q.iw = sw, q.ih = sh;
        kernel(q, sigma / s);
        q.src = a, q.dst = b;
        add(q, 1, sw, sh);
        q.src = b, q.dst = a;
        add(q, 2, sw, sh);
    }
    // labBlur(frame, sigma) mixed into the frame by mode 3 (`q.flags` LENS or not, `q.a`).
    void blurMix(OpticsPush q, double sigma) {
        int sw, sh;
        const double s = labBlurSize(sigma, w, h, sw, sh);
        if (s <= 1) {
            q.iw = w, q.ih = h, q.dst = plane(size_t(w) * h * 3);
            kernel(q, sigma);
            q.flags |= FROM_FRAME;
            add(q, 1, w, h);
            q.flags = (q.flags & ~FROM_FRAME) | ROWS, q.src = q.dst;
        } else {
            const int a = plane(size_t(sw) * sh * 3), b = plane(size_t(sw) * sh * 3);
            downBlur(q, 0, sigma, s, sw, sh, a, b);
            q.iw = sw, q.src = a, q.t0 = table(resizeTable(sw, w, false)), q.t1 = table(resizeTable(sh, h, false));
        }
        add(q, 3, w, h);
    }
};
}  // namespace

// ponytail: bloom reads the 1.0 `y` at binding 2, which ToneStage (always ahead of optics) writes; Renderer 1's
// Python halation and mist parts blurred at full size (sigma <= 3) stay on the CPU (docs/gpu.md).
bool OpticsStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const {
    if (idle(s)) return true;
    if (s.number("Renderer") == 1 && s.number("Halation")) return false;
    const double lens = s.number("Vintage Lens"), vignette = s.number("Vignette"), acutance = s.number("Acutance");
    const int w = g.width(), h = g.height(), W = f.fullWidth ? f.fullWidth : w, H = f.fullHeight ? f.fullHeight : h;
    Queue Q{w, h};
    vector<float> uv = linspace(-1, 1, W, f.x, w);
    const vector<float> v = linspace(-1, 1, H, f.y, h);
    uv.insert(uv.end(), v.begin(), v.end());
    if (lens) {
        Q.effect();
        OpticsPush q{};
        q.flags = LENS, q.a = float(lens), q.t3 = Q.table(uv);
        Q.blurMix(q, max(1., max(w, h) / 750.));
    }
    if (const int filter = s.integer("Filter")) {
        if (filter < 1 || filter > int(size(mists))) return false;
        const Mist& m = mists[filter - 1];
        Q.effect();
        OpticsPush q{};
        q.flags = m.mask ? MASK : 0;
        const double warm = s.number("Filter warmth") / 20;
        float tint[3] = {float(1 + .12 * warm), 1, float(1 - .18 * warm)};
        const float ty = luma(tint);
        for (float& c : tint) c /= ty;
        q.t3 = Q.table({tint, tint + 3});
        struct Part { double sigma, s; int sw, sh, plane; };
        vector<Part> parts;
        vector<float> desc;
        int biggest = 0;
        for (const auto& [r, amount, tinted] : m.parts) {
            Part p{max(.4, max(w, h) * r)};
            p.s = labBlurSize(p.sigma, w, h, p.sw, p.sh);
            if (p.s <= 1) return false;
            p.plane = Q.plane(size_t(p.sw) * p.sh * 3);
            biggest = max(biggest, p.sw * p.sh * 3);
            parts.push_back(p);
            if (tinted) q.flags |= COLOURED;
            const float d[] = {float(p.plane), float(p.sw), float(Q.table(resizeTable(p.sw, w, false))),
                               float(Q.table(resizeTable(p.sh, h, false))), float(amount), float(tinted)};
            desc.insert(desc.end(), d, d + 6);
        }
        const int scratch = Q.plane(size_t(biggest));
        for (const Part& p : parts) Q.downBlur(q, 10, p.sigma, p.s, p.sw, p.sh, p.plane, scratch);
        q.t2 = Q.table(desc), q.r = int(parts.size()), q.a = float(m.power * s.number("Strength") * .025);
        Q.add(q, 11, w, h);
    }
    if (const double leak = s.number("Leak"), burn = s.number("Burn"); leak || burn) {
        // straylight's NumPy draws, in its order, on the host.
        NumpyRng rng(uint32_t(74811 + s.integer("Roll")));
        vector<float> a = linspace(0, 1, W, f.x, w), b = linspace(0, 1, H, f.y, h);
        if (rng.integers(2))
            for (float& c : a) c = 1 - c;
        if (rng.integers(2))
            for (float& c : b) c = 1 - c;
        const double phase = rng.uniform(0, 6.28), drift = .017 * sin(f.frame * .041 + phase);
        Q.effect();
        OpticsPush q{};
        q.t0 = Q.table(a), q.t1 = Q.table(b), q.a = float(leak), q.b = float(burn), q.c = float(drift);
        q.e = float(phase), q.f = float(1.7 * phase);
        const double lt = s.number("Leak warmth") / 20, bt = s.number("Burn warmth") / 20;
        q.t2 = Q.table({float(1 + .7 * lt), float(.32 + .04 * lt), float(.16 - .15 * lt), float(1 + .5 * bt), .12f,
                        float(.05 - .04 * bt), .85f, .85f, float(.65 - .28 * bt)});
        if (leak) q.flags |= LEAK, q.d = float(.3 + .36 * rng.random() + drift), q.g = float(s.number("Leak spread") / 20);
        if (burn) q.flags |= BURN, q.k = float(s.number("Burn reach") / 20);
        Q.add(q, 8, w, h);
    }
    if (const double amount = s.number("Bloom")) {  // bloom: Pillow 8-bit downscale, GaussianBlur, upscale
        const double scale = max(1., max(w, h) / 800.);
        const int sw = max(1, int(w / scale)), sh = max(1, int(h / scale));
        Q.effect();
        OpticsPush q{};
        const int rows = Q.plane(size_t(sw) * h), a = Q.plane(size_t(sw) * sh), b = Q.plane(size_t(sw) * sh);
        q.t0 = Q.table(resizeTable(w, sw, true)), q.dst = rows;
        Q.add(q, 4, sw, h);
        q.t0 = Q.table(resizeTable(h, sh, true)), q.src = rows, q.dst = a;
        Q.add(q, 5, sw, sh);
        const Box box = gaussianBox(float(max(.6, 15. * max(sw, sh) / 800)));
        q.r = box.r, q.ww = box.ww, q.fw = box.fw;
        for (int i = 0; box.r >= 0 && i < 6; ++i) {
            q.flags = i < 3 ? 0 : COLUMNS, q.src = i % 2 ? b : a, q.dst = i % 2 ? a : b;
            Q.add(q, 6, sw, sh);
        }
        q.iw = sw, q.src = a, q.a = float(amount);
        q.t0 = Q.table(resizeTable(sw, w, true)), q.t1 = Q.table(resizeTable(sh, h, true));
        Q.add(q, 7, w, h);
    }
    if (vignette) {
        Q.effect();
        OpticsPush q{};
        q.t3 = Q.table(uv), q.a = float(vignette);
        Q.add(q, 9, w, h);
    }
    if (acutance) {
        Q.effect();
        OpticsPush q{};
        q.a = float(acutance * .02);
        Q.blurMix(q, .9);
    }
    if (!Q.fits) return false;
#ifdef WITH_VULKAN
    for (const auto& [q, t] : Q.passes)
        g.pass(optics_comp, sizeof optics_comp, q, uint32_t(q.ow + 15) / 16, uint32_t(q.oh + 15) / 16, *t);
#endif
    return true;
}

Image OpticsStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    const double lens = s.number("Vintage Lens"), vignette = s.number("Vignette"), acutance = s.number("Acutance");
    const bool glows = s.number("Bloom") || (s.number("Renderer") == 1 && s.number("Halation"));
    if (idle(s)) return in;
    vector<float> y;  // 1.0 `y` for the glows, from the input
    if (glows) {
        y = in.luma;
        if (y.empty()) {
            y.resize(size_t(in.width) * in.height);
            for (size_t p = 0; p < y.size(); ++p) y[p] = clamp(luma(&in.data[p * 3]), 0.f, 1.f);
        }
    }
    Image x = std::move(in);
    if (lens) {
        const vector<float> r = radius(x, f);
        const Image b = labBlur(x, max(1., max(x.width, x.height) / 750.));
#pragma omp parallel for schedule(guided)
        for (size_t i = 0; i < x.data.size(); ++i)
            x.data[i] += (b.data[i] * .86f - x.data[i]) * (min(1.f, r[i / 3]) * float(lens) * .01f);
    }
    diffuse(x, s);
    straylight(x, s, f);
    if (glows) bloom(x, s, y);
    if (vignette) {
        const vector<float> r = radius(x, f);
#pragma omp parallel for schedule(guided)
        for (size_t i = 0; i < x.data.size(); ++i) x.data[i] *= 1 - pow(r[i / 3], 1.5f) * .0029f * float(vignette);
    }
    if (acutance) {
        const Image b = labBlur(x, .9);
        const float k = float(acutance * .02);
#pragma omp parallel for schedule(guided)
        for (size_t i = 0; i < x.data.size(); ++i) x.data[i] += k * (x.data[i] - b.data[i]);
    }
    return x;
}
