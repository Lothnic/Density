// The looked-up 8-bit values against the functions they stand for: every number between 2^-24 and 32, where the values change, and every 251st
// of all others. `test_tone all` takes every number there is, which needs a few minutes.
#include "native/positive.cpp"
#include <cstdio>
#include <cstring>

int main(int n, char **a) {
    const bool all = n > 1 && !strcmp(a[1], "all"); int bad = 0;
    const auto compare = [&](const char *what, const Steps &steps, const auto &exact) {
        constexpr int parts = 4096; std::atomic<uint64_t> wrong = 0, seen = 0; const uint32_t low = std::bit_cast<uint32_t>(0x1p-24f), high = std::bit_cast<uint32_t>(32.f);
        film::eachRow(parts, [&](int k, int) {
            uint64_t w = 0, s = 0; const uint64_t from = (uint64_t)k << 20, to = from + (1 << 20);
            for (uint64_t i = from; i < to; i += all || (i >= low && i < high) ? 1 : 251) { const float x = std::bit_cast<float>((uint32_t)i); w += steps(x) != exact(x); s++; }
            wrong += w; seen += s; });
        printf("%-12s %11llu numbers, %llu wrong\n", what, (unsigned long long)seen, (unsigned long long)wrong); bad += wrong != 0;
    };
    compare("8 bits", Steps(displayByte), displayByte);
    static const char *const names[] = {"Neon", "Helium", "Silver", "Copper", "Xenon"};
    for (int stock = 0; stock < 5; stock++) for (int c = 0; c < (stock == 2 ? 1 : 3); c++) {        // Silver's three channels are the same
        const film::Profile &p = film::profile(stock); const float gain = 1 / dot((const float[]){1, 1, 1}, luminance) * std::exp2(p.lift);
        const auto exact = [&](float dye) { return displayByte(std::pow(unit((1 - std::exp(-.7f * dye)) / p.norm[c]), p.gamma[c]) * gain); };
        char name[16]; snprintf(name, sizeof name, "%s %c", names[stock], "RGB"[c]); compare(name, Steps(exact), exact);
    }
    // Whole pixels, with and without glow, against the function for one of them.
    uint64_t wrong = 0; constexpr int w = 1 << 20; std::vector<film::Rgb> d(w); std::vector<float> glow(w); std::vector<uint8_t> rgb(3 * w); uint32_t r = 1;
    const auto random = [&](float most) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return most * (float)(r >> 8) / 16777216; };
    for (int k = 0; k < 10; k++) {
        const film::Profile &p = film::profile(k / 2); const Positive positive(p, p.lift, k == 3); for (int x = 0; x < w; x++) d[x] = {random(3), random(3), random(3)}, glow[x] = random(1) < .2f ? 0 : random(.132f);
        positive.row(d.data(), k & 1 ? glow.data() : nullptr, w, rgb.data());
        for (int x = 0; x < w; x++) { const Rgb one = positive(d[x], k & 1 ? glow[x] : 0); wrong += rgb[3 * x] != displayByte(one.r) || rgb[3 * x + 1] != displayByte(one.g) || rgb[3 * x + 2] != displayByte(one.b); }
    }
    printf("%-12s %11d pixels, %llu wrong\n", "rows", 10 * w, (unsigned long long)wrong); return bad || wrong;
}
