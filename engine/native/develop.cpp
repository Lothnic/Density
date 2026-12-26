// Reference: 0x8f35c (settings, order of backends) and 0x926c0 (the job).
#include "develop.h"
#include "crystals_cpu.h"
#include "positive.h"
#include "rows.h"
#include "stage.h"
#include "statistics.h"
#include "vulkan.h"
#include <cmath>
#include <cstring>
#include <future>

namespace film {
namespace {
struct Job {
    const Profile &film; const Settings &settings; const Watch &watch; float pitch, exposure; bool glows; int w = 0, h = 0;
    void say(int percent) const { if (watch.progress && !watch.progress(percent)) throw Interrupted(); }
};

// Scan densities come in from left to right and band by band, the scene's bottom row first. A finished band becomes picture beside the
// work on the next one, so that the card does not wait for it. What goes wrong there is thrown here, with the next band or in end().
class Bands {
    const Job &job; const std::vector<float> &glow; const Positive positive; const int w, h, side;
    std::vector<Rgb> densities, before; std::vector<uint8_t> rgb; int y = 0, x = 0; std::future<void> turning;         // last, so that it ends before what it reads goes
public:
    Bands(const Job &j, const std::vector<float> &glow, int side) : job(j), glow(glow), positive(j.film, j.film.lift + j.settings.lift, j.glows), w(j.w), h(j.h), side(side), densities((size_t)w * side), before(densities.size()), rgb(densities.size() * 3) {}
    int height() const { return std::min(side, h - y); }
    Rgb *at(int column) { return &densities[column]; }
    void add(std::span<const Rgb> scan) { const int rows = height(), wide = (int)scan.size() / rows; for (int r = 0; r < rows; r++) memcpy((void *)&densities[(size_t)r * w + x], &scan[(size_t)r * wide], wide * sizeof(Rgb)); added(wide); }
    void added(int columns) {
        if ((x += columns) != w) return;
        end(); std::swap(densities, before); turning = std::async([this, from = y, n = height()] { finish(from, n); }); y += height(); x = 0;
    }
    void end() { if (turning.valid()) turning.get(); }
private:
    void finish(int from, int n) {
        const Stage stage("- tone and rows");
        eachRow(n, [&](int r, int) {
            const Rgb *d = &before[(size_t)r * w]; for (int c = 0; c < w; c++) if (!std::isfinite(d[c].r) || !std::isfinite(d[c].g) || !std::isfinite(d[c].b)) throw Error("invalid scan");
            positive.row(d, glow.empty() ? nullptr : &glow[(size_t)(from + r) * w], w, &rgb[(size_t)(n - 1 - r) * w * 3]);
        });
        if (job.watch.rows) job.watch.rows(h - from - n, n, rgb.data());
    }
};

// Without a card on the processor. Throws Error if the card fails; then nothing it did is of use.
void run(const Job &job, Field scene, Card *card) {
    const auto pulse = [&] { job.say(8); }; if (card) card->pulse = pulse;        // the card reports more often than once a sum
    Stage spread("spread the light"); const LightPlan plan = planLight(scene.w, scene.h, job.film, job.pitch, job.exposure);
    // Upside down, as in a camera. The card turns the scene on the way and gives back only the blue light that the glow needs.
    std::vector<float> glow; if (job.glows) glow.resize(scene.px.size()); Field light{scene.w, scene.h, {}};
    auto glowing = [&](int y, int rows, const float *blue) { eachRow(rows, [&](int r, int) { const Rgb *from = &scene.px[(size_t)(scene.h - 1 - y - r) * scene.w]; float *to = &glow[(size_t)(y + r) * scene.w]; for (int x = 0; x < scene.w; x++) to[x] = glowStrength(from[x], blue[(size_t)r * scene.w + x], job.exposure); }); };
    if (!card || !card->spread(scene, plan, job.glows ? glowing : std::function<void(int, int, const float *)>())) {
        for (int a = 0, b = scene.h - 1; a < b; a++, b--) std::swap_ranges(&scene.px[(size_t)a * scene.w], &scene.px[(size_t)a * scene.w] + scene.w, &scene.px[(size_t)b * scene.w]);
        light = carryOut(plan, scene, card ? [] {} : std::function<void()>(pulse), card);
        if (job.glows) eachRow(scene.h, [&](int y, int) { for (size_t i = (size_t)y * scene.w, end = i + scene.w; i < end; i++) glow[i] = glowStrength(scene.px[i], light.px[i].b, job.exposure); });
    }
    job.say(9); scene = {}; spread.end();

    std::unique_ptr<Statistics> statistics; if (job.settings.grain == Grain::statistics) { const Stage counting("- average the crystals"); statistics = std::make_unique<Statistics>(job.film, job.pitch); }
    const int w = light.w, h = light.h, side = statistics ? Card::side : std::clamp((int)(384 / job.pitch), 1, Card::side), together = side * (card ? Card::together : 16);
    const Stage grains("crystals and scan"); Bands bands(job, glow, side); const uint32_t seed = (uint32_t)job.settings.seed;
    for (int y = 0; y < h; y += side) for (int x = 0; x < w; x += together) {
        const int rows = std::min(side, h - y), columns = std::min(together, w - x);
        job.say(10 + (int)(((float)(x / side) * (float)rows / (float)((w + side - 1) / side) + (float)y) * 80 / (float)h));
        if (card) { if (card->underway() == Card::ahead) bands.add(card->receive()); const Card::Batch b{x, y, columns, rows, side}; if (statistics) card->sendStatistics(light, job.film, *statistics, seed, b); else card->send(light, job.film, job.pitch, seed, b); continue; }
        eachRow((columns + side - 1) / side, [&](int k, int) { const Tile t{x + k * side, y, std::min(side, columns - k * side), rows}; if (statistics) statisticsTile(light, job.film, *statistics, seed, t, bands.at(t.x), w); else scanTile(light, job.film, job.pitch, seed, t, bands.at(t.x), w, job.settings.grain == Grain::fast); });
        bands.added(columns);
    }
    while (card && card->underway()) bands.add(card->receive());
    bands.end();
    for (int percent = 90; percent <= 96; percent++) if (percent != 91 || !job.film.silver) job.say(percent);
}
}

Render develop(const std::function<Field()> &load, const std::function<std::unique_ptr<Card>()> &start, const Settings &s, const Watch &watch) {
    Render out;
    try {
        const Profile &film = profile(s.stock); Job job{film, s, watch, 0, std::exp2(s.film - 1), s.stock == 1 && s.smoothBlue};
        job.say(2); Stage opening("open the photo"); Field scene = load(); opening.end(); job.say(4);
        const int w = job.w = scene.w, h = job.h = scene.h; job.pitch = std::min(s.gate / (float)std::max(w, h), s.gate * .6666667f / (float)std::min(w, h));
        if (watch.size) watch.size(w, h);
        job.say(6);
        std::string failed;
        if (s.mode != 3) try {
            if (!Card::takes(job.pitch)) throw Error("film pitch outside GPU range");
            Stage starting("wait for the card to start"); const auto card = start(); starting.end(); out.backend = card->name(); run(job, std::move(scene), card.get()); return out;
        } catch (const Error &e) { failed = std::string(" · Vulkan fallback · ") + e.what(); job.say(1); }
        out.backend = "CPU" + failed;
        if (scene.px.empty()) { job.say(2); scene = load(); }
        run(job, std::move(scene), nullptr);
    } catch (const std::exception &e) { out.error = e.what(); }
    return out;
}
}
