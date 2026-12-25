#include "positive.h"
#include "rows.h"
#include <algorithm>
#include <cmath>

using film::Rgb;
namespace {
// Rows: scanner channel; columns: dye of the red, green and blue record.
const float stain[3][3] = {{.84f, .015f, .002f}, {.08f, .98f, .04f}, {.025f, .17f, .92f}};
// Scanner channels back to print colours, then all divided by unmixScale.
const float unmix[3][3] = {{.89480007f, -.01346f, -.0013600001f}, {-.0726f, .77274996f, -.033439998f}, {-.010900001f, -.142425f, .82199997f}}, unmixScale = .75052124f;
const float glowColour[3] = {.025f, .26f, 1}, glowColourLuminance = .26346701f;
const float luminance[3] = {.2126f, .7152f, .0722f};

float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float unit(float x) { return x < 0 ? 0 : std::min(x, 1.f); }

// The film's own correction, a table with a step every 0.01 of density.
float corrected(const film::Profile &p, float density, int c) {
    const float at = 100 * density, x = at < 0 ? 0 : std::min(at, 255.f); const int i = film::whole(x), next = std::min(i, 254) + 1;
    const float here = p.correction[i][c]; return density + std::fma(x - (float)i, p.correction[next][c] - here, here);
}
}

Rgb stained(Rgb d) {
    float s[3]; for (int c = 0; c < 3; c++) s[c] = std::fma(stain[c][2], d.b, std::fma(stain[c][0], d.r, stain[c][1] * d.g));
    return {s[0], s[1], s[2]};
}

Positive::Positive(const film::Profile &p, float scanStops, bool glow) : film(p), glow(glow) {
    const Rgb b{p.base[0], p.base[1], p.base[2]}, seen = p.silver ? b : stained(b); base[0] = seen.r; base[1] = seen.g; base[2] = seen.b;
    const float white[3] = {1, 1, 1}; balance = 1 / dot(white, luminance); scan = std::exp2(scanStops); usualScan = std::exp2(p.lift);
}

Rgb Positive::operator()(Rgb d, float strength) const {
    const float density[3] = {d.r - base[0], d.g - base[1], d.b - base[2]};
    float v[3], y[3];
    if (film.silver) v[0] = v[1] = v[2] = corrected(film, density[0], 0);
    else {
        for (int c = 0; c < 3; c++) y[c] = corrected(film, density[c], c);
        for (int c = 0; c < 3; c++) v[c] = dot(y, unmix[c]) / unmixScale;
    }
    for (int c = 0; c < 3; c++) v[c] = std::pow(unit((1 - std::exp(-.7f * v[c])) / film.norm[c]), film.gamma[c]) * (balance * scan);
    if (!glow || !(strength > 0)) return {v[0], v[1], v[2]};

    // The glow may fill a pixel up to its brightest channel or 1; what still sticks out is mixed towards grey.
    float add[3]; for (int c = 0; c < 3; c++) add[c] = glowColour[c] * strength / glowColourLuminance * balance * scan / usualScan;
    const float top = std::max({1.f, v[0], v[1], v[2]}), room = unit((top - dot(v, luminance)) / dot(add, luminance));
    for (int c = 0; c < 3; c++) v[c] = std::fma(add[c], room, v[c]);
    if (const float most = std::max({v[0], v[1], v[2]}); most > top) {
        const float grey = dot(v, luminance), mix = unit((most - top) / std::max(most - grey, 1e-6f));
        for (float &x : v) x = std::fma(grey - x, mix, x);
    }
    return {v[0], v[1], v[2]};
}

float glowStrength(const Rgb &scene, float blue, float exposure) {
    // What an even area of light 1 puts into the blue record; only blue beyond that has come from elsewhere.
    static const Rgb even = [] { Rgb s; for (const auto &r : film::profile(1).rings) s.r += r.row[2].r, s.g += r.row[2].g, s.b += r.row[2].b; return s; }();
    const float r = scene.r * exposure, g = scene.g * exposure, b = scene.b * exposure;
    const float extra = std::max(0.f, std::fma(-1.0005f, r * even.r + g * even.g + b * even.b, blue));
    const float x = extra * extra / (extra + .068f), here = std::max({r, g, b}) / .08f;
    return (1 - std::exp(-3.25f * std::pow(x, .82f))) * .132f / std::fma(here, here, 1.f);
}

uint8_t displayByte(float x) {
    if (x != x) return 0;
    const float s = x <= .0031308f ? 12.92f * x : std::fma(std::pow(x, 1 / 2.4f), 1.055f, -.055f);
    return (uint8_t)(s < 0 ? .5f : std::fma(std::min(s, 1.f), 255.f, .5f));
}
