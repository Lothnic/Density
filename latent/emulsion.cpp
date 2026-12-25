#include "emulsion.h"
#include <algorithm>
#include <cmath>
#include "exposure.h"

namespace latent {
// All the light that comes back through the base, as physics has it (core/film/glow.cpp): much under Silver, a trace
// under Gold's anti-halation layer (docs/gold.md).
static constexpr double halo = 1;

gold::RenderOptions exposure(const Shot& s, bool glow) {
    check(s.recipe);
    gold::RenderOptions o;
    o.film = &stock(s.recipe.film);
    o.ev = s.meter + s.recipe.exposure;
    o.gate = gate(s.recipe.format);
    o.push = s.recipe.push;
    o.seed = s.seed;
    o.kelvin = s.kelvin;
    o.white = s.white;
    if (glow) o.halo = halo;
    return o;
}

Image develop(Image linear, const Shot& shot, const CrystalWatch& watch, bool cpu) {
    if (guest(shot.recipe.film)) throw std::invalid_argument("Density doesn't develop this film itself");
    gold::RenderOptions o = exposure(shot, true);
    const CrystalWatch quiet = [](const CrystalProgress&) {};
    o.grain = 1, o.crystalGrain = true;
    o.everyCrystal = watch ? &watch : &quiet;
    o.device = cpu ? CrystalDevice::Cpu : CrystalDevice::Vulkan;
    return gold::negative(std::move(linear), o);
}

Image sketch(const Image& linear, const Shot& shot) { return gold::negative(linear, exposure(shot, false)); }

Image proof(const Image& linear, const Shot& shot) {
    Image out = sketch(linear, shot);
#pragma omp parallel for schedule(guided)
    for (size_t p = 0; p < out.data.size() / 3; ++p) {
        float* v = &out.data[p * 3];
        const Film film = shot.recipe.film;
        const Vec3 light = paper(film, printLight(film, {v[0], v[1], v[2]}));
        for (int c = 0; c < 3; ++c) v[c] = gold::encode(light[c]);
    }
    return out;
}

Vec3 printLight(Film film, const Vec3& density) { return neutral(film, gold::printLight(density, stock(film))); }

Vec3 lightTable(Film film, const Vec3& density, bool grey) {
    Vec3 v;  // a guest's stored picture runs to 1, as dark as half a real negative
    for (int c = 0; c < 3; ++c) v[c] = std::pow(10.f, -((grey ? .35f : stock(film).base[c]) + std::max(density[c], 0.f) * (guest(film) ? 1.8f : 1.f)));
    return v;
}

float encode(float v) { return gold::encode(v); }
float decode(float v) { return gold::decode(v); }

}  // namespace latent
