// The light that reaches the crystals: direct light plus the light the film's base sends back (halation), times the exposure.
// Reference: 0x91480; kernel 0x9c87c, weighted sum 0x9cbfc + 0x9d870, halving 0x9d4a0, enlarging 0x9de9c.
//
// Thin circles of up to 16 pixels radius are summed at full size, wider ones on copies of the scene halved again and again, where they
// are 8 to 16 pixels wide; each circle is used at one size only. Every level starts from the scene, never from light that already returned.
//
// The seam for a graphics card, Convolver::convolve(in, taps, out):
//  - in: the scene, or a halved copy INCLUDING its margin of 8 on every side. Row 0 first, 16 bytes a pixel. Outside of it is darkness (0).
//  - taps: at most 35 x 35, dx and dy within -17..17, by rising dy, then rising dx. The sum must be taken in this order.
//  - out: already of in's size and all 0. out.rgb(x, y) = sum over the taps of row . in.rgb(x + dx, y + dy). Alpha does not matter.
//    Here each product and sum is rounded by itself: (r + g) + b, then added to the pixel. The card's rounding is that of its shader.
//  - No gain: the exposure is applied below, once, to the finished sum of all levels, on the processor for both paths.
//  - The reference's card works in bands of 32 rows and blocks of 1024 columns with a border of 17 and listens for a stop after every band.
//    transport() can only call pulse() after convolve returns; a card that wants to stop sooner calls its own between bands and may throw.
//  - false: out is cleared and the processor does this sum.
//
// This is the way of the processor, and of a card without room for the whole picture. Normally the card does all of it: light_card.cpp.
#include "light.h"
#include "rows.h"
#include <cmath>
#include <immintrin.h>
#include <limits>
#include <numbers>

namespace film {
namespace {
constexpr int reach = 16, band = 32;
using Pulse = std::function<void()>;

Field sized(int w, int h) { return {w, h, std::vector<Rgb>((size_t)w * h)}; }
__m128 load(const Rgb &p) { return _mm_loadu_ps(&p.r); }
void store(Rgb &p, __m128 v) { _mm_storeu_ps(&p.r, v); }

// All circles that fit this pitch, drawn as dots at most 3 pixels apart, each dot shared between its four pixels.
std::vector<Tap> kernel(const Profile &film, float pitch, float widest, bool fullSize) {
    constexpr int n = 2 * reach + 3, middle = reach + 1; constexpr float turn = 2 * std::numbers::pi_v<float>;
    std::vector<Tap> grid(n * n);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) grid[y * n + x].dx = x - middle, grid[y * n + x].dy = y - middle;
    for (size_t i = fullSize ? 0 : 1; i < film.rings.size(); i++) {         // ring 0 is the direct light
        const Ring &ring = film.rings[i]; const float r = ring.radius / pitch;
        if (ring.radius > widest || r > reach || (!fullSize && r <= reach * .5f)) continue;
        const int dots = i ? std::max(24, 4 * (int)std::ceil(r * turn / 3)) : 1;
        for (int k = 0; k < dots; k++) {
            const float angle = ((float)k + .5f) * turn / (float)dots, x = r * std::cos(angle), y = r * std::sin(angle);
            const int left = (int)std::floor(x), top = (int)std::floor(y);
            for (int iy = top; iy <= top + 1; iy++) for (int ix = left; ix <= left + 1; ix++) {
                const float share = (1 - std::fabs(y - (float)iy)) * (1 - std::fabs(x - (float)ix)) / (float)dots;
                Tap &t = grid[(iy + middle) * n + ix + middle];
                for (int c = 0; c < 3; c++) store(t.row[c], _mm_fmadd_ps(load(ring.row[c]), _mm_set1_ps(share), load(t.row[c])));
            }
        }
    }
    std::erase_if(grid, [](const Tap &t) { const auto &a = t.row; return a[0].r + a[1].r + a[2].r + (a[0].g + a[1].g + a[2].g) + (a[0].b + a[1].b + a[2].b) == 0; });
    return grid;
}

// One tap for the pixels p, p + 1 (as many as V holds): matrix times light, products and sums rounded one by one.
struct Matrix { ptrdiff_t at; int dx; __m256 red, green, blue; };
__m256 lit(const Matrix &m, __m256 q) {
    return _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(_mm256_permute_ps(q, 0x00), m.red), _mm256_mul_ps(_mm256_permute_ps(q, 0x55), m.green)), _mm256_mul_ps(_mm256_permute_ps(q, 0xaa), m.blue));
}

void sumRow(const Field &in, std::span<const Tap> taps, Rgb *out, int y, std::vector<Matrix> &m) {
    const int w = in.w; m.clear();
    for (const Tap &t : taps) if (t.dy + y >= 0 && t.dy + y < in.h) {
        auto column = [&](float Rgb::*c) { return _mm256_setr_ps(t.row[0].*c, t.row[1].*c, t.row[2].*c, 0, t.row[0].*c, t.row[1].*c, t.row[2].*c, 0); };
        m.push_back({(ptrdiff_t)t.dy * w + t.dx, t.dx, column(&Rgb::r), column(&Rgb::g), column(&Rgb::b)});
    }
    const Rgb *light = in.px.data() + (size_t)y * w; constexpr int step = 8, edge = reach + 1;
    for (int x = 0; x < w;) {
        if (x >= edge && x + step + edge <= w) {
            __m256 sum[step / 2] = {}; for (auto &s : sum) s = _mm256_setzero_ps();
            for (const Matrix &t : m) for (int k = 0; k < step / 2; k++) sum[k] = _mm256_add_ps(sum[k], lit(t, _mm256_loadu_ps(&light[x + 2 * k + t.at].r)));
            for (int k = 0; k < step / 2; k++) _mm256_storeu_ps(&out[x + 2 * k].r, sum[k]);
            x += step;
        } else {
            __m128 sum = _mm_setzero_ps();
            for (const Matrix &t : m) if (x + t.dx >= 0 && x + t.dx < w) sum = _mm_add_ps(sum, _mm256_castps256_ps128(lit(t, _mm256_castps128_ps256(load(light[x + t.at])))));
            store(out[x++], sum);
        }
    }
}

Field gather(const Field &in, std::span<const Tap> taps, const Pulse &pulse, Convolver *card) {
    Field out = sized(in.w, in.h);
    if (card) { if (card->convolve(in, taps, out)) { pulse(); return out; } std::fill(out.px.begin(), out.px.end(), Rgb{}); }
    std::vector<std::vector<Matrix>> own(threadsFor(band));
    for (int y = 0; y < in.h; y += band) {
        eachRow(std::min(band, in.h - y), [&](int k, int thread) { sumRow(in, taps, &out.px[(size_t)(y + k) * in.w], y + k, own[thread]); });
        pulse();
    }
    return out;
}

// Half the size with a bell of sqrt(3) pixels, first across, then down. The input may have a margin already; the output gets the usual one.
Field halved(const Field &in, int had) {
    // Adds up twelve pixels `stride` apart; those before 0 and from n on are dark.
    auto bell = [](const Rgb *line, ptrdiff_t stride, int from, int n) {
        __m128 s = _mm_setzero_ps();
        for (int k = std::max(0, -from); k < 12 && from + k < n; k++) s = _mm_fmadd_ps(_mm_set1_ps(halving[k]), load(line[(from + k) * stride]), s);
        return s;
    };
    Field across = sized(half(in.w, had), in.h), out = sized(across.w, half(in.h, had)); const int w = across.w;
    eachRow(in.h, [&](int y, int) { for (int x = 0; x < w; x++) store(across.px[(size_t)y * w + x], bell(&in.px[(size_t)y * in.w], 1, firstOfTwelve(x, had), in.w)); });
    eachRow(out.h, [&](int y, int) { for (int x = 0; x < w; x++) store(out.px[(size_t)y * w + x], bell(&across.px[x], w, firstOfTwelve(y, had), in.h)); });
    return out;
}

// For a level `factor` times smaller.
Mix mix(int at, float factor, bool sharp) {
    const float s = ((float)at + .5f) / factor - .5f, t = s - std::floor(s), u = 1 - t; const int first = (int)std::floor(s) + margin - 1;
    if (sharp) {        // Catmull-Rom: keeps detail, may go below 0
        auto inner = [](float t) { return std::fma(-(t * t), std::fma(t, -1.5f, 2.5f), 1.f); };
        return {first, {u * (t * -.5f * u), inner(t), inner(u), t * (u * -.5f * t)}};
    }
    auto inner = [](float t) { return std::fma(t, t * (t * 3), std::fma(-t, t * 6, 4.f)) / 6; }; auto outer = [](float t) { return t * (t * t) / 6; };      // B-spline
    return {first, {outer(u), inner(t), inner(u), outer(t)}};
}
__m128 mixed(const Mix &m, const Rgb *p, ptrdiff_t stride) {
    __m128 s = _mm_mul_ps(load(p[stride]), _mm_set1_ps(m.w[1]));
    for (int k : {0, 2, 3}) s = _mm_fmadd_ps(load(p[k * stride]), _mm_set1_ps(m.w[k]), s);
    return s;
}

void addEnlarged(Field &out, const Field &level, const LightPlan::Level &how, bool neverBelowZero) {
    std::vector<std::vector<Rgb>> lines(threadsFor(out.h), std::vector<Rgb>(level.w));
    eachRow(out.h, [&](int y, int thread) {
        auto &line = lines[thread]; const Mix &down = how.rows[y]; const Rgb *from = &level.px[(size_t)down.first * level.w];
        for (int x = 0; x < level.w; x++) store(line[x], mixed(down, from + x, level.w));
        for (int x = 0; x < out.w; x++) {
            Rgb &p = out.px[(size_t)y * out.w + x]; const __m128 v = _mm_add_ps(load(p), mixed(how.columns[x], &line[how.columns[x].first], 1));
            store(p, neverBelowZero ? _mm_max_ps(v, _mm_setzero_ps()) : v);
        }
    });
}
}

const float halving[12] = {.0014892744f, .007884947f, .029912869f, .08131161f, .1583734f, .22102788f, .22102788f, .1583734f, .08131161f, .029912869f, .007884947f, .0014892744f};

LightPlan planLight(int w, int h, const Profile &film, float pitch, float exposure) {
    // Colour: circles wider than the picture's diagonal cannot matter.
    const float widest = film.silver ? std::numeric_limits<float>::infinity() : pitch * (std::hypot((float)w, (float)h) + 2);
    const float last = std::min(film.rings.back().radius, widest);
    LightPlan plan; plan.exposure = exposure; plan.neverBelowZero = film.silver; plan.levels.push_back({kernel(film, pitch, widest, true), {}, {}});
    for (int factor = 2; pitch * (float)(factor / 2) * reach < last; factor *= 2) {
        auto side = [&](int n) { std::vector<Mix> m(n); for (int i = 0; i < n; i++) m[i] = mix(i, (float)factor, film.silver); return m; };
        plan.levels.push_back({kernel(film, pitch * (float)factor, widest, false), side(w), side(h)});
    }
    return plan;
}

Field carryOut(const LightPlan &plan, const Field &scene, const Pulse &pulse, Convolver *card) {
    Field out = gather(scene, plan.levels[0].taps, pulse, card), level;
    for (size_t i = 1; i < plan.levels.size(); i++) {
        const auto &how = plan.levels[i]; level = i == 1 ? halved(scene, 0) : halved(level, margin);
        if (!how.taps.empty()) addEnlarged(out, gather(level, how.taps, pulse, card), how, plan.neverBelowZero);
    }
    eachRow(scene.h, [&](int y, int) { for (int x = 0; x < scene.w; x++) { Rgb &p = out.px[(size_t)y * scene.w + x]; store(p, _mm_mul_ps(load(p), _mm_set1_ps(plan.exposure))); } });
    return out;
}

Field transport(const Field &scene, const Profile &film, float pitch, float exposure, const Pulse &pulse, Convolver *card) {
    return carryOut(planLight(scene.w, scene.h, film, pitch, exposure), scene, pulse, card);
}
}
