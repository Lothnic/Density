// Reference: buffer 0x95564, crystals 0x95698, scan 0x9f254.
#include "crystals_cpu.h"
#include "developed.h"
#include "positive.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace film {
namespace {
// Density of a tile and 5 um around it in samples of 0.5 um: whole numbers, 2^20 for density 1, three records a sample.
struct Density {
    int x, y, w, h; std::vector<uint32_t> value;
    Density(const Tile &t, float pitch) {
        auto from = [&](int p) { return std::floor(std::fma((float)p, pitch, -5.f) * 2); }; auto size = [&](int p, float start) { return (int)(std::ceil(std::fma((float)p, pitch, 5.f) * 2) - start + 1); };
        const float left = from(t.x), top = from(t.y); x = (int)left; y = (int)top; w = size(t.x + t.w, left); h = size(t.y + t.h, top); value.resize((size_t)w * h * 3);
    }
};

uint64_t mixed(uint64_t v) { v = (v ^ v >> 30) * 0xbf58476d1ce4e5b9; v = (v ^ v >> 27) * 0x94d049bb133111eb; return v ^ v >> 31; }
struct Dice {                                                   // SplitMix64
    uint64_t state;
    float half() { return (float)(mixed(state += 0x9e3779b97f4a7c15) >> 40) + .5f; }        // 0.5 to 2^24
    float draw() { return half() * 0x1p-24f; }
    float bell() {                                              // normal distribution, cut at 2.5 sigma
        for (;;) {
            const float distance = std::sqrt(std::log(draw()) * -2), value = std::cos(draw() * 6.2831853f) * distance;
            if (!(std::abs(value) > 2.5f)) return value;
        }
    }
};

float lightOn(const Field &f, float x, float y, int channel) {  // between pixel centres, held at the picture's edge
    auto held = [](float v, int size) { return std::clamp(v - .5f, 0.f, (float)(size - 1)); };
    x = held(x, f.w); y = held(y, f.h); const int a = (int)x, b = (int)y, right = std::min(a + 1, f.w - 1), below = std::min(b + 1, f.h - 1); x -= (float)a; y -= (float)b;
    auto at = [&](int px, int py) { return (&f.px[(size_t)py * f.w + px].r)[channel]; };
    auto between = [](float from, float to, float part) { return std::fma(to - from, part, from); };
    return between(between(at(a, b), at(right, b), x), between(at(a, below), at(right, below), x), y);
}

void addCloud(Density &d, const Layer &l, float cx, float cy, float radius) {
    constexpr float cut = 3.75f; const float variance = std::fma(radius, radius * 1.21f, l.cloud * l.cloud), reach = std::sqrt(variance) * cut;
    const int left = std::max((int)std::floor((cx - reach) * 2) - d.x, 0), right = std::min((int)std::ceil((cx + reach) * 2) - d.x, d.w - 1),
              top = std::max((int)std::floor((cy - reach) * 2) - d.y, 0), bottom = std::min((int)std::ceil((cy + reach) * 2) - d.y, d.h - 1);
    const float peak = l.thickness * (radius * (radius * l.mass)) / (variance * 6.2831855f * .99911618f);              // 2 pi, less the part that is cut off
    for (int y = top; y <= bottom; y++) {
        const float dy = std::fma((float)(d.y + y) + .5f, .5f, -cy), dy2 = dy * dy;
        for (int x = left; x <= right; x++) {
            const float dx = std::fma((float)(d.x + x) + .5f, .5f, -cx), squared = std::fma(dx, dx, dy2) / variance; if (squared > cut * cut) continue;
            d.value[((size_t)y * d.w + x) * 3 + l.channel] += (uint32_t)std::fma(peak * std::exp(squared * -.5f), 0x1p20f, .5f);
        }
    }
}

// The same crystals as shaders/crystals_fast.glsl, but for rounding; developed.h says why these are enough.
using Words = std::array<uint32_t, 4>;
Words hashed(Words v) {
    auto turn = [&] { v[0] += v[1] * v[3]; v[1] += v[2] * v[0]; v[2] += v[0] * v[1]; v[3] += v[1] * v[2]; };
    for (auto &x : v) x = x * 1664525u + 1013904223u; turn(); for (auto &x : v) x ^= x >> 16; turn(); return v;
}
float unit(uint32_t bits) { return ((float)(bits >> 8) + .5f) * 0x1p-24f; }

// found(x, y, radius) for each developed crystal of a cell.
template <class Found> void developIn(const Found &found, const Field &light, float pitch, const Layer &l, const Developed &table, uint64_t key, int cx, int cy) {
    const Words cell = hashed({(uint32_t)cx, (uint32_t)cy, (uint32_t)key, (uint32_t)(key >> 32)}); const float usual = l.gain * l.radius * l.radius;
    auto pixel = [](float at, int size) { return (int)std::clamp(at, 0.f, (float)(size - 1)); };              // the pixels lightOn may read for this cell
    const float ax = (float)(2 * cx) / pitch - .5f, ay = (float)(2 * cy) / pitch - .5f, wide = 2 / pitch + .02f; float most = 0;
    for (int y = pixel(std::floor(ay - .02f), light.h), y1 = pixel(std::floor(ay + wide) + 1, light.h); y <= y1; y++) for (int x = pixel(std::floor(ax - .02f), light.w), x1 = pixel(std::floor(ax + wide) + 1, light.w); x <= x1; x++) most = std::max(most, (&light.px[(size_t)y * light.w + x].r)[l.channel]);
    const int last = Developed::nodes - 1, node = std::clamp((int)std::ceil((std::log2(std::max(most * usual, 1e-30f)) - Developed::first) * Developed::perOctave), 0, last);
    const float fog = l.fog * table.mass[last], all = (1 - l.fog) * table.mass[node] + fog, fogged = fog / all, mean = l.perSquareUm * 4 * all;
    // Poisson by adding up the chances of 0, 1, 2 ... crystals. In the far end rounding may leave the sum short of the draw: enough then.
    int crystals = 0; float p = std::exp(-mean), left = unit(cell[3]); while (left >= p && (p > 1e-8f || (float)crystals < mean)) { left -= p; crystals++; p *= mean / (float)crystals; }
    for (int i = 0; i < crystals; i++) {
        const Words bits = hashed({cell[0], cell[1], cell[2], (uint32_t)i}); const float u = unit(bits[3]); const bool alone = u < fogged;                // develops without light
        // log2(size^2) of a bell curve that is shifted by what the slope of the chance asks for, and cut where all sizes end.
        const float slope = alone ? 0 : table.slope[node], b = std::sqrt(-2 * std::log(unit(bits[1]))) * std::cos(6.2831853f * unit(bits[2])) + 2 * slope * l.sizeSpread; if (std::abs(b) > 2.5f) continue;
        const float size = 2.885390082f * (l.sizeSpread * b - .5f * l.sizeSpread * l.sizeSpread);
        const float x = ((float)cx + ((float)(bits[0] >> 16) + .5f) * 0x1p-16f) * 2, y = ((float)cy + ((float)(bits[0] & 0xffff) + .5f) * 0x1p-16f) * 2;
        if (!alone) {
            const float px = x / pitch, py = y / pitch; if (px < 0 || py < 0 || px >= (float)light.w || py >= (float)light.h) continue;
            const float chance = table.logChance(std::log2(std::max(lightOn(light, px, py, l.channel) * usual, 1e-30f)) + size) - table.height[node] - slope * size;
            if ((u - fogged) / (1 - fogged) >= std::exp2(chance)) continue;
        }
        found(x, y, std::exp2(.5f * size) * l.radius);
    }
}

void expose(Density &d, const Field &light, float pitch, const Profile &film, uint32_t seed, bool fast) {
    const Developed *table = fast ? &developed(film) : nullptr;
    // Cells of 2 um, 10 um further out than the samples.
    auto first = [](int start) { return (int)std::floor((float)start * .25f) - 5; }; auto end = [](int start, int size) { return std::fma((float)(start + size), .25f, 5.f); };
    for (const Layer &l : film.layers) {
        const float emptyCell = std::exp(l.perSquareUm * -4); const uint64_t key = mixed(seed | (uint64_t)l.salt << 32);
        for (int cy = first(d.y); (float)cy < end(d.y, d.h); cy++) for (int cx = first(d.x); (float)cx < end(d.x, d.w); cx++) {
            if (table) { developIn([&](float x, float y, float radius) { addCloud(d, l, x, y, radius); }, light, pitch, l, *table, key, cx, cy); continue; }
            Dice dice{mixed((uint32_t)cx | (uint64_t)(uint32_t)cy << 32) ^ key};
            int crystals = -1; float left = 1; do { left *= dice.draw(); crystals++; } while (left > emptyCell && crystals < 256);    // Poisson
            for (; crystals > 0; crystals--) {
                // All draws come before any test, so light never changes the stream.
                float x = std::fma(dice.half(), 0x1p-24f, (float)cx), y = std::fma(dice.half(), 0x1p-24f, (float)cy); x += x; y += y;
                const float radius = l.radius * std::exp(std::fma(l.sizeSpread, dice.bell(), l.sizeSpread * (l.sizeSpread * -.5f))), gain = l.gain * std::exp(l.speedSpread * dice.bell());
                float four = dice.draw(); for (int k = 0; k < 3; k++) four *= dice.draw();                // light that brings four photons: -log
                const bool fogged = dice.draw() < l.fog;
                if (film.reversal) {           // beyond the picture the light of its edge goes on
                    if (fogged || !(radius * (radius * (gain * lightOn(light, x / pitch, y / pitch, l.channel))) < -std::log(four))) continue;
                } else if (!fogged) {
                    const float px = x / pitch, py = y / pitch; if (px < 0 || py < 0 || px >= (float)light.w || py >= (float)light.h) continue;
                    if (radius * (radius * (gain * lightOn(light, px, py, l.channel))) < -std::log(four)) continue;
                }
                addCloud(d, l, x, y, radius);
            }
        }
    }
}

// Share of the sample `at` in the pixel that starts at `corner`: the pixel's square blurred by 1 um.
float normalBelow(float x) {
    const float a = std::abs(x), t = 1 / std::fma(a, .2316419f, 1.f), curve = t * (std::exp(a * (a * -.5f)) * .3989422804f);
    const float beyond = curve * std::fma(t, std::fma(t, std::fma(t, std::fma(t, 1.330274429f, -1.821255978f), 1.781477937f), -.356563782f), .31938153f);
    return x >= 0 ? 1 - beyond : beyond;
}
float weight(int at, float corner, float pitch) { const float to = std::fma((float)at + .5f, -.5f, corner); return normalBelow(to + pitch) - normalBelow(to); }

struct Weights {
    int first; std::vector<float> w;
    Weights(int pixel, float pitch) {
        const float corner = (float)pixel * pitch; first = (int)std::floor((corner - 3.5f) * 2); const int last = (int)std::ceil((corner + pitch + 3.5f) * 2);
        for (int at = first; at <= last; at++) w.push_back(weight(at, corner, pitch));
    }
};

Rgb scan(const Density &d, const Weights &h, const Weights &v, bool silver) {
    Rgb light; float weights = 0; auto through = [](float density) { return std::exp(density * -2.30258509f); };
    for (size_t r = 0; r < v.w.size(); r++) {
        const uint32_t *at = &d.value[((size_t)(v.first + (int)r - d.y) * d.w + (h.first - d.x)) * 3];
        for (size_t c = 0; c < h.w.size(); c++, at += 3) {
            const float w = v.w[r] * h.w[c]; weights += w;
            if (silver) { light.r += w * through((float)at[0] * 0x1p-20f); continue; }
            const Rgb seen = stained({(float)at[0] * 0x1p-20f, (float)at[1] * 0x1p-20f, (float)at[2] * 0x1p-20f});
            light.r = std::fma(through(seen.r), w, light.r); light.g = std::fma(through(seen.g), w, light.g); light.b = std::fma(through(seen.b), w, light.b);
        }
    }
    auto density = [&](float sum) { return -std::log10(std::max(sum / weights, 1e-10f)); };
    if (silver) { const float s = density(light.r); return {s, s, s}; }
    return {density(light.r), density(light.g), density(light.b)};
}
}

void scanTile(const Field &light, const Profile &film, float pitch, uint32_t seed, const Tile &t, Rgb *out, size_t stride, bool fast) {
    Density d(t, pitch); expose(d, light, pitch, film, seed, fast);
    std::vector<Weights> columns; for (int x = 0; x < t.w; x++) columns.emplace_back(t.x + x, pitch);
    for (int y = 0; y < t.h; y++) { const Weights row(t.y + y, pitch); for (int x = 0; x < t.w; x++) out[(size_t)y * stride + x] = scan(d, columns[x], row, film.silver); }
}
}
