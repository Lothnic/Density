// Crystal engine on Vulkan (crystal.comp) against the CPU path: identical crystal counts, developed
// masks and box listings, dye density within 1e-4. Skips without a capable Vulkan device.
// `test_crystal_vk bench` times a 256 x 256 region at 35 mm on a 6000 px frame (docs/crystal.md).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "check.h"
#include "film.h"
#include "film/crystal.h"

static Image input(const CrystalRegion& r) {
    Image im(r.width + 2 * r.margin, r.height + 2 * r.margin);
    for (int y = 0; y < im.height; ++y)
        for (int x = 0; x < im.width; ++x) {
            double gx = r.x - r.margin + x, gy = r.y - r.margin + y;
            float* p = &im.data[(size_t(y) * im.width + x) * 3];
            p[0] = float(.18 + .15 * std::sin(gx * .21));
            p[1] = float(.18 + .15 * std::cos(gy * .17));
            p[2] = float(.1 + .08 * std::sin((gx + gy) * .1));
        }
    return im;
}

static double seconds(const std::chrono::steady_clock::time_point& t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

static void same(const char* label, const CrystalStock& stock, const CrystalSettings& s, int fullW, int fullH,
                 CrystalRegion r, bool box) {
    r.margin = crystalMargin(stock, s, fullW, fullH);
    Image in = input(r);
    CrystalInspect c, g;
    if (box) {
        const double pitch = s.gate * 1000 / std::max(fullW, fullH);
        const float b[6] = {float(r.x * pitch + 3), float(r.y * pitch + 3), 0, float(r.x * pitch + 23),
                            float(r.y * pitch + 23), 12};
        std::memcpy(c.box, b, sizeof b);
        std::memcpy(g.box, b, sizeof b);
    }
    Image oc = renderRegion(stock, s, 7, 3, fullW, fullH, r, in, &c, CrystalDevice::Cpu);
    Image og = renderRegion(stock, s, 7, 3, fullW, fullH, r, in, &g, CrystalDevice::Vulkan);
    std::printf("%s\n", label);
    for (size_t L = 0; L < stock.layers.size(); ++L)
        std::printf("  layer %zu: %llu crystals, %llu latent, %llu developed\n", L, (unsigned long long)c.counts[L * 3],
                    (unsigned long long)c.counts[L * 3 + 1], (unsigned long long)c.counts[L * 3 + 2]);
    CHECK(c.counts == g.counts && c.counts[0] > 0);
    CHECK(c.developed == g.developed);
    CHECK(c.total == g.total && c.crystals.size() == g.crystals.size());
    CHECK(c.crystals.empty() || std::memcmp(c.crystals.data(), g.crystals.data(), c.crystals.size() * sizeof(Crystal)) == 0);
    double worst = 0;
    for (size_t i = 0; i < c.density.size(); ++i) worst = std::max(worst, double(std::fabs(c.density[i] - g.density[i])));
    std::printf("  density max abs %.3g\n", worst);
    CHECK(worst <= 1e-4);
    CHECK(compare(oc, og, "  sRGB").max <= 1e-4);
}

int main(int argc, char** argv) {
    const CrystalStock colour = colourStock(), mono = monoStock();
    try {
        CrystalRegion probe{0, 0, 1, 1, crystalMargin(colour, {}, 64, 64), 1};
        renderRegion(colour, {}, 1, 0, 64, 64, probe, Image(probe.width + 2 * probe.margin, probe.height + 2 * probe.margin),
                     nullptr, CrystalDevice::Vulkan);
    } catch (const std::exception& e) {
        std::printf("SKIP crystal_vk: %s\n", e.what());
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "bench") == 0) {
        CrystalSettings s;
        s.gate = 35;
        CrystalRegion r{2872, 1872, 256, 256, crystalMargin(colour, s, 6000, 4000), 1};
        Image in = input(r);
        CrystalInspect counts;
        renderRegion(colour, s, 1, 0, 6000, 4000, r, in, &counts, CrystalDevice::Vulkan);  // warm up
        unsigned long long total = 0;
        for (size_t i = 0; i < counts.counts.size(); i += 3) total += counts.counts[i];
        std::printf("256 x 256 at 35 mm on 6000 px (%.2f um pixels): %llu crystals centred in the region\n", 35000. / 6000,
                    total);
        auto t = std::chrono::steady_clock::now();
        const int runs = 10;
        for (int i = 0; i < runs; ++i) renderRegion(colour, s, 1, 0, 6000, 4000, r, in, nullptr, CrystalDevice::Vulkan);
        double gpu = seconds(t) / runs;
        t = std::chrono::steady_clock::now();
        renderRegion(colour, s, 1, 0, 6000, 4000, r, in, nullptr, CrystalDevice::Cpu);
        double cpu = seconds(t);
        std::printf("  Vulkan %.1f ms, CPU %.1f ms (x%.0f)\n", gpu * 1e3, cpu * 1e3, cpu / gpu);
        return 0;
    }
    CrystalSettings s;
    s.halo = .5;
    same("colour, halation, 36 mm on 4000 px, scale 1", colour, s, 4000, 3000, {1000, 800, 48, 32, 0, 1}, true);
    same("colour, microscope scale 8", colour, s, 4000, 3000, {1500, 900, 8, 6, 0, 8}, true);
    CrystalSettings push;
    push.push = 2, push.ev = -1, push.time = 80;
    same("colour, pushed 2 stops", colour, push, 6000, 4000, {3000, 2000, 32, 24, 0, 2}, false);
    same("mono, at the frame corner", mono, {}, 4000, 3000, {0, 0, 40, 30, 0, 1}, true);
    // The photo path: both devices agree, and the tiles leave no seams (a crop is cut differently).
    {
        const int w = 90, h = 60;
        const double pitch = 6;
        const auto field = [](int width, int height, int x0, int y0) {
            std::vector<float> e(size_t(width) * height * 3);
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                    for (int c = 0; c < 3; ++c)
                        e[(size_t(y) * width + x) * 3 + c] = float(.0724 * std::exp2(3 * std::sin((x + x0) * .4 + c) * std::cos((y + y0) * .3)));
            return e;
        };
        Image cpu(w, h), gpu(w, h), large(600, 400), crop(131, 97);
        const uint64_t a = addEveryCrystal(cpu, field(w, h, 0, 0), push, 5, 1, 300, 200, pitch, 1, {}, CrystalDevice::Cpu);
        const uint64_t b = addEveryCrystal(gpu, field(w, h, 0, 0), push, 5, 1, 300, 200, pitch, 1, {}, CrystalDevice::Vulkan);
        std::printf("photo: %llu crystals\n", (unsigned long long)a);
        CHECK(a == b);
        CHECK(compare(cpu, gpu, "  noise CPU vs GPU").max <= 1e-4);
        addEveryCrystal(large, field(600, 400, 0, 0), push, 5, 1, 300, 200, pitch, 1, {}, CrystalDevice::Vulkan);
        addEveryCrystal(crop, field(131, 97, 211, 143), push, 5, 1, 511, 343, pitch, 1, {}, CrystalDevice::Vulkan);
        const int edge = crystalBorder(push, pitch);  // the crop knows no light beyond its own
        for (int y = edge; y < 97 - edge; ++y)
            for (int x = edge; x < 131 - edge; ++x)
                for (int c = 0; c < 3; ++c)
                    CHECK(crop.data[(size_t(y) * 131 + x) * 3 + c] == large.data[(size_t(y + 143) * 600 + x + 211) * 3 + c]);
    }
#ifdef WITH_VULKAN
    // A driver that loses the card: the tile starts again on a new device and is the same. Five times in a row are an error.
    {
        const CrystalRegion r{100, 100, 32, 24, crystalMargin(colour, s, 4000, 3000), 1};
        const Image in = input(r);
        const auto region = [&] { return renderRegion(colour, s, 7, 3, 4000, 3000, r, in, nullptr, CrystalDevice::Vulkan).data; };
        const auto calm = region();
        const auto t = std::chrono::steady_clock::now();
        loseDevice(2);
        CHECK(region() == calm);
        std::printf("card lost twice: the same tile %.1f s later\n", seconds(t));
        loseDevice(5);
        bool said = false;
        try { region(); } catch (const std::runtime_error& e) { said = std::strstr(e.what(), "stopped answering"); }
        CHECK(said && region() == calm);
    }
#endif
    std::puts("PASS crystal_vk");
}
