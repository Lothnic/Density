// liblumencrystal C API: matches the C++ region render and fills the inspection buffers.
#include <vector>
#include "check.h"
#include "crystal_c.h"

int main() {
    lumen_crystal_settings s;
    lumen_crystal_defaults(&s);
    s.stock = 1;
    CHECK(lumen_crystal_layers(&s) == 1);
    int m = lumen_crystal_margin(&s, 4000, 3000);
    CHECK(m > 0);
    const int w = 16, h = 12, scale = 2;
    std::vector<float> in(size_t(w + 2 * m) * (h + 2 * m) * 3, .18f), rgb(size_t(w * h) * scale * scale * 3), rgb2 = rgb;
    std::vector<float> density(size_t(w * h) * scale * scale);
    std::vector<uint8_t> developed(density.size());
    const float box[6] = {2000 * 9, 1500 * 9, 0, 2000 * 9 + 10, 1500 * 9 + 10, 5};
    std::vector<lumen_crystal> crystals(8);
    size_t total = 0;
    CHECK(lumen_crystal_render(&s, 1, 0, 4000, 3000, 2000, 1500, w, h, m, scale, in.data(), rgb.data(),
                               density.data(), developed.data(), box, crystals.data(), crystals.size(), &total) == 0);
    CHECK(lumen_crystal_render(&s, 1, 0, 4000, 3000, 2000, 1500, w, h, m, scale, in.data(), rgb2.data(), nullptr,
                               nullptr, nullptr, nullptr, 0, nullptr) == 0);
    CHECK(rgb == rgb2);
    CHECK(total > crystals.size());  // the list is capped at capacity, total counts every crystal
    CHECK(crystals[0].layer == 0 && crystals[0].z >= 0 && crystals[0].z < 5);
    double sum = 0;
    for (float v : density) sum += v;
    CHECK(sum > 0);
    s.stock = 0;
    s.size = .5;  // colour median 0.285 um x 0.5 is below the 0.2 um clamp: rejected, not silently clamped
    CHECK(lumen_crystal_layers(&s) == -1 && lumen_crystal_error()[0] != 0);
    s.size = 1;
    s.stock = 5;
    CHECK(lumen_crystal_layers(&s) == -1 && lumen_crystal_error()[0] != 0);
    std::puts("PASS crystal_c");
}
