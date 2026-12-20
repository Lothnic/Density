#pragma once
// GPU-vs-CPU parity helpers for ported stages (docs/gpu.md "Parity test").
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include "check.h"
#include "gpu.h"

struct Levels { double max = 0, mean = 0, p999 = 0; };

// Absolute difference in 8-bit levels: max, mean and 99.9th percentile over every value.
inline Levels levels(const std::vector<float>& a, const std::vector<float>& b, const char* label) {
    CHECK(a.size() == b.size() && !a.empty());
    std::vector<double> d(a.size());
    for (size_t i = 0; i < a.size(); ++i) {
        d[i] = std::fabs(double(a[i]) - b[i]) * 255;
        if (std::isnan(d[i])) d[i] = INFINITY;
    }
    Levels l;
    for (double v : d) l.mean += v / double(d.size());
    std::sort(d.begin(), d.end());
    l.max = d.back();
    l.p999 = d[size_t(.999 * double(d.size() - 1))];
    std::printf("  %-28s max %.4f  mean %.5f  p99.9 %.4f levels\n", label, l.max, l.mean, l.p999);
    return l;
}
// Deterministic stages: at most one level anywhere and a mean under 0.05.
inline bool deterministic(const Levels& l) { return l.max <= 1 && l.mean < .05; }
// Random parts drawn through the CPU's counter hash: the film stage's bound (test_native).
inline bool sampled(const Levels& l) { return l.mean < .01 && l.p999 < .15 && l.max < 4; }

// The stage alone on a device-resident frame: upload, stage.gpu, download.
inline Image onGpu(const Stage& stage, Image in, const Settings& s, const FrameInfo& f) {
    GpuFrame g(in);
    CHECK(stage.gpu(g, s, f));
    g.finish();
    return in;
}
// false (and prints SKIP) without a Vulkan device.
inline bool haveGpu(const char* test) {
    try {
        Image probe(1, 1);
        GpuFrame g(probe);
        return true;
    } catch (const std::exception& e) {
        std::printf("SKIP %s: %s\n", test, e.what());
        return false;
    }
}
// Smooth odd-sized test frame with every hue, dark and bright ends and a little out-of-range overshoot.
inline Image testFrame(int w = 1023, int h = 767) {
    Image im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = &im.data[(size_t(y) * w + x) * 3];
            const double u = double(x) / (w - 1), v = double(y) / (h - 1), a = 6.2832 * u;
            for (int c = 0; c < 3; ++c) p[c] = float(v * (.5 + .55 * std::cos(a - 2.0944 * c)) + .02 * std::sin(.37 * x + .23 * y));
        }
    return im;
}
