// The print: neutral, monotonic, smooth, with highlights that go on and colours that keep their hue.
#include <chrono>
#include <limits>
#include "check.h"
#include "film/gold.h"
#include "paper.h"
using namespace latent;

static float encode(float v) { return gold::encode(v); }
static Vec3 print(float r, float g, float b) { return paper(Film::Gold, {r, g, b}); }
static float grey(float v) { return print(v, v, v)[1]; }

struct Lab { double l, a, b; };
static Lab lab(const Vec3& v) {  // OKLab, https://bottosson.github.io/posts/oklab
    const double r = v[0], g = v[1], b = v[2];
    const double x = std::cbrt(.4122214708 * r + .5363325363 * g + .0514459929 * b);
    const double y = std::cbrt(.2119034982 * r + .6806995451 * g + .1073969566 * b);
    const double z = std::cbrt(.0883024619 * r + .2817188376 * g + .6299787005 * b);
    return {.2104542553 * x + .7936177850 * y - .0040720468 * z, 1.9779984951 * x - 2.4285922050 * y + .4505937099 * z,
            .0259040371 * x + .7827717662 * y - .8086757660 * z};
}
static double hue(const Lab& c) { return std::atan2(c.b, c.a) * 57.29578; }
static double turn(double a, double b) { return std::remainder(a - b, 360.); }

int main() {
    // Black, grey, white, and the contrast around grey.
    for (float v : print(0, 0, 0)) CHECK(v >= 0 && v < 1e-4f);
    const float film = encode(grey(.005f)) * 255;  // clear film: black, but not a hole
    CHECK(film < 3);
    CHECK(std::abs(grey(.18f) - .18f) < .003f);
    const double contrast = std::log2(grey(.18f * 1.05f) / grey(.18f / 1.05f)) / (2 * std::log2(1.05));
    std::printf("  clear film %.1f/255, grey %.4f, contrast %.3f\n", film, grey(.18f), contrast);
    CHECK(contrast > 1.3 && contrast < 1.42);
    CHECK(grey(1000) > .99f && grey(1000) <= 1);

    // Greys are grey from 5 stops under to 8 over and at the far ends, and always climb.
    float worst = 0, last = -1;
    for (float s = -9; s <= 12.5f; s += .01f) {
        const float l = .18f * std::exp2(s);
        const Vec3 v = print(l, l, l);
        const auto [a, b] = std::minmax({encode(v[0]), encode(v[1]), encode(v[2])});
        worst = std::max(worst, b - a);
        CHECK(s < 10 ? v[1] > last : v[1] >= last);  // up there one step is less than a float can hold
        last = v[1];
    }
    std::printf("  greys differ by %.5f\n", worst);
    CHECK(worst < .001f);

    // Highlights go on over several stops: at least two steps of 8 bits each.
    for (float l : {.5f, 1.f, 2.f, 4.f}) CHECK((encode(grey(2 * l)) - encode(grey(l))) * 255 > 2);

    // More of a colour is never clearly less of it, whatever the others do. Not exactly never: keeping the hue of a lamp
    // costs a little brightness. The last case is a pure lamp with a hundredth of anything else, which no film records.
    float drop = 0, pure = 0;
    for (int c = 0; c < 3; ++c)
        for (float a : {0.f, .01f, .05f, .1f, .5f, 2.f, 30.f})
            for (float b : {0.f, .01f, .05f, .1f, .5f, 2.f, 30.f}) {
                float top = 0;
                for (float s = -8; s <= 12; s += .05f) {
                    Vec3 l;
                    l[c] = .18f * std::exp2(s), l[(c + 1) % 3] = a, l[(c + 2) % 3] = b;
                    const Vec3 v = paper(Film::Gold, l);
                    for (float x : v) CHECK(x >= 0 && x <= 1);
                    top = std::max(top, v[c]);
                    float& worst = std::max(a, b) < .05f ? pure : drop;
                    worst = std::max(worst, top - v[c]);
                }
            }
    std::printf("  one colour alone: falls back by %.4f at most, %.4f for pure lamps\n", drop, pure);
    CHECK(drop < .03f && pure < .1f);

    // More light on any colour, up to 250 times as much of one as of another, makes all of it brighter, or nearly.
    drop = 0;
    for (int i = 0; i < 2000; ++i) {
        Vec3 l, top{};
        for (int c = 0; c < 3; ++c) l[c] = std::exp2(8 * float(gold::uniform(3, i * 3 + c)) - 8);
        for (float s = -4; s <= 10; s += .1f) {
            const float k = std::exp2(s);
            const Vec3 v = print(l[0] * k, l[1] * k, l[2] * k);
            for (int c = 0; c < 3; ++c) top[c] = std::max(top[c], v[c]), drop = std::max(drop, top[c] - v[c]);
        }
    }
    std::printf("  more light: falls back by %.4f at most\n", drop);
    CHECK(drop < .02f);

    // Bright colours keep their hue and fade towards white.
    const struct { const char* name; Vec3 light; double hue; } colours[] = {
        {"red", {1, .06f, .05f}, 10}, {"lamp", {1, .45f, .12f}, 15}, {"skin", {.6f, .36f, .24f}, 15},
        {"leaf", {.12f, .3f, .06f}, 14}, {"sky", {.2f, .35f, .7f}, 14}, {"blue", {.06f, .1f, .8f}, 14},
        {"violet", {.5f, .1f, .8f}, 14}};
    for (const auto& c : colours) {
        const double wanted = hue(lab(c.light));
        double most = 0, before = 1, end = 0;
        for (float s = 0; s <= 7; s += .25f) {
            const float k = std::exp2(s);
            const Vec3 v = print(c.light[0] * k, c.light[1] * k, c.light[2] * k);
            const Lab o = lab(v);
            const double chroma = std::hypot(o.a, o.b);
            if (chroma > .03) most = std::max(most, std::abs(turn(hue(o), wanted)));
            if (s >= 2.5f) CHECK(chroma < before + 1e-4);
            before = end = chroma;
        }
        std::printf("  %-6s hue moves %4.1f degrees at most, colour left after 7 stops %.3f\n", c.name, most, end);
        CHECK(most < c.hue);
        CHECK(end < .05);
    }

    // A table of 33 points for each colour, a little over half a stop apart, is the function to the eye.
    constexpr int n = 33;
    constexpr float low = -9, high = 9;
    const auto at = [&](float x) { return .18f * std::exp2(low + (high - low) * x / (n - 1)); };
    std::vector<Vec3> table(n * n * n);
    for (int r = 0; r < n; ++r)
        for (int g = 0; g < n; ++g)
            for (int b = 0; b < n; ++b) {
                Vec3 v = print(at(float(r)), at(float(g)), at(float(b)));
                for (float& x : v) x = encode(x);
                table[(r * n + g) * n + b] = v;
            }
    double sum = 0, largest = 0;
    int count = 0;
    for (int i = 0; i < 60000; ++i) {
        float x[3];
        const bool plain = i % 2;  // half of them the colours of pictures: within 3 stops of each other
        for (int c = 0; c < 3; ++c) {
            const float u = float(gold::uniform(7, uint64_t(i) * 3 + c)) * (n - 1.001f);
            x[c] = plain && c ? std::clamp(x[0] + (u / (n - 1) - .5f) * 6 * (n - 1) / (high - low), 0.f, n - 1.001f) : u;
        }
        const Vec3 real = print(at(x[0]), at(x[1]), at(x[2]));
        for (int c = 0; c < 3; ++c) {
            float v = 0;
            for (int k = 0; k < 8; ++k) {
                float w = 1;
                int p = 0;
                for (int d = 0; d < 3; ++d) {
                    const int j = int(x[d]), up = k >> d & 1;
                    w *= up ? x[d] - j : 1 - (x[d] - j);
                    p = p * n + j + up;
                }
                v += w * table[p][c];
            }
            const double e = std::abs(v - encode(real[c]));
            if (plain) sum += e, ++count;
            largest = std::max(largest, e);
        }
    }
    std::printf("  table of 33: mean %.2f/255 on picture colours, %.1f/255 at worst\n", sum / count * 255, largest * 255);
    CHECK(sum / count < 1. / 255);
    CHECK(largest < 16. / 255);

    // Anything at all may arrive.
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    for (const Vec3& l : {Vec3{nan, 1, 1}, Vec3{-1, -5, 0}, Vec3{inf, 0, 0}, Vec3{1e9f, 1e9f, 1e9f}, Vec3{0, 1000, 0}})
        for (float v : paper(Film::Gold, l)) CHECK(v >= 0 && v <= 1);

    // neutral(): a grey scene in the film's own light is grey after either film, over 11 stops, and climbs.
    for (const Film film : {Film::Gold, Film::Silver}) {
    const gold::Stock& stock = film == Film::Silver ? gold::silverStock() : gold::goldStock();
    float off = 0;
    Vec3 previous{};
    for (float s = -4; s <= 6.5f; s += .1f) {
        const float g = .18f * std::exp2(s), h = g * stock.unit;
        Vec3 d;
        gold::latent({h, h, h}, d, nullptr, stock);
        const Vec3 l = neutral(film, gold::printLight(d, stock));
        for (int c = 0; c < 3; ++c) {
            off = std::max(off, std::abs(l[c] / g - 1));
            CHECK(l[c] > previous[c]);
        }
        previous = l;
    }
    std::printf("  %s's greys within %.2f%% of the scene\n", film == Film::Silver ? "Silver" : "Gold", off * 100);
    CHECK(off < .01f);
    for (float v : neutral(film, {0, 1e9f, nan})) CHECK(!(v < 0));
    }

    const auto start = std::chrono::steady_clock::now();
    float keep = 0;
    for (int i = 0; i < 200000; ++i) keep += print(i * 1e-5f, .3f, .1f)[0];
    const std::chrono::duration<double, std::micro> took = std::chrono::steady_clock::now() - start;
    std::printf("  %.2f microseconds a pixel (%.0f)\npaper ok\n", took.count() / 200000, keep);
}
