// How fast this card makes crystals: a few batches of a made-up picture, no larger than a photo's, timed one after another.
#include "engine.h"
#include "stage.h"
#include "vulkan.h"
#include <algorithm>
#include <chrono>
#include <cmath>

double enginePace(std::string &error) {
    using namespace film; using Clock = std::chrono::steady_clock;
    try {
        // As in a photo of 24 MP: 6 um a pixel, tiles of 64 pixels, four together. From black to white as the film sees them at 0 stops, half
        // the scene's light. It matters: crystals that develop take up to six times as long as those in the dark.
        constexpr float pitch = 6; constexpr int tile = 64, w = tile * Card::together, h = tile; const Profile &neon = profile(0);
        Field light{w + 8, h + 8, std::vector<Rgb>((size_t)(w + 8) * (h + 8))}; for (int y = 0; y < light.h; y++) for (int x = 0; x < light.w; x++) { const float v = std::exp2(-11 + 10.f * (float)x / (float)light.w); light.px[(size_t)y * light.w + x] = {v, v, v}; }
        Card card; std::vector<double> took; const auto start = Clock::now(); auto last = start; auto since = [&](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
        // A resting card needs a moment to get up to speed, so the later batches count. A slow one is not asked for many.
        while (took.size() < 3 || (since(start) < .25 && took.size() < 400)) {
            while (card.underway() < Card::ahead) card.send(light, neon, pitch, 42, {4, 4, w, h, tile});
            card.receive(); took.push_back(since(last)); last = Clock::now();
        }
        while (card.underway()) card.receive();
        const auto half = took.begin() + (long)took.size() / 2, middle = half + (took.end() - half) / 2; std::nth_element(half, middle, took.end());
        return *middle * (36000. * 24000) / (w * h * pitch * pitch);
    } catch (const std::exception &e) { error = e.what(); return 0; }
}
