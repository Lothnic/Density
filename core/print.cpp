#include "print.h"
#include "resample.h"
#include "frames.h"
#include "tone.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "gpu.h"
#ifdef WITH_VULKAN
#include "print_comp.h"
#endif

namespace {
const double luma[3] = {.2126, .7152, .0722};

double y(const float* p) { return p[0] * luma[0] + p[1] * luma[1] + p[2] * luma[2]; }
double linear(double x) {
    x = std::clamp(x, 0., 1.);
    return x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4);
}
double display(double x) {
    x = std::clamp(x, 0., 1.);
    return x <= .0031308 ? x * 12.92 : 1.055 * std::pow(x, 1 / 2.4) - .055;
}
double expit(double x) { return 1 / (1 + std::exp(-x)); }
double logit(double p) { return std::log(p / (1 - p)); }
float clip(double v) { return float(std::clamp(v, 0., 1.)); }

// Pillow precompute_coeffs with the bilinear filter (support 1, widened when downscaling).
struct Taps {
    int size;
    std::vector<int> start, count;
    std::vector<double> k;
};
Taps taps(int in, int out) {
    double scale = double(in) / out, filterscale = std::max(scale, 1.), support = filterscale;
    Taps t{int(std::ceil(support)) * 2 + 1, std::vector<int>(out), std::vector<int>(out), {}};
    t.k.assign(size_t(out) * t.size, 0);
    for (int o = 0; o < out; ++o) {
        double center = (o + .5) * scale, sum = 0;
        int lo = std::max(0, int(center - support + .5)), hi = std::min(in, int(center + support + .5)) - lo;
        double* k = &t.k[size_t(o) * t.size];
        for (int i = 0; i < hi; ++i) sum += k[i] = std::max(0., 1 - std::fabs((i + lo - center + .5) / filterscale));
        for (int i = 0; i < hi; ++i)
            if (sum != 0) k[i] /= sum;
        t.start[o] = lo;
        t.count[o] = hi;
    }
    return t;
}

// One Gaussian pass along rows (vertical) or columns, scipy gaussian_filter1d, truncate 4, mode nearest.
Image gauss(const Image& in, double sigma, bool vertical) {
    int r = int(4 * sigma + .5);
    std::vector<double> w(r + 1);
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += std::exp(-.5 / (sigma * sigma) * i * i);
    for (int i = 0; i <= r; ++i) w[i] = std::exp(-.5 / (sigma * sigma) * i * i) / sum;
    Image out(in.width, in.height);
    int n = vertical ? in.height : in.width;
    size_t step = vertical ? size_t(in.width) * 3 : 3;
#pragma omp parallel for schedule(guided)
    for (int line = 0; line < (vertical ? in.width : in.height); ++line)
        for (int c = 0; c < 3; ++c) {
            size_t base = (vertical ? size_t(line) * 3 : size_t(line) * in.width * 3) + c;
            auto at = [&](int i) { return double(in.data[base + size_t(std::clamp(i, 0, n - 1)) * step]); };
            for (int i = 0; i < n; ++i) {
                double v = at(i) * w[0];
                for (int j = 1; j <= r; ++j) v += (at(i - j) + at(i + j)) * w[j];
                out.data[base + size_t(i) * step] = float(v);
            }
        }
    return out;
}

// Counter hash for the damage pattern (splitmix64 finalizer). Uniform in (0, 1).
uint64_t mix(uint64_t z) {
    z += 0x9e3779b97f4a7c15u;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return z ^ (z >> 31);
}
double uniform(uint64_t key, uint64_t i) { return (double(mix(mix(key) ^ i) >> 11) + .5) * 0x1p-53; }
double normal(uint64_t key, uint64_t i) {  // Box-Muller
    return std::sqrt(-2 * std::log(uniform(key, 2 * i))) * std::cos(6.283185307179586 * uniform(key, 2 * i + 1));
}

// 1.0 lab.age_params: strength a, then per channel fog, gain and gamma.
struct Aged {
    double a, fog[3], gain[3], gamma[3], scale[3];
};
Aged aged(const Settings& s, double iso) {
    // Fog colour, per-channel speed loss, per-channel contrast loss per character (lab.CASTS).
    static const double casts[4][3][3] = {{{1, .6, .3}, {.6, .8, 1}, {.8, .9, 1}},
                                          {{.35, .7, 1}, {1, .7, .5}, {1, .85, .7}},
                                          {{1, .4, .9}, {.6, 1, .65}, {.85, 1, .85}},
                                          {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}}};
    static const double celsius[3] = {5, 20, 35};  // Fridge, Drawer, Hot car
    double age = s.number("Years") * std::pow(2., (celsius[std::clamp(s.integer("Storage"), 0, 2)] - 20) / 10);
    Aged g;
    g.a = 1 - std::exp(-age / 40 * std::pow(std::max(50., iso) / 200, .4));
    const auto& cast = casts[s.flag("profile.is_bw") ? 3 : std::clamp(s.integer("Character"), 0, 3)];
    for (int c = 0; c < 3; ++c) {
        g.fog[c] = .1 * g.a * cast[0][c];
        g.gain[c] = std::pow(2., -1.5 * g.a * cast[1][c]);
        g.gamma[c] = 1 - .3 * g.a * cast[2][c];
    }
    bool correct = s.flag("Lab correction");
    for (int c = 0; c < 3; ++c)
        g.scale[c] = correct ? std::clamp(.18 / (.18 * std::pow(g.gain[c], g.gamma[c]) + g.fog[c]), 1. / 16, 16.) : 1;
    return g;
}

// Print density as a logistic of log exposure, anchored so mid grey prints near 0.46 (lab.PRINTS).
const double contrast[3] = {1, .9, 1.35}, white[3][3] = {{1, 1, 1}, {1.04, 1, .93}, {.99, 1, 1.02}};
// Paper grade 2 is neutral; each grade scales contrast in logit space by 2^0.3 (lab.TONES).
const double tones[5][3] = {{.9, .82, .95}, {1, .84, .62}, {.86, .92, 1}, {.55, .74, 1}, {.97, .93, .86}};
const double warm[3] = {.06, .02, -.06};

Image cinema(const Image& in, const Settings& s) {
    int paper = std::clamp(s.integer("Paper"), 0, 2);
    double k = .6 * contrast[paper] * s.number("Print contrast") / 70, shift = s.number("Print exposure") * .05;
    Image out = in;
    for (size_t i = 0; i < out.data.size(); ++i) {
        double stops = std::log2(std::max(linear(in.data[i]), 1e-5) / .18) + shift;
        out.data[i] = clip(expit(k * stops + logit(.46)) * white[paper][i % 3]);
    }
    return out;
}

Image darkroom(const Image& in, const Settings& s) {
    double c = std::pow(2., (s.number("Grade") * .5 - 2) * .3), warmth = s.number("Paper warmth") / 20;
    const double* low = tones[std::clamp(s.integer("Shadow toner"), 0, 4)];
    const double* high = tones[std::clamp(s.integer("Highlight toner"), 0, 4)];
    double lowAmount = s.number("Shadows tone") / 50, highAmount = s.number("Highlights tone") / 50;
    Image out(in.width, in.height);
    for (size_t i = 0; i < out.data.size(); i += 3) {
        float* v = &out.data[i];
        for (int ch = 0; ch < 3; ++ch) v[ch] = float(expit(c * logit(std::clamp(double(in.data[i + ch]), 1e-4, 1 - 1e-4))));
        double lum = y(v);
        for (int ch = 0; ch < 3; ++ch) v[ch] = clip(v[ch] * (1 + warmth * warm[ch] * lum));
        lum = y(v);
        double l = (1 - lum) * (1 - lum), h = lum * lum;
        for (int ch = 0; ch < 3; ++ch)
            v[ch] = clip(v[ch] + v[ch] * (low[ch] - 1) * l * lowAmount + v[ch] * (high[ch] - 1) * h * highAmount);
    }
    return out;
}
}  // namespace

void printPass(GpuFrame& g, PrintPush q, int mode, int W, int H, const std::vector<float>& t, bool swap, bool luma) {
#ifdef WITH_VULKAN
    q.mode = mode, q.W = W, q.H = H;
    g.pass(print_comp, sizeof print_comp, q, uint32_t(W + 15) / 16, uint32_t(H + 15) / 16, t, swap, luma);
#endif
}

int printTaps(std::vector<float>& t, int in, int out) {
    const Taps k = taps(in, out);
    const int at = int(t.size());
    t.push_back(float(k.size));
    for (int o = 0; o < out; ++o) {
        t.push_back(float(k.start[o]));
        t.push_back(float(k.count[o]));
        t.insert(t.end(), k.k.begin() + ptrdiff_t(o) * k.size, k.k.begin() + ptrdiff_t(o + 1) * k.size);
    }
    return at;
}

bool printBlur(GpuFrame& g, PrintPush& q, std::vector<float>& t, double sigma) {
    // As labBlur (resample.cpp): a Gaussian, on a copy downscaled by sigma / 3 when that is over 1.
    q.w = g.width(), q.h = g.height(), q.sw = q.w, q.sh = q.h;
    const double s = std::max(1., sigma / 3);
    if (s > 1) {
        q.sw = std::max(1, int(std::nearbyint(q.w / s))), q.sh = std::max(1, int(std::nearbyint(q.h / s)));
        // ponytail: the small copy and its vertical pass share the spare RGB buffer; when they do not fit
        // (long side 240-340 px for the projector, 2500-3500 px for damage) the stage runs on the CPU.
        if (2 * int64_t(q.sw) * q.sh > int64_t(q.w) * q.h) return false;
        sigma /= s;
        q.flags |= PrintPush::SMALL;
    }
    q.r = int(4 * sigma + .5);
    std::vector<double> k(size_t(2 * q.r + 1));
    double sum = 0;
    for (int i = -q.r; i <= q.r; ++i) sum += k[i + q.r] = std::exp(-.5 / (sigma * sigma) * double(i * i));
    for (double v : k) t.push_back(float(v / sum));
    if (s <= 1) return printPass(g, q, 5, q.w, q.h, t), true;
    q.dH = printTaps(t, q.w, q.sw), q.dV = printTaps(t, q.h, q.sh);
    q.uH = printTaps(t, q.sw, q.w), q.uV = printTaps(t, q.sh, q.h);
    for (int mode : {4, 5, 6}) printPass(g, q, mode, q.sw, q.sh, t);
    return true;
}

bool AgeStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo&) const {
    if (!s.number("Years")) return true;
    const Aged a = aged(s, s.number("profile.iso", 200));
    PrintPush q{};
    q.w = g.width(), q.h = g.height();
    for (int c = 0; c < 3; ++c)
        q.v[c] = float(a.gain[c]), q.v[3 + c] = float(a.gamma[c]), q.v[6 + c] = float(a.fog[c]), q.v[9 + c] = float(a.scale[c]);
    printPass(g, q, 0, q.w, q.h, {});
    return true;
}

bool PrintStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo&) const {
    const int mode = s.integer("Output");
    if (mode <= 0 || mode > 6) return true;
    PrintPush q{};
    q.w = g.width(), q.h = g.height(), q.sub = mode;
    if (mode == 1) {  // as cinema()
        const int paper = std::clamp(s.integer("Paper"), 0, 2);
        q.v[0] = float(.6 * contrast[paper] * s.number("Print contrast") / 70), q.v[1] = float(s.number("Print exposure") * .05);
        q.v[2] = float(logit(.46));
        for (int c = 0; c < 3; ++c) q.v[3 + c] = float(white[paper][c]);
        printPass(g, q, 1, q.w, q.h, {});
        return true;
    }
    if (mode == 2) {  // as darkroom(). Its CPU result has no luma, so the grain stage reads the print: write that.
        const double* low = tones[std::clamp(s.integer("Shadow toner"), 0, 4)];
        const double* high = tones[std::clamp(s.integer("Highlight toner"), 0, 4)];
        q.v[0] = float(std::pow(2., (s.number("Grade") * .5 - 2) * .3));
        for (int c = 0; c < 3; ++c)
            q.v[1 + c] = float(s.number("Paper warmth") / 20 * warm[c]), q.v[4 + c] = float(low[c] - 1), q.v[8 + c] = float(high[c] - 1);
        q.v[7] = float(s.number("Shadows tone") / 50), q.v[11] = float(s.number("Highlights tone") / 50);
        q.flags |= PrintPush::LUMA;
        printPass(g, q, 2, q.w, q.h, {}, false, true);
        return true;
    }
    const double black = s.number("Black point") / 100, span = (s.number("White point") - s.number("Black point")) / 100;
    const double sharpen = s.number("Sharpen");
    if (!span) return false;  // ponytail: 0/0 is NaN on the CPU; the device clamps NaN its own way
    // ponytail: the projector's sharpen needs the flare, the input's neighbours and the result at once:
    // three frames, and GpuFrame has two. It stays on the CPU.
    if (mode == 6 && sharpen) return false;
    q.v[0] = float(black), q.v[1] = float(span), q.v[2] = float(sharpen * .05 / span);
    std::vector<float> t;
    if (mode == 6) {
        q.flags |= PrintPush::FLARE;
        if (!printBlur(g, q, t, std::max(1., std::max(q.w, q.h) / 80.))) return false;
    }
    if (sharpen) q.flags |= PrintPush::SHARPEN;
    printPass(g, q, 3, q.w, q.h, t, sharpen != 0);  // sharpen reads neighbours, so it writes binding 1
    return true;
}

Image AgeStage::apply(Image in, const Settings& s, const FrameInfo&) const {
    if (!s.number("Years")) return in;
    Aged g = aged(s, s.number("profile.iso", 200));
    Image out = in;
    for (size_t i = 0; i < out.data.size(); ++i) {
        int c = int(i % 3);
        double z = std::max(linear(in.data[i]) * g.gain[c] / .18, 0.);
        out.data[i] = float(display((.18 * std::pow(z, g.gamma[c]) + g.fog[c]) * g.scale[c]));
    }
    return out;
}

Image PrintStage::apply(Image in, const Settings& s, const FrameInfo&) const {
    int mode = s.integer("Output");
    if (mode <= 0 || mode > 6) return in;
    if (mode == 1) return cinema(in, s);
    if (mode == 2) return darkroom(in, s);
    Image col = in;
    for (float& v : col.data) v = std::clamp(v, 0.f, 1.f);
    Image v = col;
    Image flare;
    if (mode == 6) {  // highlight flare source, taken from the clipped input
        Image src = col;
        for (size_t i = 0; i < src.data.size(); i += 3) {
            double m = std::max((y(&col.data[i]) - .65) / .35, 0.);
            for (int c = 0; c < 3; ++c) src.data[i + c] = float(col.data[i + c] * m);
        }
        flare = labBlur(src, std::max(1., std::max(in.width, in.height) / 80.));
    }
    for (size_t i = 0; i < v.data.size(); i += 3) {
        const float* p = &col.data[i];
        float* q = &v.data[i];
        if (mode == 3) {  // Scanner
            for (int c = 0; c < 3; ++c) q[c] = float(p[c] * .935 + .045);
            static const double cool[3] = {-.015, .015, .025};
            double m = std::max(1 - 2 * y(q), 0.);
            for (int c = 0; c < 3; ++c) q[c] += float(m * cool[c]);
        } else if (mode == 4) {  // Optical
            static const double paper[3] = {1.02, 1.005, .985};
            for (int c = 0; c < 3; ++c) q[c] = float((p[c] * .99 + .01) * paper[c]);
        } else if (mode == 5) {  // LED Table
            static const double cool[3] = {-.005, 0, .015};
            double m = std::max(2 * y(p) - 1, 0.);
            for (int c = 0; c < 3; ++c) q[c] = float(p[c] + m * cool[c]);
        } else {  // Projector: colour matrix (row vector times matrix) plus highlight flare
            static const double mat[3][3] = {{1.1, -.05, -.1}, {-.05, 1.1, .15}, {-.05, -.05, .95}};
            for (int c = 0; c < 3; ++c) {
                double m = clip(p[0] * mat[0][c] + p[1] * mat[1][c] + p[2] * mat[2][c]);
                q[c] = float(m + .1 * (1 - m) * flare.data[i + c]);
            }
        }
    }
    double black = s.number("Black point") / 100, span = (s.number("White point") - s.number("Black point")) / 100;
    for (float& e : v.data) e = clip((e - black) / span);
    if (double sharpen = s.number("Sharpen")) {
        // 3-tap [.25 .5 .25] blur, rows then columns, edges repeated.
        Image soft = col;
        for (int axis = 0; axis < 2; ++axis) {
            Image src = soft;
            for (int row = 0; row < in.height; ++row)
                for (int c0 = 0; c0 < in.width; ++c0)
                    for (int c = 0; c < 3; ++c) {
                        auto at = [&](int r, int cc) {
                            r = std::clamp(r, 0, in.height - 1);
                            cc = std::clamp(cc, 0, in.width - 1);
                            return double(src.data[(size_t(r) * in.width + cc) * 3 + c]);
                        };
                        double b = axis == 0 ? at(row - 1, c0) * .25 + at(row, c0) * .5 + at(row + 1, c0) * .25
                                             : at(row, c0 - 1) * .25 + at(row, c0) * .5 + at(row, c0 + 1) * .25;
                        soft.data[(size_t(row) * in.width + c0) * 3 + c] = float(b);
                    }
        }
        for (size_t i = 0; i < v.data.size(); ++i)
            v.data[i] = clip(v.data[i] + (col.data[i] - soft.data[i]) * (sharpen * .05 / span));
    }
    return v;
}

Image encode(Image out, bool precise) {
    float* d = out.data.data();
#pragma omp parallel for schedule(guided)
    for (int64_t i = 0; i < int64_t(out.data.size()); ++i)
        // to_image: float32 maths, then truncation to uint8.
        d[i] = precise ? std::clamp(d[i], 0.f, 1.f) : float(int(std::clamp(d[i] * 255.f + .5f, 0.f, 255.f))) / 255;
    return out;
}
