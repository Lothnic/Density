// Is the light that the card spreads by itself (light_card.cpp) the light that comes out in blocks, bit by bit? And which light is that?
//   make -C engine/native light-test && engine/build/native/light-test [--large] [PHOTO]
// Prints a line for each scene with a hash of the light, so two versions of the renderer can be held side by side. 0: all alike.
#include "dng.h"
#include "vulkan.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
using namespace film;

static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static uint64_t hash(const Field &f) {                      // FNV-1a over red, green, blue; alpha does not matter
    uint64_t h = 0xcbf29ce484222325; for (const Rgb &p : f.px) for (float v : {p.r, p.g, p.b}) { uint32_t b; memcpy(&b, &v, 4); h = (h ^ b) * 0x100000001b3; } return h;
}
static Field flipped(Field f) { for (int a = 0, b = f.h - 1; a < b; a++, b--) std::swap_ranges(&f.px[(size_t)a * f.w], &f.px[(size_t)a * f.w] + f.w, &f.px[(size_t)b * f.w]); return f; }

enum Kind { noise, points, lamps, tiny }; static const char *kinds[] = {"noise", "points", "lamps", "tiny"};
static Field made(int w, int h, Kind kind) {
    Field f{w, h, std::vector<Rgb>((size_t)w * h)}; std::mt19937 dice(w * 31 + h * 7 + kind); std::uniform_real_distribution<float> even(0, 1), around(-.01f, 1);
    if (kind == noise) for (auto &p : f.px) p = {around(dice), around(dice), around(dice)};
    if (kind == points) for (int i = 0; i < 1 + w * h / 5000; i++) f.px[dice() % f.px.size()] = {even(dice) * 100, even(dice) * 100, even(dice) * 100};       // black, exactly 0, between them
    if (kind == lamps) for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { const float g = .002f + .1f * (float)x / (float)w, l = x / 97 % 5 == 2 && y / 61 % 4 == 1 ? 6 : 0; f.px[(size_t)y * w + x] = {g + l, g * .8f + l * .7f, g * .5f + l * .3f}; }
    if (kind == tiny) for (auto &p : f.px) p = {std::ldexp(even(dice), -(int)(dice() % 150)), std::ldexp(even(dice), -(int)(dice() % 150)), 0};                     // down to numbers a card may take for 0
    return f;
}

int main(int n, char **a) {
    bool large = false; const char *photo = nullptr; for (int i = 1; i < n; i++) if (!strcmp(a[i], "--large")) large = true; else photo = a[i];
    int wrong = 0, others = 0; Card card; printf("%s\n", card.name().c_str());
    auto test = [&](const Field &scene, const char *name, int stock, float pitch, float stops, bool mayBeTiny = false) {
        const float exposure = std::exp2(stops - 1); const Field turned = flipped(scene); double t = now(); const Field want = transport(turned, profile(stock), pitch, exposure, [] {}, &card); const double blocks = now() - t;
        printf("film %d  %5d x %-5d %-7s pitch %6.2f stops %+.0f  %016lx  blocks %.3f s", stock, scene.w, scene.h, name, pitch, stops, hash(want), blocks);
#ifndef ONLY_BLOCKS
        std::vector<float> blue(scene.px.size()); t = now(); const bool did = card.spread(scene, planLight(scene.w, scene.h, profile(stock), pitch, exposure), [&](int y, int rows, const float *p) { memcpy(&blue[(size_t)y * scene.w], p, (size_t)rows * scene.w * 4); });
        const double whole = now() - t; if (!did) { printf("  not on this card\n"); wrong++; return; }
        const Field got = card.light(); size_t differ = 0; double most = 0;
        for (size_t i = 0; i < want.px.size(); i++) { if (memcmp(&want.px[i], &got.px[i], 12)) { differ++; for (auto c : {&Rgb::r, &Rgb::g, &Rgb::b}) most = std::max(most, (double)std::abs(want.px[i].*c - got.px[i].*c)); } if (memcmp(&blue[i], &got.px[i].b, 4)) wrong++; }
        printf("  card %.3f s  %s", whole, differ ? "" : "same"); if (differ) printf("%zu pixels differ, by %g at most", differ, most), (mayBeTiny && most < 1e-37 ? others : wrong)++;
#endif
        printf("\n"); fflush(stdout);
    };
    if (photo) {
        Raw from{photo, {}}; if (lookAt(photo) == Original::otherRaw) if (const std::string why = wrapAsDng(photo, from.made); !why.empty()) { puts(why.c_str()); return 1; }
        const Field scene = loadScene(from, true, 52000000);
        for (int stock = 0; stock < 3; stock++) test(scene, "photo", stock, std::min(36000.f / (float)std::max(scene.w, scene.h), 24000.f / (float)std::min(scene.w, scene.h)), 0);
        return wrong != 0;
    }
    if (large) { for (int stock = 0; stock < 3; stock++) test(made(8800, 5900, lamps), "lamps", stock, 36000.f / 8800, 0); return wrong != 0; }
    for (int stock = 0; stock < 3; stock++) {
        for (auto [w, h] : {std::pair{1, 1}, {2, 3}, {1, 70}, {301, 1}, {17, 34}, {97, 95}, {640, 427}, {1025, 33}, {1500, 1001}, {1000, 1501}}) for (Kind k : {noise, points, lamps}) test(made(w, h, k), kinds[k], stock, std::min(36000.f / std::max(w, h), 24000.f / std::min(w, h)) > 384 ? 100.f : 36000.f / std::max(w, h), 0);
        for (float pitch : {4.f, 6.1f, 9.7f, 23.f, 60.f, 384.f}) test(made(801, 603, noise), "noise", stock, pitch, 2), test(made(801, 603, points), "points", stock, pitch, -4);
        test(made(640, 427, tiny), "tiny", stock, 20, 0, true);
    }
    if (others) printf("%d scenes differ only below 1e-37, where a card may take numbers for 0\n", others);
    return wrong != 0;
}
