// Crystal engine vs the full-frame statistical grain model fitted from it (core/film/crystal.*):
// the same regions of a uniform field rendered both ways must agree in mean sRGB at full-frame
// pixels (1/255), and at 0.5 um pixels in RMS granularity of each layer's dye density (10%) and
// noise power spectrum shape (correlation >= 0.9).
#include <cmath>
#include <cstdio>
#include "check.h"
#include "film/crystal.h"

constexpr int fullW = 4500, fullH = 3000;  // 36 mm gate: 8 um image pixels

static double pearson(const std::vector<std::pair<double, double>>& a, const std::vector<std::pair<double, double>>& b) {
    CHECK(a.size() == b.size() && a.size() > 2);
    double ma = 0, mb = 0, sab = 0, saa = 0, sbb = 0;
    for (size_t i = 0; i < a.size(); ++i) ma += a[i].second / a.size(), mb += b[i].second / b.size();
    for (size_t i = 0; i < a.size(); ++i) {
        double x = a[i].second - ma, y = b[i].second - mb;
        sab += x * y, saa += x * x, sbb += y * y;
    }
    return sab / std::sqrt(saa * sbb);
}

static double rms(const std::vector<float>& v, size_t from, size_t n) {
    double m = 0, s = 0;
    for (size_t i = from; i < from + n; ++i) m += v[i] / double(n);
    for (size_t i = from; i < from + n; ++i) s += (v[i] - m) * (v[i] - m) / double(n);
    return std::sqrt(s);
}

int main() {
    const CrystalStock colour = colourStock();
    const CrystalSettings s;
    // Four 64 x 64 um regions per exposure at 0.5 um output pixels (128 x 128), and four of 64 x 64
    // full-frame 8 um pixels, enough to tell the means apart from the grain; statistics pooled. The Gaussian statistical model has no skew, so at sub-micron
    // pixels its mean through the nonlinear scan drifts by about 1/255 (printed, not checked).
    const int margin = crystalMargin(colour, s, fullW, fullH), scale = 16, side = 8, wide = 64, regions = 4;
    const int n = side * scale;
    const size_t px = size_t(n) * n;
    Image field(side + 2 * margin, side + 2 * margin), wideField(wide + 2 * margin, wide + 2 * margin);

    for (double grey : {.18, .045, .72}) {
        std::printf("uniform linear %.3f (%+.0f stops from 18%% grey)\n", grey, std::log2(grey / .18));
        std::fill(field.data.begin(), field.data.end(), float(grey));
        std::fill(wideField.data.begin(), wideField.data.end(), float(grey));
        double mean[2][3] = {}, var[2][3] = {}, full[2][3] = {};
        std::vector<std::pair<double, double>> nps[2][3];
        for (int k = 0; k < regions; ++k) {
            const CrystalRegion r{1000 + 700 * k, 1500, side, side, margin, scale};
            CrystalInspect inspect;
            std::vector<float> stat;
            Image out[2] = {renderRegion(colour, s, 21, 0, fullW, fullH, r, field, &inspect),
                            renderStatistical(colour, s, 21, 0, fullW, fullH, r, field, &stat)};
            const std::vector<float>* density[2] = {&inspect.density, &stat};
            const CrystalRegion f{r.x, r.y, wide, wide, margin, 1};
            Image coarse[2] = {renderRegion(colour, s, 21, 0, fullW, fullH, f, wideField),
                               renderStatistical(colour, s, 21, 0, fullW, fullH, f, wideField)};
            for (int m = 0; m < 2; ++m)
                for (size_t p = 0; p < size_t(wide) * wide; ++p)
                    for (int c = 0; c < 3; ++c) full[m][c] += coarse[m].data[p * 3 + c] / double(wide * wide * regions);
            for (int m = 0; m < 2; ++m)
                for (int c = 0; c < 3; ++c) {
                    for (size_t p = 0; p < px; ++p) mean[m][c] += out[m].data[p * 3 + c] / double(px * regions);
                    std::vector<float> d(density[m]->begin() + c * px, density[m]->begin() + (c + 1) * px);
                    double v = rms(d, 0, px);
                    var[m][c] += v * v / regions;
                    auto power = noisePower(d, n, 8. / scale);
                    if (nps[m][c].empty()) nps[m][c].assign(power.size(), {0, 0});
                    for (size_t i = 0; i < power.size(); ++i)
                        nps[m][c][i] = {power[i].first, nps[m][c][i].second + power[i].second / regions};
                }
        }
        for (int c = 0; c < 3; ++c) {
            std::printf("  channel %d mean at 8 um: crystal %.4f statistical %.4f  diff %+.2f/255 (at 0.5 um %+.2f/255)\n", c,
                        full[0][c], full[1][c], (full[1][c] - full[0][c]) * 255, (mean[1][c] - mean[0][c]) * 255);
            CHECK(std::fabs(full[1][c] - full[0][c]) <= 1 / 255.);
        }
        for (int L = 0; L < 3; ++L) {
            double ra = std::sqrt(var[0][L]), rb = std::sqrt(var[1][L]), corr = pearson(nps[0][L], nps[1][L]);
            std::printf("  layer %d density rms crystal %.4f statistical %.4f  ratio %.3f  nps correlation %.3f\n", L,
                        ra, rb, rb / ra, corr);
            CHECK(std::fabs(rb / ra - 1) <= .1);
            CHECK(corr >= .9);
        }
    }

    std::puts("statistical regions agree on overlaps; full-frame scale renders");
    CrystalRegion p{3000, 2000, 12, 10, margin, 2}, q{3005, 2004, 12, 10, margin, 2};
    Image fp(12 + 2 * margin, 10 + 2 * margin), fq = fp;
    for (Image* im : {&fp, &fq}) {
        const CrystalRegion& g = im == &fp ? p : q;
        for (int y = 0; y < im->height; ++y)
            for (int x = 0; x < im->width; ++x)
                for (int c = 0; c < 3; ++c)
                    im->data[(size_t(y) * im->width + x) * 3 + c] = float(.05 + .002 * (g.x - margin + x + c));
    }
    Image op = renderStatistical(colour, s, 4, 1, fullW, fullH, p, fp), oq = renderStatistical(colour, s, 4, 1, fullW, fullH, q, fq);
    for (int y = q.y * 2; y < (p.y + p.height) * 2; ++y)
        for (int x = q.x * 2; x < (p.x + p.width) * 2; ++x)
            for (int c = 0; c < 3; ++c)
                CHECK(op.data[((size_t(y - p.y * 2)) * op.width + (x - p.x * 2)) * 3 + c] ==
                      oq.data[((size_t(y - q.y * 2)) * oq.width + (x - q.x * 2)) * 3 + c]);
    CrystalRegion frame{0, 0, 128, 96, margin, 1};
    Image ff(128 + 2 * margin, 96 + 2 * margin);
    std::fill(ff.data.begin(), ff.data.end(), .18f);
    Image fo = renderStatistical(colour, s, 4, 1, fullW, fullH, frame, ff);
    CHECK(fo.width == 128 && fo.height == 96);
    std::puts("PASS crystal_consistency");
}
