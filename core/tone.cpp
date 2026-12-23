// Port of the 1.0 tonal path (engine.render lines from exposure to hsl.apply, and saturation),
// curves.py and hsl.py. float32 arithmetic in the same order as the NumPy code.
#include "tone.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>
#include "gpu.h"
#ifdef LUMEN_LITE
#include "fastpow.h"
#endif
#ifdef WITH_VULKAN
#include "tone_comp.h"
#endif

namespace {
float clip01(float v) { return std::clamp(v, 0.f, 1.f); }
float luma(const float* p) { return p[0] * .2126f + p[1] * .7152f + p[2] * .0722f; }
float linear(float v) {  // lab.linear
    v = clip01(v);
    return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
}
float display(float v) {  // lab.display
    v = clip01(v);
    return v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f;
}

uint32_t scramble(uint32_t a) {  // MurmurHash3 finalizer, as core/pixel.inc
    a ^= a >> 16; a *= 0x85ebca6bu; a ^= a >> 13; a *= 0xc2b2ae35u; return a ^ (a >> 16);
}
// Standard normal from a counter (Box-Muller on two hashed uniforms).
double normal(uint32_t key) {
    double u = ((scramble(key) >> 8) + .5) / 16777216., v = ((scramble(key ^ 0x9e3779b9u) >> 8) + .5) / 16777216.;
    return std::sqrt(-2 * std::log(u)) * std::cos(2 * std::numbers::pi * v);
}
// temporal._smooth: unit-variance value noise along exposures, smoothstep between lattice points.
double smooth(uint32_t seed, uint32_t tag, int e, int period) {
    double t = double(e) / period, i = std::floor(t), w = t - i;
    w = w * w * (3 - 2 * w);
    auto at = [&](double k) { return normal(scramble(seed ^ scramble(tag ^ scramble(uint32_t(int64_t(k)))))); };
    double a = at(i), b = at(i + 1);
    return a + (b - a) * w;
}

// scipy.ndimage.gaussian_filter(x, (sigma, sigma, 0), mode='nearest'), truncate 4.
Image gaussian(const Image& in, double sigma) {
    int r = int(4 * sigma + .5);
    std::vector<double> k(2 * r + 1);
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[i + r] = std::exp(-.5 * i * i / (sigma * sigma));
    for (double& v : k) v /= sum;
    int w = in.width, h = in.height;
    Image a(w, h), b(w, h);
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                double acc = 0;
                for (int i = -r; i <= r; ++i) acc += k[i + r] * in.data[(size_t(std::clamp(y + i, 0, h - 1)) * w + x) * 3 + c];
                a.data[(size_t(y) * w + x) * 3 + c] = float(acc);
            }
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                double acc = 0;
                for (int i = -r; i <= r; ++i) acc += k[i + r] * a.data[(size_t(y) * w + std::clamp(x + i, 0, w - 1)) * 3 + c];
                b.data[(size_t(y) * w + x) * 3 + c] = float(acc);
            }
    return b;
}

// curves.py
constexpr int steps = 255 * 16;
constexpr const char* channels[] = {"Master", "Red", "Green", "Blue"};
constexpr int anchors[] = {64, 128, 192};

// PCHIP through (0,0), the three moved anchors and (255,255), sampled every 1/16 level (scipy PchipInterpolator).
std::vector<float> table(const double (&v)[3]) {
    const double xs[5] = {0, 64, 128, 192, 255};
    double ys[5] = {0, 64 + v[0], 128 + v[1], 192 + v[2], 255}, h[4], m[4], d[5];
    for (int k = 0; k < 4; ++k) h[k] = xs[k + 1] - xs[k], m[k] = (ys[k + 1] - ys[k]) / h[k];
    auto sign = [](double a) { return double((a > 0) - (a < 0)); };
    for (int k = 1; k < 4; ++k) {
        double w1 = 2 * h[k] + h[k - 1], w2 = h[k] + 2 * h[k - 1];
        bool flat = sign(m[k]) != sign(m[k - 1]) || m[k] == 0 || m[k - 1] == 0;
        d[k] = flat ? 0 : (w1 + w2) / (w1 / m[k - 1] + w2 / m[k]);
    }
    auto edge = [&](double h0, double h1, double m0, double m1) {
        double e = ((2 * h0 + h1) * m0 - h0 * m1) / (h0 + h1);
        if (sign(e) != sign(m0)) return 0.;
        if (sign(m0) != sign(m1) && std::fabs(e) > 3 * std::fabs(m0)) return 3 * m0;
        return e;
    };
    d[0] = edge(h[0], h[1], m[0], m[1]);
    d[4] = edge(h[3], h[2], m[3], m[2]);
    std::vector<float> out(steps + 1);
    for (int i = 0; i <= steps; ++i) {
        double x = i / 16.;
        int k = std::min(3, int(x / 64));  // segments end at 64, 128, 192, 255
        double t = (x - xs[k]) / h[k], t2 = t * t, t3 = t2 * t;
        double y = (2 * t3 - 3 * t2 + 1) * ys[k] + (t3 - 2 * t2 + t) * h[k] * d[k] + (-2 * t3 + 3 * t2) * ys[k + 1] +
                   (t3 - t2) * h[k] * d[k + 1];
        out[i] = float(std::clamp(y / 255, 0., 1.));
    }
    return out;
}

float lookup(float v, const std::vector<float>& t) {  // curves._map
    float z = clip01(v) * steps;
    int lo = std::min(int(z), steps - 1);
    z -= float(lo);
    return t[lo] + (t[lo + 1] - t[lo]) * z;
}

// hsl.py
constexpr const char* bands[] = {"Red", "Orange", "Yellow", "Green", "Aqua", "Blue", "Purple", "Magenta"};
constexpr int centers[] = {0, 30, 60, 120, 180, 240, 270, 315, 360};
constexpr const char* axes[] = {"Hue", "Saturation", "Lightness"};
constexpr float limits[] = {60, 100, 100};

// curves.apply's table for channel c (0..2): master, channel, or master then channel. Empty: unchanged.
std::vector<float> curveTable(const Settings& s, int c) {
    double v[2][3];
    bool moved[2] = {false, false};
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 3; ++i) {
            v[k][i] = s.number(std::string("Curve ") + channels[k ? c + 1 : 0] + " " + std::to_string(anchors[i]));
            moved[k] |= v[k][i] != 0;
        }
    if (!moved[0] && !moved[1]) return {};
    std::vector<float> lut = table(v[moved[0] ? 0 : 1]);
    if (moved[0] && moved[1]) {
        std::vector<float> single = table(v[1]);
        for (float& t : lut) t = lookup(t, single);
    }
    return lut;
}

// hsl.apply's hue wheel: (shift, saturation, lift) every 0.1 degree, 3601 entries. Empty: unchanged.
std::vector<float> hslWheel(const Settings& s) {
    float anchor[9][3];
    bool any = false;
    for (int b = 0; b < 8; ++b)
        for (int a = 0; a < 3; ++a) {
            float v = float(s.number(std::string(bands[b]) + " " + axes[a]));
            any |= v != 0;
            anchor[b][a] = v / limits[a];
        }
    if (!any) return {};
    std::copy(anchor[0], anchor[0] + 3, anchor[8]);
    std::vector<float> wheel(3601 * 3);
    for (int i = 0; i < 8; ++i) {
        int a = centers[i] * 10, b = centers[i + 1] * 10;
        for (int j = 0; j < b - a; ++j) {
            float t = float(j) / float(b - a), blend = t * t * (3 - 2 * t);
            for (int c = 0; c < 3; ++c) wheel[(a + j) * 3 + c] = anchor[i][c] * (1 - blend) + anchor[i + 1][c] * blend;
        }
    }
    std::copy(wheel.begin(), wheel.begin() + 3, wheel.end() - 3);
    return wheel;
}
}  // namespace

double exposureEv(const Settings& s, const FrameInfo& f) {
    double flicker = s.number("Film fps") ? smooth(uint32_t(s.integer("Seed")), 7101, f.frame, 3) : normal(f.seed + uint32_t(f.frame));
    return s.number("Exposure") / 10 + flicker * s.number("Flicker") * .0012;
}

void curves(Image& x, const Settings& s) {
    for (int c = 0; c < 3; ++c) {
        const std::vector<float> lut = curveTable(s, c);
        if (lut.empty()) continue;
        const int64_t n = int64_t(x.data.size());
#pragma omp parallel for schedule(guided)
        for (int64_t i = c; i < n; i += 3)
            if (x.data[i] > 0 && x.data[i] < 1) x.data[i] = lookup(x.data[i], lut);
    }
}

void hsl(Image& x, const Settings& s) {
    const std::vector<float> wheel = hslWheel(s);
    if (wheel.empty()) return;
    const int64_t n = int64_t(x.data.size());
#pragma omp parallel for schedule(guided)
    for (int64_t p = 0; p < n; p += 3) {
        float* px = &x.data[p];
        float r = clip01(px[0]), g = clip01(px[1]), b = clip01(px[2]);
        float top = std::max(std::max(r, g), b), bottom = std::min(std::min(r, g), b);
        float chroma = top - bottom, light = (top + bottom) * .5f, d = std::max(chroma, 1e-7f);
        float hue = top == r ? (g - b) / d : top == g ? (b - r) / d + 2 : (r - g) / d + 4;
        if (hue < 0) hue += 6;
        float cursor = std::min(hue * 600, 3599.9998f);
        int left = int(cursor);
        float f = cursor - float(left), amount = std::min(chroma * 16, 1.f), fade = amount * amount * (3 - 2 * amount);
        float adj[3];
        for (int c = 0; c < 3; ++c) adj[c] = (wheel[left * 3 + c] * (1 - f) + wheel[(left + 1) * 3 + c] * f) * fade;
        float shift = adj[0], sat = adj[1], lift = adj[2];
        if (shift == 0 && sat == 0 && lift == 0) continue;
        float sv = chroma / std::max(1 - std::fabs(2 * light - 1), 1e-7f);
        sv = clip01(sv + sat * (sat > 0 ? 1 - sv : sv));
        light += lift * (lift > 0 ? 1 - light : light);
        float amplitude = sv * std::min(light, 1 - light);
        const float offsets[] = {0, 4, 2};
        for (int c = 0; c < 3; ++c) {
            float k = std::fmod(hue + shift + offsets[c], 6.f);
            if (k < 0) k += 6;  // np.remainder takes the divisor's sign
            px[c] = clip01(light - amplitude * std::clamp(std::min(2 * k - 3, 9 - 2 * k), -1.f, 1.f));
        }
    }
}

Image ToneStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    Image x = std::move(in);
    const int w = x.width, h = x.height;
    const int fw = f.fullWidth ? f.fullWidth : w, fh = f.fullHeight ? f.fullHeight : h;
    const double ev = exposureEv(s, f);
    if (ev && s.integer("Renderer") != 1) {  // Renderer 1 takes ev into its own film model
        const float gain = float(std::exp2(ev));
        float* d = x.data.data();
#pragma omp parallel for schedule(guided)
        for (int64_t i = 0; i < int64_t(x.data.size()); ++i)
#ifdef LUMEN_LITE
            d[i] = fast::display(fast::linear(d[i]) * gain);
#else
            d[i] = display(linear(d[i]) * gain);
#endif
    }
    const float warmth = float(s.number("Warmth")), shadows = float(s.number("Shadows")),
                highlights = float(s.number("Highlights")), midtones = float(s.number("Midtones")),
                whites = float(s.number("Whites")), blacks = float(s.number("Blacks")), tint = float(s.number("Tint")),
                vibrance = float(s.number("Vibrance")), push = float(s.number("Push")), flash = float(s.number("Flash"));
    const float warm[3] = {1 + warmth * .002f, 1, 1 - warmth * .002f};
    const float tints[3] = {1 + tint * .001f, 1 - tint * .0016f, 1 + tint * .001f};
    // numpy.linspace(-1, 1, n) at full-image position i
    auto span = [](int i, int n) { return n > 1 ? float(-1 + 2. * i / (n - 1)) : -1.f; };
    x.luma.assign(size_t(w) * h, 0.f);
#pragma omp parallel for schedule(guided)
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col) {
            float* p = &x.data[(size_t(row) * w + col) * 3];
            for (int c = 0; c < 3; ++c) p[c] *= warm[c];
            const float y = clip01(luma(p)), dark = 1 - y;
            x.luma[size_t(row) * w + col] = y;  // 1.0 `y`, reused by bloom, Python halation and grain
            for (int c = 0; c < 3; ++c) p[c] += (shadows * dark * dark * dark + highlights * y * y * y) * .002f;
            if (midtones || whites || blacks)
                for (int c = 0; c < 3; ++c)
                    p[c] += (midtones * 4 * y * dark + whites * std::pow(y, 5.f) + blacks * std::pow(dark, 5.f)) * .002f;
            if (tint)
                for (int c = 0; c < 3; ++c) p[c] *= tints[c];
            if (vibrance) {
                const float l = luma(p), range = std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]});
                for (int c = 0; c < 3; ++c) p[c] += (p[c] - l) * (1 - clip01(range)) * vibrance * .01f;
            }
            if (push)
                for (int c = 0; c < 3; ++c) p[c] = (p[c] - .4f) * (1 + push * .025f) + .4f + push * .004f;
            if (flash) {
                const float u = span(f.x + col, fw), v = span(f.y + row, fh);
                const float glow = std::exp(-1.4f * (v * v + u * u)) * flash * .004f;
                for (int c = 0; c < 3; ++c) p[c] += glow * (1 - p[c]);
            }
        }
    if (const float analogize = float(s.number("Analogize"))) {
        const Image soft = gaussian(x, .95);  // lab.blur(x, .95): sigma below 3 blurs at full size
#pragma omp parallel for schedule(guided)
        for (size_t i = 0; i < x.data.size(); ++i) x.data[i] += (soft.data[i] - x.data[i]) * analogize * .004f;
    }
    const float contrast = 1 + float(s.number("Contrast")) * .007f, fade = float(s.number("Fade"));
    // ponytail: skipped at 0/0 so a neutral grade passes through bit-exact; 1.0 rounds by one ulp here.
    if (contrast != 1 || fade) {
        float* d = x.data.data();
#pragma omp parallel for schedule(guided)
        for (int64_t i = 0; i < int64_t(x.data.size()); ++i) d[i] = ((d[i] - .45f) * contrast + .45f) * (1 - .004f * fade) + .0024f * fade;
    }
    curves(x, s);
    hsl(x, s);
    return x;
}

Image SaturationStage::apply(Image in, const Settings& s, const FrameInfo&) const {
    const float gain = 1 + float(s.number("Saturation")) / 100;
    if (gain == 1) return in;
    Image x = std::move(in);
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < x.data.size(); i += 3) {
        const float grey = luma(&x.data[i]);
        for (int c = 0; c < 3; ++c) x.data[i + c] = grey + (x.data[i + c] - grey) * gain;
    }
    return x;
}

namespace {
// tone.comp push constants.
struct TonePush {
    int mode, w, h, fw, fh, x0, y0, flags;
    float gain, warmR, warmB, shadows, highlights, midtones, whites, blacks;
    float tintRB, tintG, vibrance, push, flash, analogize, contrast, fade, saturation;
};
void tonePass(GpuFrame& g, TonePush q, int mode, std::vector<float> tables = {}, bool swap = false, bool luma = false) {
#ifdef WITH_VULKAN
    q.mode = mode, q.w = g.width(), q.h = g.height();
    g.pass(tone_comp, sizeof tone_comp, q, uint32_t(q.w + 15) / 16, uint32_t(q.h + 15) / 16, std::move(tables), swap, luma);
#endif
}
}  // namespace

bool ToneStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const {
    TonePush q{};
    q.fw = f.fullWidth ? f.fullWidth : g.width(), q.fh = f.fullHeight ? f.fullHeight : g.height(), q.x0 = f.x, q.y0 = f.y;
    const double ev = exposureEv(s, f);
    if (ev && s.integer("Renderer") != 1) q.flags |= 1, q.gain = float(std::exp2(ev));
    const float warmth = float(s.number("Warmth")), tint = float(s.number("Tint"));
    q.warmR = 1 + warmth * .002f, q.warmB = 1 - warmth * .002f;
    q.shadows = float(s.number("Shadows")), q.highlights = float(s.number("Highlights"));
    q.midtones = float(s.number("Midtones")), q.whites = float(s.number("Whites")), q.blacks = float(s.number("Blacks"));
    if (q.midtones || q.whites || q.blacks) q.flags |= 2;
    if (tint) q.flags |= 4, q.tintRB = 1 + tint * .001f, q.tintG = 1 - tint * .0016f;
    if ((q.vibrance = float(s.number("Vibrance")))) q.flags |= 8;
    if ((q.push = float(s.number("Push")))) q.flags |= 16;
    if ((q.flash = float(s.number("Flash")))) q.flags |= 32;
    q.analogize = float(s.number("Analogize"));
    q.contrast = 1 + float(s.number("Contrast")) * .007f, q.fade = float(s.number("Fade"));
    if (q.contrast != 1 || q.fade) q.flags |= 64;
    // Tables: analogize kernel (as gaussian(x, .95)), curve tables, HSL wheel; layout in tone.comp.
    std::vector<float> t(16);
    double sum = 0;
    for (int i = -4; i <= 4; ++i) sum += std::exp(-.5 * i * i / (.95 * .95));
    for (int i = -4; i <= 4; ++i) t[i + 4] = float(std::exp(-.5 * i * i / (.95 * .95)) / sum);
    t.resize(16 + 3 * (steps + 1));
    for (int c = 0; c < 3; ++c)
        if (const std::vector<float> lut = curveTable(s, c); !lut.empty()) {
            q.flags |= 256 << c;
            std::copy(lut.begin(), lut.end(), t.begin() + 16 + c * (steps + 1));
        }
    if (const std::vector<float> wheel = hslWheel(s); !wheel.empty()) {
        q.flags |= 128;
        t.insert(t.end(), wheel.begin(), wheel.end());
    }
    tonePass(g, q, 0, {}, false, true);
    if (q.analogize) tonePass(g, q, 1, {t.begin(), t.begin() + 9});
    if (q.analogize || q.flags & (64 | 128 | 256 | 512 | 1024)) tonePass(g, q, 2, std::move(t));
    return true;
}

bool SaturationStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo&) const {
    TonePush q{};
    q.saturation = 1 + float(s.number("Saturation")) / 100;
    if (q.saturation != 1) tonePass(g, q, 3);
    return true;
}
