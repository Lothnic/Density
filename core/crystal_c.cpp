#include "crystal_c.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include "film/crystal.h"

static_assert(sizeof(lumen_crystal) == sizeof(Crystal), "lumen_crystal mirrors Crystal");

namespace {
thread_local std::string error;

// ponytail: calibrated stocks cached forever by (stock, size); a handful of entries in practice.
const CrystalStock& stock(const lumen_crystal_settings* s) {
    static std::mutex lock;
    static std::map<std::pair<int, double>, CrystalStock> cache;
    if (s->stock != 0 && s->stock != 1) throw std::invalid_argument("stock must be 0 (colour) or 1 (mono)");
    if (!(s->size >= .1 && s->size <= 4)) throw std::invalid_argument("size must be within 0.1..4");
    std::lock_guard<std::mutex> hold(lock);
    auto key = std::make_pair(s->stock, s->size);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    CrystalStock c = s->stock ? monoStock() : colourStock();
    if (s->size != 1) {
        // The engine clamps every diameter to 0.2-2 um, so a median outside it would pile the
        // population onto the clamp and stop responding to size.
        const auto check = [&](float diameter) {
            if (diameter * s->size < .2 || diameter * s->size > 2)
                throw std::invalid_argument("size puts a layer's median diameter outside the simulated 0.2-2 um");
        };
        for (const auto& l : c.layers) {
            if (l.parts.empty()) check(l.diameter);
            for (const auto& p : l.parts) check(p.diameter);
        }
        scaleCrystals(c, s->size);
    }
    return cache.emplace(key, std::move(c)).first->second;
}

CrystalSettings convert(const lumen_crystal_settings* s) {
    CrystalSettings c;
    c.ev = s->ev, c.kelvin = s->kelvin, c.time = s->time, c.temp = s->temp;
    c.push = s->push, c.halo = s->halo, c.gate = s->gate;
    return c;
}

template <class F>
int guard(F f) {
    try {
        return f();
    } catch (const std::exception& e) {
        error = e.what();
        return -1;
    }
}
}  // namespace

extern "C" {

void lumen_crystal_defaults(lumen_crystal_settings* s) {
    CrystalSettings c;
    *s = {0, 1, c.ev, c.kelvin, c.time, c.temp, c.push, c.halo, c.gate};
}

const char* lumen_crystal_error(void) { return error.c_str(); }

int lumen_crystal_layers(const lumen_crystal_settings* s) {
    return guard([&] { return int(stock(s).layers.size()); });
}

int lumen_crystal_margin(const lumen_crystal_settings* s, int full_width, int full_height) {
    return guard([&] { return crystalMargin(stock(s), convert(s), full_width, full_height); });
}

int lumen_crystal_render(const lumen_crystal_settings* s, uint32_t seed, int frame, int full_width,
                         int full_height, int x, int y, int width, int height, int margin, int scale,
                         const float* linear, float* rgb, float* density, uint8_t* developed,
                         const float* box, lumen_crystal* crystals, size_t capacity, size_t* total) {
    return guard([&] {
        if (!s || !linear || !rgb) throw std::invalid_argument("settings, linear and rgb are required");
        if (width <= 0 || height <= 0 || margin < 0 || scale < 1) throw std::invalid_argument("Invalid crystal region");
        const CrystalStock& c = stock(s);
        Image in(width + 2 * margin, height + 2 * margin);
        std::memcpy(in.data.data(), linear, in.data.size() * sizeof(float));
        CrystalRegion r{x, y, width, height, margin, scale};
        CrystalInspect inspect;
        bool inspecting = density || developed || (box && crystals);
        if (box && crystals) {
            std::copy(box, box + 6, inspect.box);
            inspect.limit = capacity;
        }
        Image out = renderRegion(c, convert(s), seed, frame, full_width, full_height, r, in,
                                 inspecting ? &inspect : nullptr);
        std::memcpy(rgb, out.data.data(), out.data.size() * sizeof(float));
        if (density) std::copy(inspect.density.begin(), inspect.density.end(), density);
        if (developed) std::copy(inspect.developed.begin(), inspect.developed.end(), developed);
        if (box && crystals) std::memcpy(crystals, inspect.crystals.data(), inspect.crystals.size() * sizeof(Crystal));
        if (total) *total = inspect.total;
        return 0;
    });
}
}
