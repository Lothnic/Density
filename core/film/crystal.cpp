#include "film/crystal.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <stdexcept>

using gold::key;
using gold::normal;
using gold::uniform;

namespace {
constexpr double pi = 3.14159265358979323846;
constexpr int sampleCount = 4096;  // calibration sample per layer
const float pan[3] = {.3f, .45f, .25f};          // panchromatic layer weights (1.0 catalogue.PAN)
const float luma[3] = {.2126f, .7152f, .0722f};

struct Shape { float x, y, z, diameter, thickness, area, volume, sensitivity; bool tabular; };

// Geometry of crystal k of a cell, from its own key: independent of exposure and of the region.
Shape shape(const CrystalLayer& l, uint64_t ck, double cx, double cy, double cz) {
    Shape s;
    s.x = float(cx + uniform(ck, 0));
    s.y = float(cy + uniform(ck, 1));
    s.z = float(cz + uniform(ck, 2));
    s.diameter = float(std::clamp(l.diameter * std::exp(l.spread * normal(ck, 2)), .2, 2.));
    s.tabular = uniform(ck, 6) < l.tabular;
    s.area = float(pi / 4 * s.diameter * s.diameter);  // projected area defines the ECD
    s.thickness = s.tabular ? s.diameter / l.aspect : float(s.diameter * std::sqrt(pi) / 2);
    s.volume = s.tabular ? s.area * s.thickness : s.thickness * s.thickness * s.thickness;
    double sig = l.sensitivity;
    s.sensitivity = float(std::exp(sig * normal(ck, 4) - sig * sig / 2));  // mean 1
    return s;
}

// P(at least four hits) for a Poisson mean, the latent-image threshold of gold_physics.
double latentChance(double q) { return std::clamp(1 - std::exp(-q) * (1 + q * (1 + q * (.5 + q / 6))), 0., 1.); }

int poisson(double lambda, uint64_t k, uint64_t counter) {
    if (lambda >= 30) return std::max(0, int(std::lround(lambda + std::sqrt(lambda) * normal(k, counter + 1))));
    double u = uniform(k, counter), p = std::exp(-lambda), c = p;
    int n = 0;
    while (u > c && n < 200) {
        p *= lambda / ++n;
        c += p;
    }
    return n;
}

struct Develop { double dev, pdev, fog, sigma, speed; };  // sigma: cloud per um of diameter

Develop develop(const CrystalStock& stock, const CrystalSettings& s) {
    Develop d{gold::development(s.time, s.temp), 0, 0, 0, 0};
    double coarse = 1;
    if (s.push) {
        gold::PushPull pp = gold::pushPull(s.push);
        d.dev *= pp.density;
        d.speed = pp.speed;
        coarse = pp.grain;
    }
    d.pdev = 1 - std::exp(-3 * d.dev);
    d.fog = std::min(1., stock.fog * d.dev);
    d.sigma = (stock.cloud + stock.growth * d.dev) * coarse;
    return d;
}

std::vector<Shape> sample(const CrystalStock& stock, int layer) {
    std::vector<Shape> v(sampleCount);
    uint64_t k = key(key(stock.id, 0xca11b) , uint64_t(layer));
    for (int i = 0; i < sampleCount; ++i) v[i] = shape(stock.layers[layer], key(k, uint64_t(i)), 0, 0, 0);
    return v;
}

double meanVolume(const std::vector<Shape>& v) {
    double sum = 0;
    for (const Shape& s : v) sum += s.volume;
    return sum / double(v.size());
}

// Expected dye density at relative exposure h and development d, from the calibration sample.
double expected(const CrystalLayer& l, const std::vector<Shape>& v, double photons, double h, const Develop& d) {
    double sum = 0;
    for (const Shape& s : v) {
        double p = latentChance(h * photons * l.qe * s.area * s.sensitivity);
        sum += s.volume * (d.pdev * p + d.fog * (1 - p));
    }
    return l.yield * d.dev * l.fraction * (l.top - l.bottom) * sum / (meanVolume(v) * double(v.size()));
}

// Relative exposure of layer `layer` at a point (um, full-image coordinates).
struct Field {
    const std::vector<std::vector<float>>* planes = nullptr;  // per layer, w x h image pixels
    int w = 0, h = 0;
    double left = 0, top = 0, pitch = 1;  // um of the buffer's top-left corner, um per pixel
    double constant = 0;
    float at(int layer, double x, double y) const {
        if (!planes) return float(constant);
        double fx = std::clamp((x - left) / pitch - .5, 0., w - 1.), fy = std::clamp((y - top) / pitch - .5, 0., h - 1.);
        int x0 = std::min(int(fx), w - 2 < 0 ? 0 : w - 2), y0 = std::min(int(fy), h - 2 < 0 ? 0 : h - 2);
        int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        float ax = float(fx - x0), ay = float(fy - y0);
        const std::vector<float>& p = (*planes)[layer];
        float a = p[size_t(y0) * w + x0] + (p[size_t(y0) * w + x1] - p[size_t(y0) * w + x0]) * ax;
        float b = p[size_t(y1) * w + x0] + (p[size_t(y1) * w + x1] - p[size_t(y1) * w + x0]) * ax;
        return a + (b - a) * ay;
    }
};

// Develops every crystal whose dye cloud reaches the output grid and integrates the clouds into
// per-layer dye density. Output pixel (i, j) covers [(gx + i) px, (gx + i + 1) px) in um.
// Splatting visits cells in one global order, so overlapping regions sum identically.
void simulate(const CrystalStock& stock, const Develop& d, uint64_t seedKey, int only, const Field& field,
              long gx, long gy, double px, int ow, int oh, std::vector<double>& density, CrystalInspect* inspect) {
    const double reach = 3 * d.sigma * 2;  // largest crystal
    const double x0 = gx * px, y0 = gy * px, x1 = (gx + ow) * px, y1 = (gy + oh) * px;
    std::vector<double> wx, wy;
    for (int L = 0; L < int(stock.layers.size()); ++L) {
        if (only >= 0 && L != only) continue;
        const CrystalLayer& l = stock.layers[L];
        if (l.photons <= 0 || l.yield <= 0) throw std::logic_error("Crystal stock is not calibrated");
        const double cellCount = l.fraction / meanVolume(sample(stock, L));  // crystals per um^3
        const uint64_t layerKey = key(seedKey, uint64_t(L));
        double* plane = &density[size_t(L) * ow * oh];
        for (long cy = long(std::floor(y0 - reach)) - 1; cy <= long(std::floor(y1 + reach)); ++cy)
            for (long cx = long(std::floor(x0 - reach)) - 1; cx <= long(std::floor(x1 + reach)); ++cx)
                for (long cz = long(l.bottom); cz < long(l.top); ++cz) {
                    uint64_t cell = key(key(key(layerKey, uint64_t(cx)), uint64_t(cy)), uint64_t(cz));
                    int n = poisson(cellCount, cell, ~0ull - 2);
                    for (int k = 0; k < n; ++k) {
                        uint64_t ck = key(cell, uint64_t(k));
                        Shape s = shape(l, ck, double(cx), double(cy), double(cz));
                        double lambda = field.at(L, s.x, s.y) * l.photons * l.qe * s.area * s.sensitivity;
                        int hits = poisson(lambda, ck, 10);
                        bool latent = hits >= 4;
                        bool developed = uniform(ck, 14) < (latent ? d.pdev : d.fog);
                        if (inspect && s.x >= inspect->box[0] && s.x < inspect->box[3] && s.y >= inspect->box[1] &&
                            s.y < inspect->box[4] && s.z >= inspect->box[2] && s.z < inspect->box[5]) {
                            if (inspect->crystals.size() < inspect->limit)
                                inspect->crystals.push_back({s.x, s.y, s.z, s.diameter, s.thickness, float(lambda),
                                                             uint16_t(std::min(hits, 65535)), uint8_t(L), s.tabular,
                                                             latent, developed});
                            ++inspect->total;
                        }
                        if (!developed) continue;
                        long ix = long(std::floor(s.x / px)) - gx, iy = long(std::floor(s.y / px)) - gy;
                        if (inspect && !inspect->developed.empty() && ix >= 0 && iy >= 0 && ix < ow && iy < oh)
                            inspect->developed[size_t(iy) * ow + ix] |= uint8_t(1u << L);
                        // Gaussian dye cloud; its integral through depth is a 2D Gaussian of the same mass,
                        // integrated exactly over each pixel with erf. Truncated at 3 sigma.
                        double m = l.yield * s.volume * d.dev / (px * px);
                        double sigma = d.sigma * s.diameter, root2 = sigma * std::sqrt(2.);
                        long ax = std::max(long(std::floor((s.x - 3 * sigma) / px)), gx);
                        long bx = std::min(long(std::floor((s.x + 3 * sigma) / px)), gx + ow - 1);
                        long ay = std::max(long(std::floor((s.y - 3 * sigma) / px)), gy);
                        long by = std::min(long(std::floor((s.y + 3 * sigma) / px)), gy + oh - 1);
                        if (ax > bx || ay > by) continue;
                        wx.resize(size_t(bx - ax + 1));
                        wy.resize(size_t(by - ay + 1));
                        for (long i = ax; i <= bx; ++i)
                            wx[i - ax] = .5 * (std::erf(((i + 1) * px - s.x) / root2) - std::erf((i * px - s.x) / root2));
                        for (long j = ay; j <= by; ++j)
                            wy[j - ay] = .5 * (std::erf(((j + 1) * px - s.y) / root2) - std::erf((j * px - s.y) / root2));
                        for (long j = ay; j <= by; ++j)
                            for (long i = ax; i <= bx; ++i)
                                plane[size_t(j - gy) * ow + (i - gx)] += m * wx[i - ax] * wy[j - ay];
                    }
                }
    }
}

uint64_t seedKey(const CrystalStock& stock, uint32_t seed, int frame) {
    return key(key(stock.id, seed), uint64_t(uint32_t(frame)));
}
}  // namespace

void calibrate(CrystalStock& stock) {
    if (stock.layers.empty() || (stock.mono && stock.layers.size() != 1))
        throw std::invalid_argument("A stock needs layers; a mono stock exactly one");
    Develop nominal = develop(stock, CrystalSettings{});
    const double grey = std::pow(10., gold::reference);
    for (int L = 0; L < int(stock.layers.size()); ++L) {
        CrystalLayer& l = stock.layers[L];
        if (!(l.top > l.bottom && l.fraction > 0 && l.grey > 0 && l.dmax > l.grey))
            throw std::invalid_argument("Invalid crystal layer");
        // Every crystal developed: dye = yield x silver volume per um^2 x development.
        l.yield = l.dmax / (l.fraction * (l.top - l.bottom) * nominal.pdev);
        // Wider sensitivity spread flattens the curve: bisect it for gamma, photons for grey at each step.
        double slo = 0, shi = 5;
        for (int j = 0; j < 30; ++j) {
            l.sensitivity = (slo + shi) / 2;
            auto v = sample(stock, L);
            double lo = -5, hi = 12;  // log10 photons per um^2 at relative exposure 1
            for (int i = 0; i < 40; ++i) {
                double mid = (lo + hi) / 2;
                (expected(l, v, std::pow(10., mid), grey, nominal) < l.grey ? lo : hi) = mid;
            }
            l.photons = std::pow(10., (lo + hi) / 2);
            double slope = expected(l, v, l.photons, grey * std::sqrt(10.), nominal) -
                           expected(l, v, l.photons, grey / std::sqrt(10.), nominal);
            (slope > l.gamma ? slo : shi) = l.sensitivity;
        }
    }
}

CrystalStock colourStock() {
    CrystalStock s;
    s.id = 0x200c;
    gold::Vec3 grey, up, down;
    float g = float(std::pow(10., gold::reference)), r = float(std::sqrt(10.));
    gold::latent({g, g, g}, grey);
    gold::latent({g * r, g * r, g * r}, up);
    gold::latent({g / r, g / r, g / r}, down);
    const float dmax[3] = {2.261068f, 2.0292f, 2.3188457f};  // sum of gold MASS per layer: gold's maximum
    const float depth[3] = {0, 4, 8};
    for (int c = 0; c < 3; ++c) {
        CrystalLayer l;
        l.dye = c;
        l.bottom = depth[c];
        l.top = depth[c] + 3;
        l.grey = grey[c];
        l.gamma = up[c] - down[c];
        l.dmax = dmax[c];
        l.base = gold::base[c];
        s.layers.push_back(l);
    }
    calibrate(s);
    return s;
}

CrystalStock monoStock() {
    CrystalStock s;
    s.id = 0x100b;
    s.mono = true;
    CrystalLayer l;
    l.bottom = 0;
    l.top = 5;
    l.grey = .93f;
    l.dmax = 2.2f;
    l.base = .08f;
    l.tabular = .6f;
    s.layers.push_back(l);
    calibrate(s);
    return s;
}

int crystalMargin(const CrystalStock& stock, const CrystalSettings& s, int fullWidth, int fullHeight) {
    double pitch = s.gate * 1000 / std::max(fullWidth, fullHeight);
    int halo = s.halo ? int(4 * 80 / pitch + .5) : 0;
    return halo + int(std::ceil((6 * develop(stock, s).sigma + 1) / pitch)) + 2;
}

Image renderRegion(const CrystalStock& stock, const CrystalSettings& s, uint32_t seed, int frame, int fullWidth,
                   int fullHeight, const CrystalRegion& r, const Image& linear, CrystalInspect* inspect) {
    const int bw = r.width + 2 * r.margin, bh = r.height + 2 * r.margin;
    if (r.width <= 0 || r.height <= 0 || r.margin < 0 || r.scale < 1 || fullWidth <= 0 || fullHeight <= 0)
        throw std::invalid_argument("Invalid crystal region");
    if (linear.width != bw || linear.height != bh) throw std::invalid_argument("Input must cover the region plus margin");
    const Develop d = develop(stock, s);
    const double pitch = s.gate * 1000 / std::max(fullWidth, fullHeight), px = pitch / r.scale;

    // Exposure per image pixel, as gold::render: projection, reference unit, ev and push speed, halation.
    gold::Mat3 proj = gold::projection(s.kelvin);
    float unit = float(std::pow(10., gold::reference) / .18 * std::exp2(s.ev + d.speed));
    std::vector<float> e(size_t(bw) * bh * 3);
    for (size_t p = 0; p < size_t(bw) * bh; ++p)
        for (int k = 0; k < 3; ++k) {
            const float* l = &linear.data[p * 3];
            e[p * 3 + k] = (std::max(l[0], 0.f) * proj[0][k] + std::max(l[1], 0.f) * proj[1][k] +
                            std::max(l[2], 0.f) * proj[2][k]) * unit;
        }
    if (s.halo) {
        const float tint[3] = {.145f, .031f, .006f};
        std::vector<float> spread = e;
        for (int k = 0; k < 3; ++k) gold::blur(spread, bw, bh, 3, k, 80 / pitch);
        for (size_t i = 0; i < e.size(); ++i) e[i] += float(s.halo) * tint[i % 3] * spread[i];
    }
    const int layers = int(stock.layers.size());
    std::vector<std::vector<float>> planes(layers, std::vector<float>(size_t(bw) * bh));
    for (int L = 0; L < layers; ++L)
        for (size_t p = 0; p < planes[L].size(); ++p)
            planes[L][p] = stock.mono ? e[p * 3] * pan[0] + e[p * 3 + 1] * pan[1] + e[p * 3 + 2] * pan[2]
                                      : e[p * 3 + stock.layers[L].dye];
    Field field;
    field.planes = &planes;
    field.w = bw;
    field.h = bh;
    field.left = (r.x - r.margin) * pitch;
    field.top = (r.y - r.margin) * pitch;
    field.pitch = pitch;

    const int ow = r.width * r.scale, oh = r.height * r.scale;
    std::vector<double> density(size_t(layers) * ow * oh);
    if (inspect) {
        inspect->crystals.clear();
        inspect->total = 0;
        inspect->developed.assign(size_t(ow) * oh, 0);
    }
    simulate(stock, d, seedKey(stock, seed, frame), -1, field, long(r.x) * r.scale, long(r.y) * r.scale, px, ow, oh,
             density, inspect);
    if (inspect) inspect->density.assign(density.begin(), density.end());

    // Scan: dye densities through the gold scanner and inversion. Mono silver is neutral: it is
    // carried as the dye mix that gold renders as grey at the grey exposure, then reduced to luma.
    gold::Vec3 grey;
    float g = float(std::pow(10., gold::reference));
    gold::latent({g, g, g}, grey);
    Image out(ow, oh);
    const size_t n = size_t(ow) * oh;
    for (size_t p = 0; p < n; ++p) {
        gold::Vec3 dye{};
        if (stock.mono)
            for (int c = 0; c < 3; ++c) dye[c] = float(density[p] * grey[c] / stock.layers[0].grey);
        else
            for (int L = 0; L < layers; ++L) dye[stock.layers[L].dye] += float(density[L * n + p]);
        gold::Vec3 v = gold::positive(dye);
        if (stock.mono) v.fill(v[0] * luma[0] + v[1] * luma[1] + v[2] * luma[2]);
        for (int c = 0; c < 3; ++c) out.data[p * 3 + c] = gold::encode(v[c]);
    }
    return out;
}

double expectedDensity(const CrystalStock& stock, int layer, double h, const CrystalSettings& s) {
    const CrystalLayer& l = stock.layers.at(size_t(layer));
    return expected(l, sample(stock, layer), l.photons, h, develop(stock, s));
}

std::vector<float> densityPatch(const CrystalStock& stock, int layer, double h, uint32_t seed, double side,
                                double pixel, const CrystalSettings& s) {
    int n = int(std::lround(side / pixel));
    std::vector<double> density(stock.layers.size() * size_t(n) * n);
    Field field;
    field.constant = h;
    simulate(stock, develop(stock, s), seedKey(stock, seed, 0), layer, field, 0, 0, pixel, n, n, density, nullptr);
    return std::vector<float>(density.begin() + size_t(layer) * n * n, density.begin() + size_t(layer + 1) * n * n);
}

std::vector<double> densityCurve(const CrystalStock& stock, int layer, const std::vector<double>& logH,
                                 uint32_t seed, const CrystalSettings& s) {
    std::vector<double> out;
    for (double lh : logH) {
        auto map = densityPatch(stock, layer, std::pow(10., lh), seed, 192, 4, s);
        double sum = 0;
        for (float v : map) sum += v;
        out.push_back(stock.layers.at(size_t(layer)).base + sum / double(map.size()));
    }
    return out;
}

Granularity granularity(const CrystalStock& stock, int layer, uint32_t seed, const CrystalSettings& s) {
    // Exposure giving net density 1.0 above base + fog, from the expected curve.
    double fog = expectedDensity(stock, layer, 0, s), lo = -6, hi = 3;
    for (int i = 0; i < 50; ++i) {
        double mid = (lo + hi) / 2;
        (expectedDensity(stock, layer, std::pow(10., mid), s) - fog < 1 ? lo : hi) = mid;
    }
    double h = std::pow(10., (lo + hi) / 2);
    const double side = 768, pixel = 1, aperture = 48;  // um; 16 x 16 non-overlapping apertures
    const int n = int(side / pixel), step = int(aperture / pixel), radius = step / 2;
    auto map = densityPatch(stock, layer, h, seed, side, pixel, s);
    std::vector<double> reading;
    double total = 0;
    for (float v : map) total += v;
    for (int cy = radius; cy + radius <= n; cy += step)
        for (int cx = radius; cx + radius <= n; cx += step) {
            // The microdensitometer integrates transmitted light over the aperture.
            double t = 0;
            int count = 0;
            for (int y = cy - radius; y < cy + radius; ++y)
                for (int x = cx - radius; x < cx + radius; ++x) {
                    double dx = x + .5 - cx, dy = y + .5 - cy;
                    if (dx * dx + dy * dy > radius * radius) continue;
                    t += std::pow(10., -map[size_t(y) * n + x]);
                    ++count;
                }
            reading.push_back(-std::log10(t / count));
        }
    double mean = 0, var = 0;
    for (double v : reading) mean += v / double(reading.size());
    for (double v : reading) var += (v - mean) * (v - mean) / double(reading.size() - 1);
    return {1000 * std::sqrt(var), stock.layers.at(size_t(layer)).base + total / double(map.size()), h};
}

std::vector<std::pair<double, double>> noisePower(const std::vector<float>& map, int n, double pixel) {
    if (n <= 0 || map.size() != size_t(n) * n) throw std::invalid_argument("noisePower needs an n x n map");
    double mean = 0;
    for (float v : map) mean += v / double(map.size());
    // ponytail: separable direct DFT, O(n^3); swap in an FFT when maps grow past a few hundred pixels.
    using C = std::complex<double>;
    std::vector<C> a(map.size()), b(map.size());
    for (size_t i = 0; i < map.size(); ++i) a[i] = map[i] - mean;
    std::vector<C> tw(n);
    for (int k = 0; k < n; ++k) tw[k] = std::polar(1., -2 * pi * k / n);
    for (int y = 0; y < n; ++y)
        for (int u = 0; u < n; ++u) {
            C s = 0;
            for (int x = 0; x < n; ++x) s += a[size_t(y) * n + x] * tw[(size_t(u) * x) % n];
            b[size_t(y) * n + u] = s;
        }
    std::vector<double> sum(n, 0), count(n, 0);
    for (int u = 0; u < n; ++u)
        for (int v = 0; v < n; ++v) {
            C s = 0;
            for (int y = 0; y < n; ++y) s += b[size_t(y) * n + u] * tw[(size_t(v) * y) % n];
            int fu = u <= n / 2 ? u : u - n, fv = v <= n / 2 ? v : v - n;
            int bin = int(std::lround(std::sqrt(double(fu * fu + fv * fv))));
            if (bin >= n / 2 + 1 || (u == 0 && v == 0)) continue;
            sum[bin] += std::norm(s) * pixel * pixel / (double(n) * n);
            count[bin] += 1;
        }
    std::vector<std::pair<double, double>> out;
    for (int k = 1; k <= n / 2; ++k)
        if (count[k] > 0) out.push_back({1000. * k / (n * pixel), sum[k] / count[k]});
    return out;
}
