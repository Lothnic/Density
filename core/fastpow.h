#pragma once
// The sRGB curves for the phone build (LUMEN_LITE): plain arithmetic the compiler turns into SIMD, within
// 2e-6 of std::pow (tests/test_develop.cpp), where an 8-bit level is 4e-3. The desktop keeps std::pow.
#include <bit>
#include <cmath>
#include <cstdint>

namespace fast {
// Cephes logf and exp2f polynomials (public domain constants); x is a positive normal number.
inline float log2(float x) {
    const int32_t i = std::bit_cast<int32_t>(x), e = (i - 0x3f3504f3) >> 23;
    const float z = std::bit_cast<float>(i - e * (1 << 23)) - 1, zz = z * z;
    float p = 7.0376836292e-2f;
    p = p * z - 1.1514610310e-1f;
    p = p * z + 1.1676998740e-1f;
    p = p * z - 1.2420140846e-1f;
    p = p * z + 1.4249322787e-1f;
    p = p * z - 1.6668057665e-1f;
    p = p * z + 2.0000714765e-1f;
    p = p * z - 2.4999993993e-1f;
    p = p * z + 3.3333331174e-1f;
    return (z + (p * z * zz - .5f * zz)) * 1.44269504088896f + float(e);
}
inline float exp2(float y) {  // -126 < y < 127
    const float n = std::floor(y + .5f), f = y - n;
    float p = 1.535336188319500e-4f;
    p = p * f + 1.339887440266574e-3f;
    p = p * f + 9.618437357674640e-3f;
    p = p * f + 5.550332471162809e-2f;
    p = p * f + 2.402264791363012e-1f;
    p = p * f + 6.931472028550421e-1f;
    return (p * f + 1) * std::bit_cast<float>((int32_t(n) + 127) << 23);
}
inline float clip(float v) { return v > 0 ? (v < 1 ? v : 1.f) : 0.f; }
// Both branches are computed, so a loop over pixels has none.
inline float linear(float v) {
    v = clip(v);
    const float curve = exp2(2.4f * log2((v + .055f) / 1.055f)), line = v / 12.92f;
    return v <= .04045f ? line : curve;
}
inline float display(float v) {
    v = clip(v);
    const float curve = 1.055f * exp2(log2(v > 1e-9f ? v : 1e-9f) / 2.4f) - .055f, line = 12.92f * v;
    return v <= .0031308f ? line : curve;
}
}  // namespace fast
