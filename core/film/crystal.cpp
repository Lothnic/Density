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
const float pan[3] = {.3f, .45f, .25f};          // panchromatic layer weights (1.0 catalogue.PAN)
const float luma[3] = {.2126f, .7152f, .0722f};

struct Shape { float x, y, z, diameter, thickness, area, volume, sensitivity, weight; bool tabular; };

// Relative sensitivity of gold latent class r: its rate over the middle rate, to the power of the
// layer's calibrated spread exponent.
double classSensitivity(const CrystalLayer& l, int r) {
    double middle = std::sqrt(double(gold::classRate(0)) * gold::classRate(gold::classes - 1));
    return std::pow(gold::classRate(r) / middle, l.sensitivity);
}

// Geometry from a diameter normal deviate, shape class and sensitivity class.
Shape make(const CrystalLayer& l, double zd, bool tabular, int cls) {
    Shape s{};
    s.weight = 1;
    s.diameter = float(std::clamp(l.diameter * std::exp(l.spread * zd), .2, 2.));
    s.tabular = tabular;
    s.area = float(pi / 4 * s.diameter * s.diameter);  // projected area defines the ECD
    s.thickness = s.tabular ? s.diameter / l.aspect : float(s.diameter * std::sqrt(pi) / 2);
    s.volume = s.tabular ? s.area * s.thickness : s.thickness * s.thickness * s.thickness;
    s.sensitivity = float(classSensitivity(l, cls));
    return s;
}

// Crystal k of a cell, from its own key: independent of exposure and of the region. Its sensitivity
// class is drawn with probability proportional to the class's dye mass in the gold model.
Shape shape(const CrystalLayer& l, uint64_t ck, double cx, double cy, double cz) {
    double total = 0, u = uniform(ck, 8), acc = 0;
    for (int r = 0; r < gold::classes; ++r) total += gold::classMass(r, l.dye);
    int cls = gold::classes - 1;
    for (int r = 0; r < gold::classes; ++r)
        if (u < (acc += gold::classMass(r, l.dye) / total)) {
            cls = r;
            break;
        }
    Shape s = make(l, normal(ck, 2), uniform(ck, 6) < l.tabular, cls);
    s.x = float(cx + uniform(ck, 0));
    s.y = float(cy + uniform(ck, 1));
    s.z = float(cz + uniform(ck, 2));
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

// The crystal population as a weighted quadrature grid over (diameter deviate, shape class,
// sensitivity class): expectations over it have no sampling error, unlike a random sample.
std::vector<Shape> sample(const CrystalStock& stock, int layer) {
    const CrystalLayer& l = stock.layers[layer];
    constexpr int nodes = 64;
    constexpr double range = 6, dz = 2 * range / nodes;
    std::vector<Shape> v;
    v.reserve(2 * nodes * gold::classes);
    for (int t = 0; t < 2; ++t) {
        double share = t ? l.tabular : 1 - l.tabular;
        for (int r = 0; r < gold::classes; ++r) {
            double mass = gold::classMass(r, l.dye);
            if (share <= 0 || mass <= 0) continue;
            for (int i = 0; i < nodes; ++i) {
                double zd = -range + (i + .5) * dz;
                Shape s = make(l, zd, t, r);
                s.weight = float(share * mass * std::exp(-zd * zd / 2));
                v.push_back(s);
            }
        }
    }
    return v;
}

double meanVolume(const std::vector<Shape>& v) {
    double sum = 0, weight = 0;
    for (const Shape& s : v) sum += s.weight * s.volume, weight += s.weight;
    return sum / weight;
}

// Expected dye density at relative exposure h and development d, from the calibration sample.
double expected(const CrystalLayer& l, const std::vector<Shape>& v, double photons, double h, const Develop& d) {
    double sum = 0, volume = 0;
    for (const Shape& s : v) {
        double p = latentChance(h * photons * l.qe * s.area * s.sensitivity);
        sum += s.weight * s.volume * (d.pdev * p + d.fog * (1 - p));
        volume += s.weight * s.volume;
    }
    return l.yield * d.dev * l.fraction * (l.top - l.bottom) * sum / volume;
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

// Adds mass m (density x output pixel area) as a 2D Gaussian centred at (x, y) um, integrated exactly
// over each output pixel with erf, truncated to the pixels within 3 sigma and renormalised so the
// whole mass lands. Output pixel (i, j) covers [(gx + i) px, (gx + i + 1) px) in um.
void splat(double* plane, double m, double x, double y, double sigma, double px, long gx, long gy, int ow, int oh,
           std::vector<double>& wx, std::vector<double>& wy) {
    const double root2 = sigma * std::sqrt(2.);
    auto part = [&](long a, long b, double c) { return .5 * (std::erf(((b + 1) * px - c) / root2) - std::erf((a * px - c) / root2)); };
    const long x0 = long(std::floor((x - 3 * sigma) / px)), x1 = long(std::floor((x + 3 * sigma) / px));
    const long y0 = long(std::floor((y - 3 * sigma) / px)), y1 = long(std::floor((y + 3 * sigma) / px));
    const long ax = std::max(x0, gx), bx = std::min(x1, gx + ow - 1), ay = std::max(y0, gy), by = std::min(y1, gy + oh - 1);
    if (ax > bx || ay > by) return;
    m /= part(x0, x1, x) * part(y0, y1, y);
    wx.resize(size_t(bx - ax + 1));
    wy.resize(size_t(by - ay + 1));
    for (long i = ax; i <= bx; ++i) wx[i - ax] = part(i, i, x);
    for (long j = ay; j <= by; ++j) wy[j - ay] = part(j, j, y);
    for (long j = ay; j <= by; ++j)
        for (long i = ax; i <= bx; ++i) plane[size_t(j - gy) * ow + (i - gx)] += m * wx[i - ax] * wy[j - ay];
}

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
                        // Gaussian dye cloud; its integral through depth is a 2D Gaussian of the same mass.
                        splat(plane, l.yield * s.volume * d.dev / (px * px), s.x, s.y, d.sigma * s.diameter, px, gx,
                              gy, ow, oh, wx, wy);
                    }
                }
    }
}

uint64_t seedKey(const CrystalStock& stock, uint32_t seed, int frame) {
    return key(key(stock.id, seed), uint64_t(uint32_t(frame)));
}

// Relative exposure per layer of the region plus margin, as gold::render: projection, reference unit,
// ev and push speed, halation. `planes` must outlive the returned field.
Field exposure(const CrystalStock& stock, const CrystalSettings& s, const Develop& d, int fullWidth, int fullHeight,
               const CrystalRegion& r, const Image& linear, std::vector<std::vector<float>>& planes) {
    const int bw = r.width + 2 * r.margin, bh = r.height + 2 * r.margin;
    if (r.width <= 0 || r.height <= 0 || r.margin < 0 || r.scale < 1 || fullWidth <= 0 || fullHeight <= 0)
        throw std::invalid_argument("Invalid crystal region");
    if (linear.width != bw || linear.height != bh) throw std::invalid_argument("Input must cover the region plus margin");
    const double pitch = s.gate * 1000 / std::max(fullWidth, fullHeight);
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
    planes.assign(layers, std::vector<float>(size_t(bw) * bh));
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
    return field;
}

// Scan: dye densities through the gold scanner and inversion. Mono silver is neutral: it is
// carried as the dye mix that gold renders as grey at the grey exposure, then reduced to luma.
Image scan(const CrystalStock& stock, const std::vector<double>& density, int ow, int oh) {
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
            for (size_t L = 0; L < stock.layers.size(); ++L) dye[stock.layers[L].dye] += float(density[L * n + p]);
        gold::Vec3 v = gold::positive(dye);
        if (stock.mono) v.fill(v[0] * luma[0] + v[1] * luma[1] + v[2] * luma[2]);
        for (int c = 0; c < 3; ++c) out.data[p * 3 + c] = gold::encode(v[c]);
    }
    return out;
}

// Linear interpolation of a grain record at relative exposure h.
double lookup(const std::vector<float>& t, double h) {
    double x = std::clamp((std::log10(std::max(h, 1e-30)) - grainLogH0) / grainStep, 0., grainCount - 1.);
    int i = std::min(int(x), grainCount - 2);
    return t[i] + (t[i + 1] - t[i]) * (x - i);
}

bool nominal(const CrystalSettings& s) { return s.time == 100 && s.temp == 38 && s.push == 0; }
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
        grainRecord(stock, L, CrystalSettings{}, l.mean, l.power, l.sigma);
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
    // Fitted by tools/crystal_fit to gold's curves and 48 um RMS granularity 5 (docs/crystal.md).
    const float diameter[3] = {.285f, .285f, .285f}, spread[3] = {.156f, .165f, .145f};
    const float fraction[3] = {.369f, .346f, .365f};
    for (int c = 0; c < 3; ++c) {
        CrystalLayer l;
        l.dye = c;
        l.diameter = diameter[c];
        l.spread = spread[c];
        l.fraction = fraction[c];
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
    l.dye = 1;  // sensitivity classes of the gold green layer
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
    const Develop d = develop(stock, s);
    std::vector<std::vector<float>> planes;
    const Field field = exposure(stock, s, d, fullWidth, fullHeight, r, linear, planes);
    const double px = field.pitch / r.scale;
    const int ow = r.width * r.scale, oh = r.height * r.scale;
    std::vector<double> density(stock.layers.size() * ow * oh);
    if (inspect) {
        inspect->crystals.clear();
        inspect->total = 0;
        inspect->developed.assign(size_t(ow) * oh, 0);
    }
    simulate(stock, d, seedKey(stock, seed, frame), -1, field, long(r.x) * r.scale, long(r.y) * r.scale, px, ow, oh,
             density, inspect);
    if (inspect) inspect->density.assign(density.begin(), density.end());
    return scan(stock, density, ow, oh);
}

void grainRecord(const CrystalStock& stock, int layer, const CrystalSettings& s, std::vector<float>& mean,
                 std::vector<float>& power, std::vector<float>& sigma) {
    const CrystalLayer& l = stock.layers.at(size_t(layer));
    const Develop d = develop(stock, s);
    const auto v = sample(stock, layer);
    double weight = 0;
    for (const Shape& c : v) weight += c.weight;
    // Developed crystals form a marked Poisson process, so (Campbell) the dye density has mean
    // n E[P m] and noise power spectrum n E[P m^2 exp(-4 pi^2 sigma^2 f^2)]: n crystals per um^2,
    // P development chance, m dye mass (density um^2), sigma the cloud of each crystal.
    const double perArea = l.fraction / meanVolume(v) * (l.top - l.bottom);
    mean.assign(grainCount, 0);
    power.assign(grainCount, 0);
    sigma.assign(grainCount, 0);
    for (int i = 0; i < grainCount; ++i) {
        const double h = std::pow(10., grainLogH0 + i * grainStep);
        double m = 0, w = 0, inverse = 0;
        for (const Shape& c : v) {
            double p = latentChance(h * l.photons * l.qe * c.area * c.sensitivity);
            double chance = d.pdev * p + d.fog * (1 - p), mass = l.yield * c.volume * d.dev;
            double u = c.weight * chance * mass * mass, cloud = d.sigma * c.diameter;
            m += c.weight * chance * mass;
            w += u;
            inverse += u / (cloud * cloud);
        }
        mean[i] = float(perArea * m / weight);
        power[i] = float(perArea * w / weight);
        // One Gaussian for the mixture of cloud sizes: the one with the same point variance.
        sigma[i] = float(std::sqrt(w / inverse));
    }
}

Image renderStatistical(const CrystalStock& stock, const CrystalSettings& s, uint32_t seed, int frame, int fullWidth,
                        int fullHeight, const CrystalRegion& r, const Image& linear, std::vector<float>* out) {
    const Develop d = develop(stock, s);
    std::vector<std::vector<float>> planes;
    const Field field = exposure(stock, s, d, fullWidth, fullHeight, r, linear, planes);
    const double px = field.pitch / r.scale;
    const int ow = r.width * r.scale, oh = r.height * r.scale;
    const long gx = long(r.x) * r.scale, gy = long(r.y) * r.scale;
    const size_t n = size_t(ow) * oh;
    const uint64_t noiseKey = key(seedKey(stock, seed, frame), 0x57a7);
    std::vector<double> density(stock.layers.size() * n);
    std::vector<float> mean, power, sigma;
    std::vector<double> wx, wy;
    for (int L = 0; L < int(stock.layers.size()); ++L) {
        const CrystalLayer& l = stock.layers[L];
        if (l.mean.size() != size_t(grainCount)) throw std::logic_error("Crystal stock is not calibrated");
        if (nominal(s)) mean = l.mean, power = l.power, sigma = l.sigma;
        else grainRecord(stock, L, s, mean, power, sigma);
        double* plane = &density[size_t(L) * n];
        for (int j = 0; j < oh; ++j)
            for (int i = 0; i < ow; ++i)
                plane[size_t(j) * ow + i] = lookup(mean, field.at(L, (gx + i + .5) * px, (gy + j + .5) * px));
        // Noise: every pixel of the output grid emits one Gaussian of the record's sigma at a hashed
        // position inside it, with a normal amplitude of variance power / px^2. This is the crystal
        // engine's process with one cloud per pixel: the same power at zero frequency, and the same
        // spectrum and pixel variance for a single cloud size. Hashed by global pixel, so regions agree.
        const int reach = int(std::ceil(3 * *std::max_element(sigma.begin(), sigma.end()) / px)) + 1;
        const uint64_t layerKey = key(noiseKey, uint64_t(L));
        for (long j = gy - reach; j < gy + oh + reach; ++j)
            for (long i = gx - reach; i < gx + ow + reach; ++i) {
                uint64_t k = key(layerKey, (uint64_t(uint32_t(j)) << 32) | uint32_t(i));
                double x = (i + uniform(k, 2)) * px, y = (j + uniform(k, 3)) * px, h = field.at(L, x, y);
                double amp = std::sqrt(std::max(lookup(power, h), 0.)) / px * normal(k, 0);
                splat(plane, amp, x, y, lookup(sigma, h), px, gx, gy, ow, oh, wx, wy);
            }
    }
    if (out) out->assign(density.begin(), density.end());
    return scan(stock, density, ow, oh);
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
