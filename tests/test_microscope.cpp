// Microscope (api/microscope.cpp): a region picked in a full frame renders exactly as the crystal engine
// does with the frame seed, full-image coordinates and its margin; inspection views come from the
// engine's buffers; listing limits; 1.0 inspector compare/difference.
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include "check.h"
#include "microscope.h"

constexpr int fullW = 1600, fullH = 1200;  // 36 mm gate: 22.5 um image pixels

static Image frame() {
    Image im(fullW, fullH);
    for (int y = 0; y < fullH; ++y)
        for (int x = 0; x < fullW; ++x) {
            float* p = &im.data[(size_t(y) * fullW + x) * 3];
            p[0] = float(.18 + .15 * std::sin(x * .21));
            p[1] = float(.18 + .15 * std::cos(y * .17));
            p[2] = float(.1 + .08 * std::sin((x + y) * .1));
        }
    return im;
}

static Image crop(const Image& f, const CrystalRegion& r) {
    Image out(r.width + 2 * r.margin, r.height + 2 * r.margin);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x)
            for (int c = 0; c < 3; ++c)
                out.data[(size_t(y) * out.width + x) * 3 + c] =
                    f.data[(size_t(r.y - r.margin + y) * fullW + r.x - r.margin + x) * 3 + c];
    return out;
}

int main() {
    const Image full = frame();
    const Settings grade({{"Halation", 30}, {"Seed", 5}, {"Exposure", 5}});

    std::puts("grade -> crystal settings");
    const CrystalSettings cs = crystalSettings(grade);
    CHECK(cs.ev == .5 && cs.kelvin == 6500 && cs.time == 100 && cs.temp == 38 && cs.gate == 36);
    CHECK(std::fabs(cs.halo - .3 * (1 - defaultValue("AH backing") / 100)) < 1e-12);
    CHECK(crystalSettings(Settings({{"Gauge", 1}, {"Push pull", 1}})).gate == 24);
    CHECK(crystalSettings(Settings({{"Push pull", 1}})).push == 1);
    CHECK(!crystalStockFor(grade).mono && crystalStockFor(Settings({{"profile.is_bw", 1}})).mono);

    std::puts("region render equals the crystal engine");
    MicroscopeRequest r;
    r.linear = std::make_shared<Image>(full);
    r.fullWidth = fullW;
    r.fullHeight = fullH;
    r.region = {700, 500, 4, 4, 0, 4};
    r.grade = grade;
    r.frame = 2;
    r.device = CrystalDevice::Cpu;
    const MicroscopeResult a = inspect(r);
    CrystalRegion region = r.region;
    region.margin = crystalMargin(crystalStockFor(grade), cs, fullW, fullH);
    CHECK(region.margin > 4);  // halation reach included
    CrystalInspect ref;
    const Image engine = renderRegion(crystalStockFor(grade), cs, 3481 + 5, 2, fullW, fullH, region, crop(full, region), &ref,
                                      CrystalDevice::Cpu);
    CHECK(compare(a.image, engine, "region vs engine").max == 0);
    CHECK(a.inspect.counts == ref.counts && a.inspect.density == ref.density && a.inspect.developed == ref.developed);
    CHECK(a.device == "CPU" && a.inspect.crystals.empty());  // no box: nothing listed
    // A pre-cropped input (region + margin) gives the same pixels.
    MicroscopeRequest pre = r;
    pre.linear = std::make_shared<Image>(crop(full, region));
    pre.region = region;
    CHECK(compare(inspect(pre).image, engine, "pre-cropped").max == 0);
    // Auto picks a device and names it; the pixels stay within the CPU/Vulkan parity bounds.
    MicroscopeRequest autoDev = r;
    autoDev.device = CrystalDevice::Auto;
    const MicroscopeResult b = inspect(autoDev);
    std::printf("  auto device: %s\n", b.device.c_str());
    CHECK(compare(b.image, engine, "auto device").max < 1e-4 && b.inspect.counts == ref.counts);

    std::puts("inspection views");
    MicroscopeRequest d = r;
    d.mode = MicroscopeMode::Density;
    d.layer = 1;
    const MicroscopeResult dens = inspect(d);
    const size_t n = size_t(dens.image.width) * dens.image.height;
    CHECK(dens.image.width == 16 && dens.image.height == 16);
    for (size_t i = 0; i < n; ++i)
        CHECK(std::fabs(dens.image.data[i * 3] - std::fmin(1.f, ref.density[n + i] / crystalStockFor(grade).layers[1].dmax)) < 1e-6);
    d.mode = MicroscopeMode::Developed;
    d.layer = 2;
    const MicroscopeResult dev = inspect(d);
    for (size_t i = 0; i < n; ++i) CHECK(dev.image.data[i * 3 + 1] == float(ref.developed[i] >> 2 & 1));
    d.layer = 3;
    bool threw = false;
    try { inspect(d); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    std::puts("crystal listing and limits");
    MicroscopeRequest c = r;
    c.mode = MicroscopeMode::Crystals;
    const MicroscopeResult listed = inspect(c);
    CHECK(compare(listed.image, engine, "crystals photo").max == 0);
    const float* box = listed.inspect.box;
    CHECK(box[3] - box[0] == 8 && box[4] - box[1] == 8 && box[5] == 11);  // default: 8 um square, every layer
    CHECK(listed.inspect.total > 1000 && listed.inspect.crystals.size() == listed.inspect.total);
    for (const Crystal& k : listed.inspect.crystals)
        CHECK(k.x >= box[0] && k.x < box[3] && k.y >= box[1] && k.y < box[4] && k.layer < 3);
    std::printf("  default box: %zu crystals\n", listed.inspect.total);
    c.limit = 500;
    const float wide[6] = {700 * 22.5f, 500 * 22.5f, 0, 704 * 22.5f, 504 * 22.5f, 11};
    std::copy_n(wide, 6, c.box);
    const MicroscopeResult capped = inspect(c);
    CHECK(capped.inspect.crystals.size() == 500 && capped.inspect.total > 100000);
    std::printf("  region box: %zu listed of %zu\n", capped.inspect.crystals.size(), capped.inspect.total);

    std::puts("statistical model and region at the frame corner");
    MicroscopeRequest s = r;
    s.mode = MicroscopeMode::Statistical;
    const MicroscopeResult stat = inspect(s);
    CHECK(stat.image.width == 16 && stat.image.height == 16);
    // Two draws of the grain agree in the mean over an area large enough to average it out.
    s.region.width = s.region.height = 48, s.region.scale = 1;
    const MicroscopeResult area = inspect(s);
    s.mode = MicroscopeMode::Render;
    const MicroscopeResult drawn = inspect(s);
    double ms = 0, me = 0;
    for (size_t i = 0; i < area.image.data.size(); ++i) ms += area.image.data[i], me += drawn.image.data[i];
    std::printf("  mean of two draws: %.4f %.4f\n", ms / double(area.image.data.size()), me / double(area.image.data.size()));
    CHECK(std::fabs(ms - me) / double(area.image.data.size()) < .01);
    MicroscopeRequest corner = r;
    corner.region = {0, 0, 2, 2, 0, 4};
    CHECK(inspect(corner).image.width == 8);

    std::puts("grain compare and difference (1.0 inspector)");
    MicroscopeRequest g = r;
    g.region = {700, 500, 12, 10, 0, 2};
    g.grade = Settings({{"Physical", 1}, {"Grain", 60}, {"Seed", 5}});
    g.mode = MicroscopeMode::Compare;
    const MicroscopeResult pair = inspect(g);
    CHECK(pair.image.width == 48 && pair.image.height == 20);
    g.mode = MicroscopeMode::Difference;
    const MicroscopeResult diff = inspect(g);
    CHECK(diff.image.width == 24 && diff.image.height == 20);
    int changed = 0;
    for (size_t i = 0; i < diff.image.data.size(); ++i) {
        const int y = int(i / 3 / 24), x = int(i / 3 % 24), c3 = int(i % 3);
        const float a8 = std::round(std::clamp(pair.image.data[(size_t(y) * 48 + x) * 3 + c3], 0.f, 1.f) * 255);
        const float b8 = std::round(std::clamp(pair.image.data[(size_t(y) * 48 + 24 + x) * 3 + c3], 0.f, 1.f) * 255);
        CHECK(diff.image.data[i] == std::clamp(128 + 8 * (b8 - a8), 0.f, 255.f) / 255);
        changed += diff.image.data[i] != 128.f / 255;
    }
    CHECK(changed > 100);
    g.grade = g.grade.with("Grain", 0);
    for (float v : inspect(g).image.data) CHECK(v == 128.f / 255);  // no grain: middle grey everywhere
    std::puts("PASS microscope");
}
