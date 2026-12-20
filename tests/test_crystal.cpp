// Crystal engine (core/film/crystal.*): reproducibility, tiling, density curve, fog, granularity,
// mono path and measurement normalisation. No 1.0 reference exists: these are model properties.
#include <cmath>
#include <cstdio>
#include <random>
#include "check.h"
#include "film/crystal.h"

constexpr int fullW = 4000, fullH = 3000;  // 36 mm gate: 9 um image pixels

// Linear RGB of the full frame at image pixel (x, y): a smooth coloured pattern.
static Image input(const CrystalRegion& r, double gain = 1) {
    Image im(r.width + 2 * r.margin, r.height + 2 * r.margin);
    for (int y = 0; y < im.height; ++y)
        for (int x = 0; x < im.width; ++x) {
            double gx = r.x - r.margin + x, gy = r.y - r.margin + y;
            float* p = &im.data[(size_t(y) * im.width + x) * 3];
            p[0] = float(gain * (.18 + .15 * std::sin(gx * .21)));
            p[1] = float(gain * (.18 + .15 * std::cos(gy * .17)));
            p[2] = float(gain * (.1 + .08 * std::sin((gx + gy) * .1)));
        }
    return im;
}

static double mean(const std::vector<float>& v, size_t from, size_t n) {
    double s = 0;
    for (size_t i = from; i < from + n; ++i) s += v[i];
    return s / double(n);
}

int main() {
    const CrystalStock colour = colourStock(), mono = monoStock();
    CrystalSettings s;
    s.halo = .5;
    const int margin = crystalMargin(colour, s, fullW, fullH);

    std::puts("reproducibility and tiling");
    CrystalRegion a{1000, 800, 24, 16, margin, 2}, b{1010, 804, 30, 20, margin, 2};
    CrystalInspect ia, ib;
    Image ra = renderRegion(colour, s, 7, 3, fullW, fullH, a, input(a), &ia);
    Image again = renderRegion(colour, s, 7, 3, fullW, fullH, a, input(a));
    CHECK(ra.data == again.data);
    Image rb = renderRegion(colour, s, 7, 3, fullW, fullH, b, input(b), &ib);
    size_t overlap = 0;
    for (int y = b.y * 2; y < (a.y + a.height) * 2; ++y)
        for (int x = b.x * 2; x < (a.x + a.width) * 2; ++x) {
            size_t pa = size_t(y - a.y * 2) * ra.width + (x - a.x * 2), pb = size_t(y - b.y * 2) * rb.width + (x - b.x * 2);
            for (int c = 0; c < 3; ++c) CHECK(ra.data[pa * 3 + c] == rb.data[pb * 3 + c]);
            for (int L = 0; L < 3; ++L)
                CHECK(ia.density[L * ra.width * ra.height + pa] == ib.density[L * rb.width * rb.height + pb]);
            CHECK(ia.developed[pa] == ib.developed[pb]);
            ++overlap;
        }
    std::printf("  %zu overlapping pixels identical\n", overlap);
    CHECK(overlap == size_t(28 * 24));
    // Another seed or frame is another piece of film.
    CHECK(renderRegion(colour, s, 8, 3, fullW, fullH, a, input(a)).data != ra.data);
    CHECK(renderRegion(colour, s, 7, 4, fullW, fullH, a, input(a)).data != ra.data);

    std::puts("crystal inspection");
    CrystalInspect box;
    box.box[0] = 9010, box.box[1] = 7210, box.box[2] = 0, box.box[3] = 9030, box.box[4] = 7230, box.box[5] = 12;
    renderRegion(colour, s, 7, 3, fullW, fullH, a, input(a), &box);
    std::printf("  %zu crystals in 20 x 20 x 12 um\n", box.total);
    CHECK(box.total == box.crystals.size() && box.total > 100);
    size_t latent = 0, developed = 0;
    for (const Crystal& c : box.crystals) {
        CHECK(c.diameter >= .2f && c.diameter <= 2 && c.layer < 3);
        CHECK(c.z >= colour.layers[c.layer].bottom && c.z < colour.layers[c.layer].top);
        CHECK(bool(c.latent) == (c.hits >= 4));
        latent += c.latent;
        developed += c.developed;
    }
    CHECK(latent > 0 && developed > 0 && latent < box.total);

    std::puts("zero exposure: base + fog only");
    CrystalRegion dark{100, 100, 32, 24, 4, 1};
    CrystalInspect id;
    Image black = renderRegion(colour, CrystalSettings{}, 1, 0, fullW, fullH, dark, input(dark, 0), &id);
    for (int L = 0; L < 3; ++L) {
        double m = mean(id.density, size_t(L) * 32 * 24, 32 * 24), e = expectedDensity(colour, L, 0);
        std::printf("  layer %d fog density %.4f expected %.4f\n", L, m, e);
        CHECK(e > 0 && std::fabs(m / e - 1) < .15);
    }
    id.box[3] = 1e9, id.box[4] = 1e9, id.box[5] = 100;
    renderRegion(colour, CrystalSettings{}, 1, 0, fullW, fullH, dark, input(dark, 0), &id);
    for (const Crystal& c : id.crystals) CHECK(c.hits == 0 && !c.latent);
    // Bright light: listings carry the sampled hits, not a count stopped at a small cap.
    renderRegion(colour, CrystalSettings{}, 1, 0, fullW, fullH, dark, input(dark, 50), &id);
    uint16_t most = 0;
    for (const Crystal& c : id.crystals) most = std::max(most, c.hits);
    std::printf("  most hits at linear 50: %d\n", most);
    CHECK(most > 1000);

    std::puts("mean density rises with exposure");
    for (const CrystalStock* st : {&colour, &mono})
        for (int L = 0; L < int(st->layers.size()); ++L) {
            auto curve = densityCurve(*st, L, {-4.5, -3, -2.5, -2, -1.5, -1, -.5, 0, .5}, 5);
            std::printf("  %s layer %d:", st->mono ? "mono" : "colour", L);
            for (double v : curve) std::printf(" %.3f", v);
            std::puts("");
            for (size_t i = 1; i < curve.size(); ++i) CHECK(curve[i] > curve[i - 1]);
            CHECK(curve.front() < st->layers[L].base + .1);
            // Calibration: the simulated grey density lands on the target.
            auto grey = densityCurve(*st, L, {gold::reference}, 6);
            CHECK(std::fabs(grey[0] - st->layers[L].base - st->layers[L].grey) < .05);
        }

    std::puts("granularity (48 um aperture, D = 1.0 above base + fog): fitted 5, rises with crystal size");
    // One seed reads 256 apertures (about 4% noise): the fitted stock is checked on two.
    double fitted = (granularity(colour, 1, 11).rms + granularity(colour, 1, 12).rms) / 2;
    std::printf("  fitted stock: rms %.2f (target 5)\n", fitted);
    CHECK(std::fabs(fitted / 5 - 1) < .1);
    double last = fitted;
    for (double scale : {2., 3.}) {
        CrystalStock st = colour;
        for (auto& l : st.layers) l.diameter = float(l.diameter * scale);
        calibrate(st);
        Granularity g = granularity(st, 1, 11);
        std::printf("  diameter x%.1f: rms %.1f at density %.3f\n", scale, g.rms, g.density);
        CHECK(std::fabs(g.density - st.layers[1].base - expectedDensity(st, 1, 0) - 1) < .1);
        CHECK(g.rms > last * 1.1);
        last = g.rms;
    }

    std::puts("mono stock: neutral, brighter with exposure");
    CrystalRegion ramp{2000, 1500, 32, 8, crystalMargin(mono, CrystalSettings{}, fullW, fullH), 1};
    Image grey(ramp.width + 2 * ramp.margin, ramp.height + 2 * ramp.margin);
    for (int y = 0; y < grey.height; ++y)
        for (int x = 0; x < grey.width; ++x)
            for (int c = 0; c < 3; ++c)
                grey.data[(size_t(y) * grey.width + x) * 3 + c] = float(.01 * std::pow(1.15, x - ramp.margin));
    Image mo = renderRegion(mono, CrystalSettings{}, 2, 0, fullW, fullH, ramp, grey);
    for (size_t p = 0; p < mo.data.size(); p += 3) CHECK(mo.data[p] == mo.data[p + 1] && mo.data[p] == mo.data[p + 2]);
    auto column = [&](int x0) {
        double v = 0;
        for (int y = 0; y < 8; ++y)
            for (int x = x0; x < x0 + 8; ++x) v += mo.data[(size_t(y) * 32 + x) * 3];
        return v / 64;
    };
    std::printf("  columns %.3f %.3f %.3f %.3f\n", column(0), column(8), column(16), column(24));
    CHECK(column(0) < column(8) && column(8) < column(16) && column(16) < column(24));

    std::puts("colour stock: an 18% grey field develops the gold model's grey densities");
    CrystalRegion flat{500, 500, 32, 24, 3, 1};
    Image field(flat.width + 6, flat.height + 6);
    std::fill(field.data.begin(), field.data.end(), .18f);
    CrystalInspect fi;
    Image fo = renderRegion(colour, CrystalSettings{}, 3, 0, fullW, fullH, flat, field, &fi);
    for (int L = 0; L < 3; ++L) {
        double m = mean(fi.density, size_t(L) * 32 * 24, 32 * 24);
        std::printf("  layer %d density %.3f target %.3f\n", L, m, colour.layers[L].grey);
        CHECK(std::fabs(m - colour.layers[L].grey) < .05);
    }
    gold::Vec3 d;
    float g = float(std::pow(10., gold::reference));
    gold::latent({g, g, g}, d);
    gold::Vec3 target = gold::positive(d);
    for (int c = 0; c < 3; ++c) {
        double m = 0;
        for (size_t p = c; p < fo.data.size(); p += 3) m += fo.data[p] / double(fo.data.size() / 3);
        std::printf("  channel %d %.3f (gold %.3f)\n", c, m, gold::encode(target[c]));
        // Grain is not averaged away: positive() is convex in density, so the mean output sits a little higher.
        CHECK(std::fabs(m - gold::encode(target[c])) < .08);
    }

    std::puts("noise power spectrum");
    std::mt19937 rng(1);
    std::normal_distribution<float> white(0, .1f);
    std::vector<float> noise(64 * 64);
    for (float& v : noise) v = white(rng);
    double flatPower = 0;
    auto nps = noisePower(noise, 64, 2);
    for (auto& [f, p] : nps) flatPower += p / double(nps.size());
    // White noise: power = variance x pixel area at every frequency.
    std::printf("  white noise %.4f expected %.4f\n", flatPower, .01 * 4);
    CHECK(std::fabs(flatPower / .04 - 1) < .1);
    auto patch = densityPatch(colour, 1, .1, 4, 128, 1);
    auto grain = noisePower(patch, 128, 1);
    CHECK(grain.size() == 64 && grain.front().first > 7 && grain.front().first < 8);
    for (auto& [f, p] : grain) CHECK(p >= 0);
    // Dye clouds are about a micrometre wide: power falls from low to high frequency.
    CHECK(grain[2].second > grain.back().second);
    // Highlights far past the shoulder (and +inf) stay at full density: the Poisson draw is clamped
    // before its int conversion instead of wrapping to zero hits.
    for (double h : {1e8, double(INFINITY)}) {
        auto hot = densityPatch(colour, 1, h, 4, 32, 1);
        double m = 0;
        for (float v : hot) m += v / double(hot.size());
        std::printf("  h %g density %.3f expected %.3f\n", h, m, expectedDensity(colour, 1, 1e8));
        CHECK(std::fabs(m / expectedDensity(colour, 1, 1e8) - 1) < .03);
    }
    std::puts("PASS crystal");
}
