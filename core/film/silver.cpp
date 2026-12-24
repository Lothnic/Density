#include "film/silver.h"
#include <algorithm>
#include <cmath>

// Silver: a fast colour negative for lamplight, without an anti-halation layer. Measured numbers are those of a
// 500-speed tungsten film, KODAK VISION3 500T 5219/7219, read from the vector graphs of data sheet H-1-5219t (July
// 2015) by tools/silver_sheet.py, which prints the tables here:
// https://www.kodak.com/content/products-brochures/Film/VISION3-500T-Color-Negative-Film-7219-TECHNICAL-DATA.pdf
// docs/silver.md says what is measured and what is estimated.
namespace silver {
const std::vector<Step> curve = {
    {-8, {0.189, 0.585, 0.84}},
    {-7, {0.198, 0.59, 0.847}},
    {-6, {0.22, 0.616, 0.865}},
    {-5, {0.274, 0.676, 0.918}},
    {-4, {0.354, 0.766, 1.001}},
    {-3, {0.477, 0.912, 1.15}},
    {-2, {0.617, 1.078, 1.32}},
    {-1, {0.758, 1.247, 1.481}},
    {0, {0.9, 1.415, 1.642}},
    {1, {1.043, 1.581, 1.802}},
    {2, {1.187, 1.747, 1.964}},
    {3, {1.33, 1.915, 2.129}},
    {4, {1.469, 2.078, 2.289}},
    {5, {1.595, 2.227, 2.435}},
    {6, {1.709, 2.367, 2.569}},
    {7, {1.798, 2.478, 2.667}},
    {8, {1.862, 2.562, 2.745}},
};
// The sheet's granularity curves, each layer's own share of the noise in the three colours read.
const std::vector<Reading> grain[3] = {
    {{0.06, 10.0}, {0.12, 11.5}, {0.20, 12.1}, {0.32, 10.7}, {0.48, 8.6}, {0.66, 7.8}, {0.85, 7.1}, {1.05, 7.5}, {1.30, 7.3}, {1.55, 7.0}, {1.80, 6.3}},
    {{0.06, 13.2}, {0.12, 14.7}, {0.20, 14.7}, {0.32, 12.1}, {0.48, 10.1}, {0.66, 9.7}, {0.85, 8.0}, {1.05, 8.6}, {1.30, 9.6}, {1.55, 9.3}, {1.80, 8.4}},
    {{0.06, 32.7}, {0.12, 34.1}, {0.20, 34.5}, {0.32, 33.3}, {0.48, 28.9}, {0.66, 24.0}, {0.85, 21.7}, {1.05, 21.6}, {1.30, 22.6}, {1.55, 22.5}, {1.80, 18.8}}};

namespace {
using gold::bands;
constexpr int red = 0, green = 1, blue = 2;

// 400..700 nm in steps of 10: log sensitivity (reciprocal erg/cm2) of the red, green and blue layer, -9 where the
// sheet has none; density of the cyan, magenta and yellow dye, peak 1 (what a dye takes from the orange mask counts
// against it, hence below 0); density of clear developed film, which is the mask.
constexpr double sheet[bands][7] = {
    {-9, -9, 3.188, 0.199, -0.019, 0.485, 0.597},
    {-9, -9, 3.193, 0.158, -0.023, 0.638, 0.667},
    {-9, -9, 3.173, 0.114, -0.027, 0.793, 0.751},
    {-9, -9, 3.162, 0.076, -0.016, 0.922, 0.824},
    {-9, -9, 3.116, 0.045, -0.038, 0.990, 0.865},
    {-9, 1.036, 3.073, 0.025, -0.033, 1.000, 0.857},
    {-9, 1.143, 3.061, 0.015, 0.015, 0.937, 0.830},
    {-9, 1.236, 3.048, 0.013, 0.096, 0.808, 0.802},
    {-9, 1.584, 2.869, 0.014, 0.214, 0.646, 0.767},
    {-9, 1.993, 2.624, 0.017, 0.370, 0.485, 0.721},
    {-9, 2.236, 2.308, 0.024, 0.538, 0.349, 0.718},
    {0.609, 2.354, 1.895, 0.033, 0.702, 0.248, 0.724},
    {0.712, 2.454, 1.411, 0.045, 0.848, 0.187, 0.634},
    {0.753, 2.566, 0.680, 0.063, 0.962, 0.150, 0.557},
    {0.674, 2.702, -9, 0.088, 1.000, 0.127, 0.538},
    {0.621, 2.791, -9, 0.123, 0.936, 0.105, 0.525},
    {0.912, 2.707, -9, 0.163, 0.788, 0.082, 0.523},
    {1.144, 2.601, -9, 0.207, 0.597, 0.059, 0.536},
    {1.522, 2.424, -9, 0.259, 0.422, 0.041, 0.523},
    {1.972, 1.777, -9, 0.338, 0.289, 0.027, 0.410},
    {2.143, 0.749, -9, 0.436, 0.202, 0.016, 0.298},
    {2.269, -9, -9, 0.535, 0.147, 0.009, 0.250},
    {2.418, -9, -9, 0.635, 0.113, 0.005, 0.243},
    {2.386, -9, -9, 0.725, 0.090, 0.002, 0.207},
    {2.373, -9, -9, 0.805, 0.077, 0, 0.169},
    {2.454, -9, -9, 0.876, 0.069, -0.001, 0.157},
    {2.415, -9, -9, 0.934, 0.063, -0.002, 0.150},
    {2.093, -9, -9, 0.978, 0.059, -0.003, 0.146},
    {1.697, -9, -9, 1.000, 0.055, -0.004, 0.142},
    {-9, -9, -9, 0.999, 0.053, -0.004, 0.139},
    {-9, -9, -9, 0.971, 0.051, -0.004, 0.135},
};

// Dye density per sensitivity class: non-negative least squares to the 33 half stops of `curve`, its Status M
// densities turned into amounts of dye (RMS misfit .001).
constexpr float mass[gold::classes][3] = {
    {0.000458f, 0.f, 0.f},
    {0.049157f, 0.039715f, 0.039553f},
    {0.061056f, 0.058946f, 0.053403f},
    {0.123362f, 0.113872f, 0.134291f},
    {0.176184f, 0.171935f, 0.219720f},
    {0.157110f, 0.153897f, 0.169504f},
    {0.164802f, 0.166809f, 0.182917f},
    {0.166624f, 0.160497f, 0.178648f},
    {0.163616f, 0.158839f, 0.175470f},
    {0.172142f, 0.169505f, 0.192833f},
    {0.164239f, 0.165140f, 0.182622f},
    {0.140512f, 0.148022f, 0.156752f},
    {0.144701f, 0.152852f, 0.171174f},
    {0.088537f, 0.106640f, 0.082225f},
    {0.065056f, 0.083257f, 0.079571f},
    {0.061670f, 0.075820f, 0.113574f},
};

// Status M, ANSI/NAPM IT2.18-1996 (ISO 5-3) table 4: log10 spectral products, 410..700 nm.
constexpr double statusRed[] = {2.109, 4.479, 5, 4.899, 4.578, 4.252, 3.875, 3.491, 3.099};  // from 620 nm
constexpr double statusGreen[] = {1.152, 2.207, 3.156, 3.804, 4.272, 4.626, 4.872, 5, 4.995, 4.818, 4.458, 3.915, 3.172, 2.239, 1.070};  // 470
constexpr double statusBlue[] = {2.103, 4.111, 4.632, 4.871, 5, 4.955, 4.743, 4.343, 3.743, 2.990, 1.852};  // 410

struct Densitometer {
    double band[bands][3] = {};
    Densitometer() {
        const auto fill = [&](int k, int first, const auto& logs) {
            double sum = 0;
            for (double v : logs) sum += std::pow(10., v);
            for (size_t i = 0; i < std::size(logs); ++i) band[(first - 400) / 10 + int(i)][k] = std::pow(10., logs[i]) / sum;
        };
        fill(red, 620, statusRed), fill(green, 470, statusGreen), fill(blue, 410, statusBlue);
    }
};
const Densitometer& densitometer() {
    static const Densitometer d;
    return d;
}

gold::Stock make() {
    gold::Stock s;
    s.id = 0x500c;
    // Grey, the 0 of the sheet's camera stops, is -1.5 on its lux-second axis.
    s.reference = -1.5;
    s.unit = float(std::pow(10., s.reference) / .18);
    s.white = 3200, s.unknown = 4300;  // the second by eye, docs/silver.md
    for (int k = 0; k < 3; ++k) s.base[k] = float(curve[0].density[k]);
    for (int r = 0; r < gold::classes; ++r) {
        s.rate[r] = float(4 * std::pow(10., 3.6 - 4.8 * r / 15));
        for (int k = 0; k < 3; ++k) s.dmax[k] += s.mass[r][k] = mass[r][k];
    }
    // Fitted by tools/crystal_fit to these curves and the sheet's granularity.
    const gold::Coat coats[3][3] = {
        {{.393f, .862f, .33f, .37f, 0, 6}, {.396f, .371f, .18f, .86f, 2, 11}, {.389f, .320f, .18f, 1.04f, 7, 15}},
        {{.213f, .773f, .32f, .38f, 0, 6}, {.263f, .449f, .20f, .77f, 5, 9}, {.172f, .310f, .20f, 1.20f, 9, 15}},
        {{.102f, 1.700f, .50f, .36f, 0, 5}, {.159f, .967f, .20f, .49f, 5, 9}, {.308f, .573f, .20f, 1.46f, 7, 15}}};
    std::copy(&coats[0][0], &coats[0][0] + 9, &s.coats[0][0]);

    // The way under the emulsion. Everything in this block but the mask is an estimate; docs/silver.md has the reasons.
    gold::Glow& g = s.glow;
    g.thickness = 125, g.index = 1.48;
    g.absorption = .03;
    g.plate = .05;
    g.narrow = .2;
    constexpr double through = .6;   // of the light no layer absorbs, the share that leaves the emulsion downwards
    constexpr double absorbs = .4;   // of the light at its best wavelength, the share a layer's crystals absorb
    constexpr double filter = 1;     // density of the yellow filter below the blue layer
    constexpr double scatters = .35; // share of the returning light the emulsion sends down again
    // The spread inside the emulsion is measured: the sheet's modulation transfer less what the dye clouds take of it
    // (crystal_fit prints these).
    g.scatter[red] = 1.4, g.scatter[green] = 1.45;
    g.tail[red] = 1.95, g.tail[green] = 2.3, g.tail[blue] = 3.95;

    gold::primaries(s);
    double best[3] = {}, white[3] = {}, scan[3] = {};
    for (const auto& row : sheet)
        for (int k = 0; k < 3; ++k) best[k] = std::max(best[k], std::pow(10., row[k]));
    const auto light = gold::illuminant(s.white);
    double green2[2] = {};
    for (int i = 0; i < bands; ++i) {
        const double* row = sheet[i];
        double sees[3], passes[3];
        for (int k = 0; k < 3; ++k) {
            sees[k] = row[k] < 0 ? 0 : std::pow(10., row[k]);
            passes[k] = 1 - absorbs * sees[k] / best[k];
        }
        // The orange mask is there before development: couplers that are coloured themselves, magenta-absorbing ones
        // in the red layer (above 500 nm) and yellow-absorbing ones in the green layer. Light crosses the red layer
        // on its way down and again on its way up to the green one.
        const double mask = std::pow(10., -std::max(0., row[6] - sheet[bands - 1][6]));
        const double inRed = 400 + 10 * i >= 500 ? mask : 1, inGreen = 400 + 10 * i >= 500 ? 1 : mask;
        const double yellow = std::pow(10., -filter * std::max(0., row[5]));
        const double redLayer = passes[red] * inRed, greenLayer = passes[green] * inGreen;
        const double first[3] = {through * redLayer, through * greenLayer * redLayer * redLayer,
                                 through * passes[blue] * yellow * yellow * greenLayer * greenLayer * redLayer * redLayer};
        for (int k = 0; k < 3; ++k) {
            g.weight[i][k] = sees[k] * first[k];
            s.weight[i][k] = sees[k];
            s.dyes[i][k] = float(row[3 + k]);
            s.scanner[i][k] = float(densitometer().band[i][k] * std::pow(10., -row[6]));
            scan[k] += s.scanner[i][k];
        }
        green2[0] += light[i] * sees[green], green2[1] += light[i] * sees[green] * inRed;
    }
    // Green light meets the red layer's mask again each time it is scattered down from there.
    g.again[red] = scatters, g.again[green] = scatters * green2[1] / green2[0], g.again[blue] = 0;
    // The film's speed includes the light that comes back: an evenly lit grey gets the published exposure.
    const double once = gold::returned(g);
    for (int k = 0; k < 3; ++k) {
        const double round = once * g.again[k], back = once * (1 + round * (1 + round));
        for (int i = 0; i < bands; ++i) white[k] += light[i] * (s.weight[i][k] += back * g.weight[i][k]);
        for (int i = 0; i < bands; ++i) s.weight[i][k] /= white[k], g.weight[i][k] /= white[k], s.scanner[i][k] = float(s.scanner[i][k] / scan[k]);
    }
    gold::balance(s, .6);
    // The foot of the curves reads as light. Four fifths of it off puts 4 and 5 stops under grey where the scene had
    // them and leaves black a little grain; all of it would crush what lies below.
    const gold::Vec3 clear = gold::printLight({0, 0, 0}, s);
    for (int k = 0; k < 3; ++k) s.black[k] = .8f * clear[k];
    return s;
}
}  // namespace

gold::Vec3 statusM(const gold::Vec3& dye) {
    double light[3] = {};
    for (int i = 0; i < bands; ++i)
        for (int k = 0; k < 3; ++k)
            light[k] += densitometer().band[i][k] * std::pow(10., -(sheet[i][6] + dye[0] * sheet[i][3] + dye[1] * sheet[i][4] + dye[2] * sheet[i][5]));
    return {float(-std::log10(light[0])), float(-std::log10(light[1])), float(-std::log10(light[2]))};
}
}  // namespace silver

const gold::Stock& gold::silverStock() {
    static const Stock s = silver::make();
    return s;
}
