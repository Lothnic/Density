#pragma once
// numpy.random.default_rng(seed) for a non-negative integer seed below 2^32: SeedSequence
// feeding PCG64 (XSL-RR), with the draws 1.0 makes from it. Matches NumPy draw for draw.
#include <cstdint>

class NumpyRng {
public:
    explicit NumpyRng(uint32_t seed) {
        // SeedSequence.mix_entropy, pool size 4, then generate_state(4, uint64).
        uint32_t pool[4], hash = 0x43b0d7e5;
        auto hashmix = [&](uint32_t v) {
            v ^= hash;
            hash *= 0x931e8875;
            v *= hash;
            return v ^ (v >> 16);
        };
        auto mix = [](uint32_t x, uint32_t y) {
            uint32_t r = 0xca01f9dd * x - 0x4973f715 * y;
            return r ^ (r >> 16);
        };
        for (int i = 0; i < 4; ++i) pool[i] = hashmix(i ? 0 : seed);
        for (int s = 0; s < 4; ++s)
            for (int d = 0; d < 4; ++d)
                if (s != d) pool[d] = mix(pool[d], hashmix(pool[s]));
        uint32_t words[8], h = 0x8b51f9dd;
        for (int i = 0; i < 8; ++i) {
            uint32_t v = pool[i % 4] ^ h;
            h *= 0x58f38ded;
            v *= h;
            words[i] = v ^ (v >> 16);
        }
        auto u64 = [&](int i) { return uint64_t(words[2 * i]) | uint64_t(words[2 * i + 1]) << 32; };
        const u128 initstate = u128(u64(0)) << 64 | u64(1), initseq = u128(u64(2)) << 64 | u64(3);
        inc = initseq << 1 | 1;
        step();
        state += initstate;
        step();
    }

    uint64_t next64() {
        step();
        const uint64_t x = uint64_t(state >> 64) ^ uint64_t(state);
        const unsigned rot = unsigned(state >> 122);
        return (x >> rot) | (x << ((64 - rot) & 63));
    }
    uint32_t next32() {  // NumPy buffers the high half of a 64-bit draw
        if (hasHalf) {
            hasHalf = false;
            return half;
        }
        const uint64_t v = next64();
        hasHalf = true;
        half = uint32_t(v >> 32);
        return uint32_t(v);
    }
    double random() { return double(next64() >> 11) * (1.0 / 9007199254740992.0); }
    double uniform(double lo, double hi) { return lo + (hi - lo) * random(); }
    // Generator.integers(n) for 1 <= n <= 2^32: Lemire's bounded draw on 32 bits.
    int64_t integers(uint64_t n) {
        const uint64_t range = n - 1;
        if (range == 0) return 0;
        if (range == 0xffffffffu) return next32();
        uint64_t m = uint64_t(next32()) * n;
        uint32_t left = uint32_t(m);
        if (left < n) {
            const uint32_t threshold = uint32_t(-uint32_t(n)) % uint32_t(n);
            while (left < threshold) {
                m = uint64_t(next32()) * n;
                left = uint32_t(m);
            }
        }
        return int64_t(m >> 32);
    }

private:
    using u128 = unsigned __int128;
    void step() {
        static const u128 mult = u128(2549297995355413924ull) << 64 | 4865540595714422341ull;
        state = state * mult + inc;
    }
    u128 state = 0, inc = 0;
    bool hasHalf = false;
    uint32_t half = 0;
};
