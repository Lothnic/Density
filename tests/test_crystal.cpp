// Crystal engine (core/film/crystal.*): reproducibility, tiling, density curve, fog, granularity,
// mono path and measurement normalisation. No 1.0 reference exists: these are model properties.
#include <algorithm>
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
    CHECK(most > 100);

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

    // The data sheet the stock is fitted to (tools/crystal_fit.cpp): grain is strongest in the lower half of the
    // curve and falls towards the highlights, and yellow is the coarsest dye. The simulated 48 um readings of
    // one seed have about 4% noise; the fit itself is within 15% but for the ends of the curves.
    std::puts("granularity (48 um aperture) follows the data sheet over density");
    {
        const double nets[3] = {.32, .8, 1.6}, sheet[3][3] = {{14, 7, 7.6}, {9, 6.8, 5.9}, {19.5, 18.2, 15.3}};
        double rms[3][3];
        for (int L = 0; L < 3; ++L)
            for (int i = 0; i < 3; ++i) {
                const Granularity g = granularity(colour, L, 11, {}, nets[i]);
                rms[L][i] = g.rms;
                std::printf("  layer %d net density %.2f: rms %.1f, sheet %.1f\n", L, g.density - colour.layers[L].base - expectedDensity(colour, L, 0), g.rms, sheet[L][i]);
                CHECK(std::fabs(g.density - colour.layers[L].base - expectedDensity(colour, L, 0) - nets[i]) < .05);
                CHECK(std::fabs(g.rms / sheet[L][i] - 1) < .25);
            }
        for (int L = 0; L < 3; ++L) CHECK(rms[L][0] > rms[L][2] * 1.1 && rms[2][L] > rms[1][L] * 1.5);
    }
    std::puts("grain rises with crystal size");
    double last = granularity(colour, 1, 11).rms;
    for (double scale : {2., 3.}) {
        CrystalStock st = colour;
        scaleCrystals(st, scale);
        Granularity g = granularity(st, 1, 11);
        std::printf("  diameter x%.1f: rms %.1f at density %.3f\n", scale, g.rms, g.density);
        CHECK(std::fabs(g.density - st.layers[1].base - expectedDensity(st, 1, 0) - 1) < .1);
        CHECK(g.rms > last * 1.1);
        last = g.rms;
    }

    // A photo pixel reads the light that gets through it. The engine gets there from the dye in the pixel and what
    // it knows of the clouds; here the same crystals are drawn 1/8 um at a time and their light is averaged.
    std::puts("a pixel's density is that of its light");
    for (double linear : {.005, .03, .18, 1., 6.}) {
        CrystalRegion r{1000, 800, 12, 8, crystalMargin(colour, {}, 6000, 4000), 1};  // 6 um pixels
        constexpr int zoom = 48;
        Image even(r.width + 2 * r.margin, r.height + 2 * r.margin);
        std::fill(even.data.begin(), even.data.end(), float(linear));
        CrystalInspect whole, fine;
        renderRegion(colour, {}, 3, 0, 6000, 4000, r, even, &whole);
        r.scale = zoom;
        renderRegion(colour, {}, 3, 0, 6000, 4000, r, even, &fine);
        const int n = r.width * r.height;
        for (int L = 0; L < 3; ++L) {
            double ma = 0, mb = 0, dye = 0, aa = 0, bb = 0, ab = 0;
            for (int p = 0; p < n; ++p) {
                double light = 0;
                for (int j = 0; j < zoom; ++j)
                    for (int i = 0; i < zoom; ++i) {
                        const float d = fine.density[((size_t(L) * r.height + p / r.width) * zoom + j) * r.width * zoom + (p % r.width) * zoom + i];
                        light += std::pow(10., -d) / (zoom * zoom), dye += d / double(zoom * zoom) / n;
                    }
                const double a = whole.density[size_t(L) * n + p], b = -std::log10(light);
                ma += a / n, mb += b / n, aa += a * a / n, bb += b * b / n, ab += a * b / n;
            }
            aa -= ma * ma, bb -= mb * mb, ab -= ma * mb;
            std::printf("  linear %.3f layer %d: %.4f, drawn %.4f (mean dye %.4f), rms ratio %.3f, correlation %.3f\n", linear, L, ma, mb,
                        dye, std::sqrt(aa / bb), ab / std::sqrt(aa * bb));
            CHECK(std::fabs(ma - mb) < .02);
            CHECK(std::fabs(ma - mb) < .5 * (dye - mb));  // most of what plain mean dye gets wrong
            CHECK(std::fabs(std::sqrt(aa / bb) - 1) < .15 && ab > .93 * std::sqrt(aa * bb));
        }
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

    // A photo from every crystal: the statistical grain's strength at three exposures, no shift in density,
    // the same pixels for any crop, and a progress report from the middle outwards that can stop it.
    std::puts("every crystal");
    {
        constexpr int w = 48, h = 72;
        const double pitch = 6;
        CrystalSettings push;
        push.push = 1;
        const auto fields = [](int width, int height, int x0) {  // bands of 16 columns: -2 stops, grey, +2 stops
            std::vector<float> e(size_t(width) * height * 3);
            for (size_t i = 0; i < e.size(); ++i)
                e[i] = float(std::pow(10., gold::reference) * std::exp2(2 * (((int(i / 3) % width) + x0) / 16 - 1)));
            return e;
        };
        Image all(w, h), statistical(w, h), again(w, h);
        Image dye(w, h);
        double last = 0, worst = 0, farthest = 0, edges[4] = {2, 2, 2, 2};
        int loupes = 0, tiles = 0, pixels = 0, late = 0;
        uint64_t reported = 0;
        const uint64_t crystals = addEveryCrystal(all, fields(w, h, 0), push, 9, 2, 0, 0, pitch, 1, [&](const CrystalProgress& t) {
            CHECK(t.done > last && t.done <= 1);
            last = t.done, reported = t.crystals;
            CHECK(t.developed > 0 && t.developed < t.crystals);
            pixels += t.width * t.height;
            CHECK(std::fabs(t.done - double(pixels) / (w * h)) < 1e-12);
            const double out = std::hypot((2. * t.x + t.width) / w - 1, (2. * t.y + t.height) / h - 1);  // 1 at the edges
            CHECK((tiles++ || out < .4) && out > farthest - .5);
            late += out < farthest, farthest = std::max(farthest, out);
            const bool at[] = {!t.x, !t.y, t.x + t.width == w, t.y + t.height == h};
            for (int e = 0; e < 4; ++e)
                if (at[e]) edges[e] = std::min(edges[e], t.done);
            for (int j = 0; j < t.height; ++j)
                for (int i = 0; i < t.width; ++i)
                    for (int c = 0; c < 3; ++c) dye.data[(size_t(t.y + j) * w + t.x + i) * 3 + c] = t.dye[(size_t(j) * t.width + i) * 3 + c];
            if (!t.loupe) return;
            // The loupe shows the tile's own crystals: its light averages to the density of the pixels it covers.
            ++loupes;
            const double cx = (t.x + t.width / 2.) * pitch, cy = (t.y + t.height / 2.) * pitch;
            const double lw = t.loupeWidth * t.loupePitch, lh = t.loupeHeight * t.loupePitch;
            const int x0 = int(std::ceil((cx - lw / 2) / pitch)), y0 = int(std::ceil((cy - lh / 2) / pitch)), side = int(pitch / t.loupePitch + .5);
            const int ox = int(std::lround((x0 * pitch - cx + lw / 2) / t.loupePitch)), oy = int(std::lround((y0 * pitch - cy + lh / 2) / t.loupePitch));
            for (int j = 0; (j + 1) * side + oy <= t.loupeHeight; ++j)
                for (int i = 0; (i + 1) * side + ox <= t.loupeWidth; ++i)
                    for (int c = 0; c < 3; ++c) {
                        const int tx = x0 - t.x + i, ty = y0 - t.y + j;
                        if (tx < 0 || ty < 0 || tx >= t.width || ty >= t.height) continue;  // a loupe on the last strip looks past it
                        double light = 0;
                        for (int v = 0; v < side; ++v)
                            for (int u = 0; u < side; ++u)
                                light += std::pow(10., -t.loupe[(size_t(oy + j * side + v) * t.loupeWidth + ox + i * side + u) * 3 + c]);
                        const double fine = -std::log10(light / (side * side));
                        const float coarse = t.dye[(size_t(ty) * t.width + tx) * 3 + c];
                        worst = std::max(worst, std::fabs(fine - coarse));
                    }
        }, CrystalDevice::Cpu);
        std::printf("  loupe against its pixels: %.3f D at most\n", worst);
        CHECK(last == 1 && reported == crystals && loupes > 0 && worst < .1);
        const auto [soon, latest] = std::minmax_element(edges, edges + 4);
        std::printf("  %d tiles, %d after one farther out; the edges are reached between %.2f and %.2f of the film\n", tiles, late, *soon, *latest);
        CHECK(late > tiles / 10 && *latest - *soon < .3);
        CHECK(*std::min_element(dye.data.begin(), dye.data.end()) > 0);
        const double perArea = double(crystals) / (w * h * pitch * pitch);
        std::printf("  %.0f crystals per um^2\n", perArea);
        CHECK(perArea > 66 && perArea < 82);
        addCrystalNoise(statistical, fields(w, h, 0), push, 9, 2, 0, 0, pitch, 1);
        for (int band = 0; band < 3; ++band)
            for (int c = 0; c < 3; ++c) {
                double sum = 0, square = 0, expected = 0;
                for (int y = 0; y < h; ++y)
                    for (int x = band * 16 + 1; x < band * 16 + 15; ++x) {
                        const size_t p = (size_t(y) * w + x) * 3 + c;
                        sum += all.data[p], square += double(all.data[p]) * all.data[p];
                        expected += double(statistical.data[p]) * statistical.data[p];
                    }
                const double n = 14. * h, rms = std::sqrt(square / n), mean = sum / n;
                std::printf("  band %d dye %d: mean %+.4f, rms %.4f, statistical %.4f\n", band, c, mean, rms, std::sqrt(expected / n));
                // Pixels share the clouds between them, so the mean strays as the noise power says, not as single pixels would.
                std::vector<float> dyes, power, wide;
                grainRecord(colour, c, push, dyes, power, wide, pitch);
                const double stray = std::sqrt(power[size_t(std::lround((gold::reference + 2 * (band - 1) * std::log10(2) - grainLogH0) / grainStep))] / (n * pitch * pitch));
                CHECK(std::fabs(mean) < 4 * stray);
                CHECK(std::fabs(rms / std::sqrt(expected / n) - 1) < .14);  // two rms over 1008 such pixels: 3 sigma is 12%
            }
        Image crop(30, 41);
        addEveryCrystal(crop, fields(30, 41, 11), push, 9, 2, 11, 17, pitch, .5, {}, CrystalDevice::Cpu);
        for (int y = 3; y < 38; ++y)
            for (int x = 3; x < 27; ++x)
                for (int c = 0; c < 3; ++c)
                    CHECK(std::fabs(crop.data[(y * 30 + x) * 3 + c] - .5f * all.data[((y + 17) * w + x + 11) * 3 + c]) < 1e-6);
        struct Stop {};
        bool stopped = false;
        try {
            addEveryCrystal(again, fields(w, h, 0), push, 9, 2, 0, 0, pitch, 1, [](const CrystalProgress&) { throw Stop{}; }, CrystalDevice::Cpu);
        } catch (const Stop&) { stopped = true; }
        CHECK(stopped);
    }
    std::puts("PASS crystal");
}
