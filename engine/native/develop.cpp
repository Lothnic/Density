// Reference: 0x8f35c (settings, order of backends) and 0x926c0 (the job).
#include "develop.h"
#include "crystals_cpu.h"
#include "positive.h"
#include "rows.h"
#include "vulkan.h"
#include <cmath>
#include <cstring>
#include <memory>

namespace film {
namespace {
struct Job {
    const Profile &film; const Settings &settings; float pitch, exposure; bool glows;
    const std::string &folder; const std::function<bool(int)> &progress; Picture &picture;
    void say(int percent) const { if (progress && !progress(percent)) throw Interrupted(); }
};

// Scan densities come in from left to right and band by band, the scene's bottom row first. A finished band becomes picture:
// linear floats for a file that others may read while it grows, 8 bits for the result.
class Bands {
    const Job &job; const std::vector<float> &glow; const Positive positive; const int w, h, side;
    std::vector<Rgb> densities; std::vector<float> rows; std::unique_ptr<FILE, int (*)(FILE *)> file; int y = 0, x = 0;
public:
    Bands(const Job &j, const std::vector<float> &glow, int side) : job(j), glow(glow), positive(j.film, j.film.lift + j.settings.lift, j.glows), w(j.picture.w), h(j.picture.h), side(side), densities((size_t)w * side), rows(densities.size() * 3),
        file(fopen((j.folder + "/density-raw2.tmp").c_str(), "wb"), fclose) { if (!file) throw std::runtime_error("Cannot save progress"); }
    int height() const { return std::min(side, h - y); }
    Rgb *at(int column) { return &densities[column]; }
    void add(std::span<const Rgb> scan) { const int rows = height(), wide = (int)scan.size() / rows; for (int r = 0; r < rows; r++) memcpy((void *)&densities[(size_t)r * w + x], &scan[(size_t)r * wide], wide * sizeof(Rgb)); added(wide); }
    void added(int columns) { if ((x += columns) == w) finish(); }
private:
    void finish() {
        const int n = height();
        for (const Rgb *p = densities.data(), *end = p + (size_t)n * w; p < end; p++) if (!std::isfinite(p->r) || !std::isfinite(p->g) || !std::isfinite(p->b)) throw Error("invalid scan");
        eachRow(n, [&](int r, int) {
            const Rgb *from = &densities[(size_t)r * w]; float *light = &rows[(size_t)r * w * 3]; uint32_t *out = &job.picture.px[(size_t)(h - 1 - y - r) * w];
            for (int c = 0; c < w; c++, light += 3) {
                const Rgb p = positive(from[c], glow.empty() ? 0 : glow[(size_t)(y + r) * w + c]); light[0] = p.r; light[1] = p.g; light[2] = p.b;
                out[c] = displayByte(p.r) | displayByte(p.g) << 8 | displayByte(p.b) << 16 | 255u << 24;
            }
        });
        const size_t count = (size_t)n * w * 3; if (fwrite(rows.data(), 4, count, file.get()) != count || fflush(file.get())) throw std::runtime_error("Could not save scan. Check remaining storage.");
        y += n; x = 0;
    }
};

// Without a card on the processor. Throws Error if the card fails; then nothing it did is of use.
void run(const Job &job, Field scene, Card *card) {
    for (int a = 0, b = scene.h - 1; a < b; a++, b--) std::swap_ranges(&scene.px[(size_t)a * scene.w], &scene.px[(size_t)a * scene.w] + scene.w, &scene.px[(size_t)b * scene.w]);      // upside down, as in a camera
    const auto pulse = [&] { job.say(8); }; if (card) card->pulse = pulse;        // the card reports more often than once a sum
    const Field light = transport(scene, job.film, job.pitch, job.exposure, card ? [] {} : std::function<void()>(pulse), card);
    job.say(9);
    std::vector<float> glow;
    if (job.glows) { glow.resize(scene.px.size()); eachRow(scene.h, [&](int y, int) { for (size_t i = (size_t)y * scene.w, end = i + scene.w; i < end; i++) glow[i] = glowStrength(scene.px[i], light.px[i].b, job.exposure); }); }
    scene = {};

    const int w = light.w, h = light.h, side = std::clamp((int)(384 / job.pitch), 1, Card::side), together = side * (card ? Card::together : 16);
    Bands bands(job, glow, side); const uint32_t seed = (uint32_t)job.settings.seed;
    for (int y = 0; y < h; y += side) for (int x = 0; x < w; x += together) {
        const int rows = std::min(side, h - y), columns = std::min(together, w - x);
        job.say(10 + (int)(((float)(x / side) * (float)rows / (float)((w + side - 1) / side) + (float)y) * 80 / (float)h));
        if (card) { if (card->underway() == Card::ahead) bands.add(card->receive()); card->send(light, job.film, job.pitch, seed, {x, y, columns, rows, side}); continue; }
        eachRow((columns + side - 1) / side, [&](int k, int) { const Tile t{x + k * side, y, std::min(side, columns - k * side), rows}; scanTile(light, job.film, job.pitch, seed, t, bands.at(t.x), w); });
        bands.added(columns);
    }
    while (card && card->underway()) bands.add(card->receive());
    for (int percent = 90; percent <= 96; percent++) if (percent != 91 || !job.film.silver) job.say(percent);
}
}

Render develop(const std::function<Field()> &load, const std::string &folder, const Settings &s, const std::function<bool(int)> &progress, const std::function<void(int, int)> &size) {
    Render out;
    try {
        const Profile &film = profile(s.stock); Job job{film, s, 0, std::exp2(s.film - 1), s.stock == 1 && s.smoothBlue, folder, progress, out.picture};
        job.say(2); Field scene = load(); job.say(4);
        const int w = scene.w, h = scene.h; job.pitch = std::min(s.gate / (float)std::max(w, h), s.gate * .6666667f / (float)std::min(w, h));
        out.picture = {w, h, std::vector<uint32_t>((size_t)w * h)}; if (size) size(w, h);
        job.say(6);
        std::string failed;
        if (s.mode != 3) try {
            if (!Card::takes(job.pitch)) throw Error("film pitch outside GPU range");
            Card card; out.backend = card.name(); run(job, std::move(scene), &card); return out;
        } catch (const Error &e) { failed = std::string(" · Vulkan fallback · ") + e.what(); job.say(1); }
        out.backend = "CPU" + failed;
        if (scene.px.empty()) { job.say(2); scene = load(); }
        run(job, std::move(scene), nullptr);
    } catch (const std::exception &e) { out.error = e.what(); out.picture = {}; }
    return out;
}

Render develop(Field scene, const std::string &folder, const Settings &s, const std::function<bool(int)> &progress, const std::function<void(int, int)> &size) {
    return develop([&] { return scene; }, folder, s, progress, size);
}
}
