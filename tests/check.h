#pragma once
// Test helpers: CHECK aborts with file:line, compare() reports max/mean absolute error.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "image.h"

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                              \
        }                                                                              \
    } while (0)

struct Error { double max = 0, mean = 0; };

inline Error compare(const Image& a, const Image& b, const char* label) {
    CHECK(a.width == b.width && a.height == b.height && a.data.size() == b.data.size());
    Error e;
    for (size_t i = 0; i < a.data.size(); ++i) {
        double d = std::fabs(double(a.data[i]) - b.data[i]);
        if (std::isnan(d)) d = INFINITY;  // std::max would drop a NaN pixel
        e.max = std::max(e.max, d);
        e.mean += d;
    }
    e.mean /= double(std::max<size_t>(1, a.data.size()));
    std::printf("  %-24s max %.3g  mean %.3g\n", label, e.max, e.mean);
    return e;
}
