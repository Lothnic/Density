#include "film/crystal.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <bit>
#include <cstring>
#include <stdexcept>

#ifdef WITH_VULKAN
#include "film.h"
#endif

namespace {
constexpr double pi = 3.14159265358979323846;
using std::abs;
using std::clamp;
using std::exp;
using std::floor;
using std::sqrt;
using std::max;
using std::min;
constexpr int sampleCount = 4096;  // calibration sample per layer
const float pan[3] = {.3f, .45f, .25f};          // panchromatic layer weights (1.0 catalogue.PAN)
const float luma[3] = {.2126f, .7152f, .0722f};

// The per-cell simulation shared with crystal.comp. `param` reads the layout in crystal.inc.
#define D(x) x
#define FREXP(x, e) std::frexp(x, &e)
#define HIT_CAP 200
#define BITS(u) std::bit_cast<double>(uint64_t(u))
struct Kernel {
    const double* params = nullptr;
    const float* planes = nullptr;
    uint64_t seedKey = 0;
    double* density = nullptr;  // layers x oh x ow
    CrystalInspect* inspect = nullptr;
    bool listOnly = false;  // only list crystals in inspect->box: no dye, counts or masks
    double param(int i) const { return params[i]; }
    float plane(int i) const { return planes[i]; }
#include "film/crystal.inc"
    void deposit(int L, int i, int j, double v) {
        if (listOnly) return;
        const int ow = int(params[C_OW]), oh = int(params[C_OH]);
        density[(size_t(L) * oh + j) * ow + i] += v;
    }
    void tally(int L, int i, int j, float x, float y, float z, float diameter, float thickness, double photons,
               int hits, bool tabular, bool latent, bool developed) {
        if (!inspect) return;
        const int ow = int(params[C_OW]), oh = int(params[C_OH]);
        if (!listOnly && i >= 0 && j >= 0 && i < ow && j < oh) {
            uint64_t* c = &inspect->counts[size_t(L) * 3];
            c[0] += 1, c[1] += latent, c[2] += developed;
            if (developed) inspect->developed[size_t(j) * ow + i] |= uint8_t(1u << L);
        }
        const float* box = inspect->box;
        if (x >= box[0] && x < box[3] && y >= box[1] && y < box[4] && z >= box[2] && z < box[5]) {
            if (inspect->crystals.size() < inspect->limit)
                inspect->crystals.push_back({x, y, z, diameter, thickness, float(photons), uint16_t(std::min(hits, 65535)),
                                             uint8_t(L), tabular, latent, developed});
            ++inspect->total;
        }
    }
};
using Shape = Kernel::Shape;

// One layer's block of crystal.inc parameters (from C_L(layer)); the CDF table is filled by setup().
void layerParams(double* p, const CrystalLayer& l) {
    p[L_DIAMETER] = l.diameter, p[L_SPREAD] = l.spread, p[L_TABULAR] = l.tabular, p[L_ASPECT] = l.aspect;
    p[L_SENSITIVITY] = l.sensitivity, p[L_PHOTONS] = l.photons, p[L_QE] = l.qe, p[L_YIELD] = l.yield;
    p[L_BOTTOM] = l.bottom, p[L_TOP] = l.top, p[L_DYE] = l.dye;
}

// P(at least four hits) for a Poisson mean, the latent-image threshold of gold_physics.
double latentChance(double q) { return std::clamp(1 - std::exp(-q) * (1 + q * (1 + q * (.5 + q / 6))), 0., 1.); }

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
    std::vector<double> p(C_SIZE(1));
    layerParams(&p[C_L(0)], stock.layers[layer]);
    Kernel k;
    k.params = p.data();
    std::vector<Shape> v(sampleCount);
    uint64_t key = k.key(k.key(stock.id, 0xca11b), uint64_t(layer));
    for (int i = 0; i < sampleCount; ++i) v[i] = k.shape(C_L(0), k.key(key, uint64_t(i)), 0, 0, 0);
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

// crystal.inc parameters for an ow x oh output grid at origin (gx, gy) output pixels of px um,
// visiting every cell whose dye cloud can reach it. Exposure is constant until a caller sets C_BW.
std::vector<double> setup(const CrystalStock& stock, const Develop& d, long gx, long gy, double px, int ow, int oh) {
    const int layers = int(stock.layers.size());
    std::vector<double> p(C_SIZE(layers));
    const double reach = 3 * d.sigma * 2;  // largest crystal
    const double x0 = gx * px, y0 = gy * px, x1 = (gx + ow) * px, y1 = (gy + oh) * px;
    p[C_IPX] = 1 / px, p[C_PX] = px, p[C_GX] = double(gx), p[C_GY] = double(gy), p[C_OW] = ow, p[C_OH] = oh;
    p[C_DEV] = d.dev, p[C_PDEV] = d.pdev, p[C_FOG] = d.fog, p[C_SIGMA] = d.sigma;
    p[C_CX] = std::floor(x0 - reach) - 1, p[C_CY] = std::floor(y0 - reach) - 1;
    p[C_NX] = std::floor(x1 + reach) - p[C_CX] + 1, p[C_NY] = std::floor(y1 + reach) - p[C_CY] + 1;
    p[C_LAYERS] = layers;
    for (int L = 0; L < layers; ++L) {
        const CrystalLayer& l = stock.layers[L];
        if (l.photons <= 0 || l.yield <= 0) throw std::logic_error("Crystal stock is not calibrated");
        double* q = &p[C_L(L)];
        layerParams(q, l);
        q[L_COUNT] = l.fraction / meanVolume(sample(stock, L));  // crystals per um^3
        // Cumulative Poisson table as poisson()'s inversion accumulates it.
        double mass = Kernel{}.dexp(-q[L_COUNT]), sum = mass;
        for (int n = 0; n < 16; ++n) {
            q[L_CDF + n] = sum;
            mass *= q[L_COUNT] / double(n + 1);
            sum += mass;
        }
    }
    return p;
}

// Develops every crystal whose dye cloud reaches the output grid and integrates the clouds into
// per-layer dye density (layer `only`, or all when negative). Cells are visited in one global
// order, so overlapping regions sum identically.
void simulate(const std::vector<double>& p, const float* planes, uint64_t seedKey, int only, std::vector<double>& density,
              CrystalInspect* inspect) {
    Kernel k{p.data(), planes, seedKey, density.data(), inspect, false};
    const int cx = int(p[C_CX]), cy = int(p[C_CY]), nx = int(p[C_NX]), ny = int(p[C_NY]);
    for (int L = 0; L < int(p[C_LAYERS]); ++L) {
        if (only >= 0 && L != only) continue;
        const int bottom = int(p[C_L(L) + L_BOTTOM]), top = int(p[C_L(L) + L_TOP]);
        for (int y = cy; y < cy + ny; ++y)
            for (int x = cx; x < cx + nx; ++x)
                for (int z = bottom; z < top; ++z) {
                    const uint64_t key = k.cellKey(L, x, y, z);
                    for (int i = 0, n = k.population(L, key); i < n; ++i) k.crystal(L, x, y, z, key, i);
                }
    }
}

// Lists the crystals centred in inspect->box as simulate() would, visiting only the cells inside it.
void list(const std::vector<double>& p, const float* planes, uint64_t seedKey, CrystalInspect* inspect) {
    Kernel k{p.data(), planes, seedKey, nullptr, inspect, true};
    const float* box = inspect->box;
    auto span = [&](int first, int count, double lo, double hi, int& a, int& b) {
        a = int(std::max(double(first), std::floor(lo)));
        b = int(std::min(double(first + count - 1), std::floor(hi)));
    };
    int x0, x1, y0, y1;
    span(int(p[C_CX]), int(p[C_NX]), box[0], box[3], x0, x1);
    span(int(p[C_CY]), int(p[C_NY]), box[1], box[4], y0, y1);
    for (int L = 0; L < int(p[C_LAYERS]); ++L) {
        const int bottom = int(p[C_L(L) + L_BOTTOM]), top = int(p[C_L(L) + L_TOP]);
        int z0, z1;
        span(bottom, top - bottom, box[2], box[5], z0, z1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                for (int z = z0; z <= z1; ++z) {
                    const uint64_t key = k.cellKey(L, x, y, z);
                    for (int i = 0, n = k.population(L, key); i < n; ++i) k.crystal(L, x, y, z, key, i);
                }
    }
}

uint64_t seedKey(const CrystalStock& stock, uint32_t seed, int frame) {
    return gold::key(gold::key(stock.id, seed), uint64_t(uint32_t(frame)));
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
                   int fullHeight, const CrystalRegion& r, const Image& linear, CrystalInspect* inspect,
                   CrystalDevice device) {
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
    const size_t area = size_t(bw) * bh;
    std::vector<float> planes(layers * area);
    for (int L = 0; L < layers; ++L)
        for (size_t p = 0; p < area; ++p)
            planes[L * area + p] = stock.mono ? e[p * 3] * pan[0] + e[p * 3 + 1] * pan[1] + e[p * 3 + 2] * pan[2]
                                              : e[p * 3 + stock.layers[L].dye];
    const int ow = r.width * r.scale, oh = r.height * r.scale;
    const size_t n = size_t(ow) * oh;
    std::vector<double> prm = setup(stock, d, long(r.x) * r.scale, long(r.y) * r.scale, px, ow, oh);
    prm[C_LEFT] = (r.x - r.margin) * pitch, prm[C_TOP] = (r.y - r.margin) * pitch, prm[C_IPITCH] = 1 / pitch;
    prm[C_BW] = bw, prm[C_BH] = bh;
    for (int L = 0; L < layers; ++L) prm[C_L(L) + L_PLANE] = double(L * area);
    if (inspect) {
        inspect->crystals.clear();
        inspect->total = 0;
        inspect->developed.assign(n, 0);
        inspect->counts.assign(size_t(layers) * 3, 0);
    }
    // Mono silver is neutral: it is carried as the dye mix that gold renders as grey at the grey
    // exposure, then reduced to luma.
    gold::Vec3 grey;
    float g = float(std::pow(10., gold::reference));
    gold::latent({g, g, g}, grey);

    if (device != CrystalDevice::Cpu) {
#ifdef WITH_VULKAN
        // Buffer of crystal.comp: params (double), planes (float), density (int64, 2^-32 units),
        // developed masks and per-layer counts (uint), sRGB (float), scan tables (float).
        std::vector<float> tables{float(stock.mono), grey[0] / stock.layers[0].grey, grey[1] / stock.layers[0].grey,
                                  grey[2] / stock.layers[0].grey};
        std::vector<float> scan = gold::scanTables();
        tables.insert(tables.end(), scan.begin(), scan.end());
        size_t at = prm.size() * 8;
        auto place = [&](size_t bytes, size_t unit) {
            at = (at + 7) / 8 * 8;
            size_t offset = at / unit;
            at += bytes;
            return int(offset);
        };
        CrystalPush push{};
        push.seedKey = seedKey(stock, seed, frame);
        push.planes = place(planes.size() * 4, 4);
        push.density = place(layers * n * 8, 8);
        push.mask = place(n * 4, 4);
        push.counts = place(size_t(layers) * 3 * 4, 4);
        push.rgb = place(n * 12, 4);
        push.tables = place(tables.size() * 4, 4);
        std::vector<uint64_t> buffer((at + 7) / 8);
        char* bytes = reinterpret_cast<char*>(buffer.data());
        std::memcpy(bytes, prm.data(), prm.size() * 8);
        std::memcpy(bytes + push.planes * 4, planes.data(), planes.size() * 4);
        std::memcpy(bytes + push.tables * 4, tables.data(), tables.size() * 4);
        try {
            crystalDispatch(bytes, buffer.size() * 8, push, uint32_t(prm[C_NX]), uint32_t(prm[C_NY]), uint32_t(ow),
                            uint32_t(oh));
            Image out(ow, oh);
            std::memcpy(out.data.data(), bytes + push.rgb * 4, n * 12);
            if (inspect) {
                const int64_t* acc = reinterpret_cast<const int64_t*>(bytes) + push.density;
                inspect->density.resize(layers * n);
                for (size_t i = 0; i < layers * n; ++i) inspect->density[i] = float(double(acc[i]) * 0x1p-32);
                const uint32_t* words = reinterpret_cast<const uint32_t*>(bytes);
                for (size_t i = 0; i < n; ++i) inspect->developed[i] = uint8_t(words[push.mask + i]);
                for (int i = 0; i < layers * 3; ++i) inspect->counts[i] = words[push.counts + i];
                list(prm, planes.data(), push.seedKey, inspect);
            }
            return out;
        } catch (const std::exception&) {
            if (device == CrystalDevice::Vulkan) throw;
        }
#else
        if (device == CrystalDevice::Vulkan) throw std::runtime_error("Vulkan disabled in this build");
#endif
    }

    std::vector<double> density(layers * n);
    simulate(prm, planes.data(), seedKey(stock, seed, frame), -1, density, inspect);
    if (inspect) inspect->density.assign(density.begin(), density.end());
    // Scan: dye densities through the gold scanner and inversion.
    Image out(ow, oh);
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
    std::vector<double> prm = setup(stock, develop(stock, s), 0, 0, pixel, n, n);
    prm[C_CONSTANT] = h;
    simulate(prm, nullptr, seedKey(stock, seed, 0), layer, density, nullptr);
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
