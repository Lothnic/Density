#include "film/crystal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <bit>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#ifdef _OPENMP
#include <omp.h>
#endif

#ifdef WITH_VULKAN
#include "film.h"
#endif

using gold::key;
using gold::normal;
using gold::uniform;

namespace {
constexpr double pi = 3.14159265358979323846, ln10 = 2.30258509299404568402;
using std::abs;
using std::clamp;
using std::exp;
using std::floor;
using std::sqrt;
using std::max;
using std::min;
const float pan[3] = {.3f, .45f, .25f};          // panchromatic layer weights (1.0 catalogue.PAN)
const float luma[3] = {.2126f, .7152f, .0722f};

// The per-cell simulation shared with crystal.comp. `param` reads the layout in crystal.inc.
#define D(x) x
#define FREXP(x, e) std::frexp(x, &e)
#define HIT_CAP 65535  // listings store hits as uint16
#define BITS(u) std::bit_cast<double>(uint64_t(u))
struct Kernel {
    const double* params = nullptr;
    const float* planes = nullptr;
    uint64_t seedKey = 0;
    double* density = nullptr;  // coatings x oh x ow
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
        L = int(params[C_L(L) + L_OWNER]);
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

// One coating with the layer it belongs to: a CrystalPart, or a whole layer that has none.
struct Coating {
    int layer = 0, dye = 0;
    double bottom = 0, top = 0, fraction = 0, diameter = 0, spread = 0, tabular = 0, aspect = 0, qe = 0;
    double photons = 0, yield = 0, limit = 0;  // limit 0: none
    double rate[gold::classes] = {}, share[gold::classes] = {};  // relative sensitivity and share of the crystals
};

std::vector<Coating> coatings(const CrystalStock& stock, int only = -1) {
    static_assert(gold::classes == 16);
    std::vector<Coating> out;
    for (int L = 0; L < int(stock.layers.size()); ++L) {
        if (only >= 0 && L != only) continue;
        const CrystalLayer& l = stock.layers[L];
        Coating c;
        c.layer = L, c.dye = l.dye, c.tabular = l.tabular, c.aspect = l.aspect, c.qe = l.qe;
        // Relative sensitivity of gold latent class r: its rate over the middle rate, to the power of the
        // layer's calibrated spread exponent.
        const double middle = std::sqrt(double(stock.film->rate[0]) * stock.film->rate[gold::classes - 1]);
        for (int r = 0; r < gold::classes; ++r) c.rate[r] = std::pow(stock.film->rate[r] / middle, l.sensitivity);
        if (l.parts.empty()) {
            c.bottom = l.bottom, c.top = l.top, c.fraction = l.fraction, c.diameter = l.diameter, c.spread = l.spread;
            c.photons = l.photons, c.yield = l.yield;
            // Sensitivity classes drawn with probability proportional to the class's gold dye mass.
            for (int r = 0; r < gold::classes; ++r) c.share[r] = stock.film->mass[r][l.dye];
            out.push_back(c);
        }
        for (const CrystalPart& p : l.parts) {
            c.bottom = p.bottom, c.top = p.top, c.fraction = p.fraction, c.diameter = p.diameter, c.spread = p.spread;
            c.photons = p.photons, c.yield = p.yield, c.limit = p.limit;
            std::copy(p.share, p.share + gold::classes, c.share);
            out.push_back(c);
        }
    }
    return out;
}

// A crystal population node for expectations: geometry, sensitivity and quadrature weight.
struct Shape { float diameter, thickness, area, volume, sensitivity, weight; bool tabular; };

// Geometry from a diameter normal deviate, shape class and sensitivity class, as crystal.inc shape().
Shape make(const Coating& l, double zd, bool tabular, int cls) {
    Shape s{};
    s.weight = 1;
    s.diameter = float(std::clamp(l.diameter * std::exp(l.spread * zd), .2, 2.));
    s.tabular = tabular;
    s.area = float(pi / 4 * s.diameter * s.diameter);  // projected area defines the ECD
    s.thickness = s.tabular ? s.diameter / l.aspect : float(s.diameter * std::sqrt(pi) / 2);
    s.volume = s.tabular ? s.area * s.thickness : s.thickness * s.thickness * s.thickness;
    s.sensitivity = float(l.rate[cls]);
    return s;
}

// One coating's block of crystal.inc parameters (from C_L(coating)).
void layerParams(double* p, const Coating& l) {
    p[L_DIAMETER] = l.diameter, p[L_SPREAD] = l.spread, p[L_TABULAR] = l.tabular, p[L_ASPECT] = l.aspect;
    p[L_PHOTONS] = l.photons, p[L_QE] = l.qe, p[L_YIELD] = l.yield;
    p[L_BOTTOM] = l.bottom, p[L_TOP] = l.top, p[L_DYE] = l.dye;
    p[L_OWNER] = l.layer, p[L_LIMIT] = l.limit;
    double total = 0, acc = 0;
    int last = 0;
    for (int r = 0; r < gold::classes; ++r) {
        total += l.share[r];
        if (l.share[r] > 0) last = r;
    }
    for (int r = 0; r < gold::classes; ++r) {
        p[L_CLASS + r] = float(l.rate[r]);
        p[L_CLASS_CDF + r] = acc += l.share[r] / total;
        if (r >= last && last < gold::classes - 1) p[L_CLASS_CDF + r] = 1;  // rounding must not draw a class it lacks
    }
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

// The crystal population as a weighted quadrature grid over (diameter deviate, shape class,
// sensitivity class): expectations over it have no sampling error, unlike a random sample.
std::vector<Shape> sample(const Coating& l) {
    constexpr int nodes = 64;
    constexpr double range = 6, dz = 2 * range / nodes;
    std::vector<Shape> v;
    v.reserve(2 * nodes * gold::classes);
    for (int t = 0; t < 2; ++t) {
        double share = t ? l.tabular : 1 - l.tabular;
        for (int r = 0; r < gold::classes; ++r) {
            double mass = l.share[r];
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

// Expected dye density of a coating without a coupler limit at relative exposure h and development d.
double expected(const Coating& l, const std::vector<Shape>& v, double photons, double h, const Develop& d) {
    double sum = 0, volume = 0;
    for (const Shape& s : v) {
        double p = latentChance(h * photons * l.qe * s.area * s.sensitivity);
        sum += s.weight * s.volume * (d.pdev * p + d.fog * (1 - p));
        volume += s.weight * s.volume;
    }
    return l.yield * d.dev * l.fraction * (l.top - l.bottom) * sum / volume;
}

// The share of a crystal's dye that finds couplers. They run short at every scale, within a pixel or not.
double coupledShare(const Coating& l, const Shape& s, const Develop& d) {
    if (!(l.limit > 0)) return 1;
    const double cloud = d.sigma * s.diameter;
    return Kernel{}.counted(float(l.yield * s.volume * d.dev / (2 * pi * cloud * cloud * l.limit)));
}

// L_SHADE for pixels of `pixel` um: how unevenly the clouds' dye lies, less what the pixels resolve, as the
// central density of the Gaussian that is as uneven. A cloud that ran short of couplers is flat-topped, with
// integral(density^2) / integral(density) = 2 limit (1 - counted(2 q) / counted(q)); a Gaussian has peak / 2.
double shade(const Coating& l, const std::vector<Shape>& v, const Develop& d, double pixel) {
    if (!(l.limit > 0)) return 0;
    Kernel k;
    double sum = 0, mass = 0;
    for (const Shape& s : v) {
        const double cloud = d.sigma * s.diameter, q = l.yield * s.volume * d.dev / (2 * pi * cloud * cloud * l.limit);
        const double once = k.counted(float(q)), twice = k.counted(float(2 * q)), dye = s.weight * s.volume * once;
        sum += dye * 4 * l.limit * (1 - twice / once) * (1 - k.resolved(float(pixel / (2 * cloud))));
        mass += dye;
    }
    return ln10 * sum / mass;
}
double coating(const Coating& l, double x, double shade) { return l.limit > 0 ? Kernel{}.coating(float(x), float(l.limit), float(shade)) : x; }
double coatingSlope(const Coating& l, double x, double shade) {
    const double e = std::max(.02 * x, 1e-3);
    return l.limit > 0 ? (coating(l, x + e, shade) - coating(l, std::max(x - e, 0.), shade)) / (x + e - std::max(x - e, 0.)) : 1;
}

// Fits the coatings of a layer to the film's curve for its dye at nominal development: the shares of the
// sensitivity classes and the yields, by non-negative least squares (Gauss-Newton on the coupler limits).
// Sizes, silver and limits, which set the grain, stay as given.
void fitCoatings(CrystalLayer& l, const Develop& d, const gold::Stock& film) {
    constexpr int points = 66, classes = gold::classes;
    const int parts = int(l.parts.size()), n = parts * classes;
    CrystalStock one;
    one.film = &film;
    l.sensitivity = 1;
    for (CrystalPart& p : l.parts) {
        if (!(p.top > p.bottom && p.fraction > 0 && p.limit > 0 && p.slowest >= 0 && p.slowest <= p.fastest && p.fastest < classes))
            throw std::invalid_argument("Invalid crystal coating");
        // A crystal of the median size receives gold's own hit rate for its class.
        p.photons = std::sqrt(double(film.rate[0]) * film.rate[classes - 1]) / (l.qe * pi / 4 * p.diameter * p.diameter);
        std::fill_n(p.share, classes, 0.);
        for (int r = p.slowest; r <= p.fastest; ++r) p.share[r] = film.mass[r][l.dye] * 1.2 + .01;
    }
    one.layers = {l};
    const std::vector<Coating> coats = coatings(one);
    std::vector<double> target(points), w(n), x(size_t(parts) * points), basis(size_t(n) * points), slope(basis);
    std::vector<std::vector<Shape>> shapes;  // of one class: the classes share their sizes
    std::vector<double> chance;  // development chance per coating, class, exposure and shape
    size_t each = 0;
    for (int k = 0; k < parts; ++k) {
        Coating c = coats[k];
        std::fill_n(c.share, classes, 0.);
        c.share[0] = 1;
        shapes.push_back(sample(c));
        each = shapes[k].size();
        for (int r = 0; r < classes; ++r) w[k * classes + r] = coats[k].share[r];
    }
    chance.resize(size_t(n) * points * each);
    for (int i = 0; i < points; ++i) {
        const double h = std::pow(10., -5 + .1 * i);
        gold::Vec3 g;
        gold::latent({float(h), float(h), float(h)}, g, nullptr, film);
        target[i] = g[l.dye];
        for (int c = 0; c < n; ++c)
            for (size_t j = 0; j < each && w[c] > 0; ++j) {
                const double p = latentChance(h * l.parts[c / classes].photons * l.qe * shapes[c / classes][j].area * coats[c / classes].rate[c % classes]);
                chance[(size_t(c) * points + i) * each + j] = d.pdev * p + d.fog * (1 - p);
            }
    }
    for (int round = 0;; ++round) {
        std::vector<double> residual = target;
        for (int k = 0; k < parts; ++k) {
            CrystalPart& p = l.parts[k];
            const double thickness = p.top - p.bottom;
            double total = 0;
            for (int r = 0; r < classes; ++r) total += w[k * classes + r];
            p.yield = std::max(total, 1e-3) / (p.fraction * thickness);
            for (int r = 0; r < classes; ++r) p.share[r] = w[k * classes + r];
            Coating now = coats[k];
            now.yield = p.yield;
            std::vector<double> part(each);
            const double hidden = shade(now, shapes[k], d, widePixel);
            const double volume = meanVolume(shapes[k]);
            double weight = 0;
            for (const Shape& s : shapes[k]) weight += s.weight;
            for (size_t j = 0; j < each; ++j)
                part[j] = shapes[k][j].weight / weight * shapes[k][j].volume / volume * coupledShare(now, shapes[k][j], d) * d.dev;
            for (int i = 0; i < points; ++i) {
                double sum = 0;
                for (int c = k * classes; c < (k + 1) * classes; ++c) {
                    double b = 0;
                    for (size_t j = 0; j < each; ++j) b += part[j] * chance[(size_t(c) * points + i) * each + j];
                    basis[size_t(c) * points + i] = b;
                    sum += w[c] * b;
                }
                const double left = coatingSlope(now, sum, hidden);
                residual[i] -= coating(now, sum, hidden) - sum * left;
                for (int c = k * classes; c < (k + 1) * classes; ++c) slope[size_t(c) * points + i] = basis[size_t(c) * points + i] * left;
            }
        }
        if (round == 13) break;
        // Normal equations with a light pull towards the last shares: classes overlap, so many mixes fit.
        std::vector<double> m(size_t(n) * n), v(n);
        for (int a = 0; a < n; ++a) {
            for (int i = 0; i < points; ++i) v[a] += slope[size_t(a) * points + i] * residual[i];
            for (int b = 0; b < n; ++b)
                for (int i = 0; i < points; ++i) m[size_t(a) * n + b] += slope[size_t(a) * points + i] * slope[size_t(b) * points + i];
            m[size_t(a) * n + a] += .023, v[a] += .02 * w[a];
        }
        for (int sweep = 0; sweep < 400; ++sweep)
            for (int a = 0; a < n; ++a) {
                const CrystalPart& p = l.parts[a / classes];
                if (a % classes < p.slowest || a % classes > p.fastest) continue;
                double g = v[a];
                for (int b = 0; b < n; ++b)
                    if (b != a) g -= m[size_t(a) * n + b] * w[b];
                w[a] = std::max(0., g / m[size_t(a) * n + a]);
            }
    }
}

// crystal.inc parameters for an ow x oh output grid at origin (gx, gy) output pixels of px um,
// visiting every cell whose dye cloud can reach it. Exposure is constant until a caller sets C_BW.
std::vector<double> setup(const CrystalStock& stock, const Develop& d, long gx, long gy, double px, int ow, int oh) {
    const std::vector<Coating> coats = coatings(stock);
    const int layers = int(coats.size());
    std::vector<double> p(C_SIZE(layers));
    const double reach = 3 * d.sigma * 2;  // largest crystal
    const double x0 = gx * px, y0 = gy * px, x1 = (gx + ow) * px, y1 = (gy + oh) * px;
    p[C_IPX] = 1 / px, p[C_PX] = px, p[C_GX] = double(gx), p[C_GY] = double(gy), p[C_OW] = ow, p[C_OH] = oh;
    p[C_DEV] = d.dev, p[C_PDEV] = d.pdev, p[C_FOG] = d.fog, p[C_SIGMA] = d.sigma;
    p[C_CX] = std::floor(x0 - reach) - 1, p[C_CY] = std::floor(y0 - reach) - 1;
    p[C_NX] = std::floor(x1 + reach) - p[C_CX] + 1, p[C_NY] = std::floor(y1 + reach) - p[C_CY] + 1;
    p[C_LAYERS] = layers;
    for (int L = 0; L < layers; ++L) {
        const Coating& l = coats[L];
        if (l.photons <= 0 || l.yield <= 0) throw std::logic_error("Crystal stock is not calibrated");
        double* q = &p[C_L(L)];
        layerParams(q, l);
        const std::vector<Shape> population = sample(l);
        q[L_COUNT] = l.fraction / meanVolume(population);  // crystals per um^3
        q[L_SHADE] = shade(l, population, d, px);
    }
    return p;
}

// Exposure planes, one per layer, are shared by the layer's coatings.
void setPlanes(std::vector<double>& p, size_t area) {
    for (int L = 0; L < int(p[C_LAYERS]); ++L) p[C_L(L) + L_PLANE] = p[C_L(L) + L_OWNER] * double(area);
}

// A photo's light: planes of width x height pixels of `pitch` um from pixel (x, y), even over each pixel.
void setLight(std::vector<double>& p, double x, double y, int width, int height, double pitch) {
    p[C_LEFT] = x * pitch, p[C_TOP] = y * pitch, p[C_IPITCH] = 1 / pitch;
    p[C_BW] = width, p[C_BH] = height, p[C_STEP] = 1;
    setPlanes(p, size_t(width) * height);
}

// Adds what a pixel reads of coating L's cloud density to its layer's dye density.
template <class T>
void addDye(const std::vector<double>& p, int L, const T* cloud, double unit, size_t n, double* density) {
    const float limit = float(p[C_L(L) + L_LIMIT]), shade = float(p[C_L(L) + L_SHADE]);
    density += size_t(p[C_L(L) + L_OWNER]) * size_t(p[C_OW]) * size_t(p[C_OH]);
    for (size_t i = 0; i < n; ++i) {
        const double x = double(cloud[i]) * unit;
        density[i] += limit > 0 ? Kernel{}.coating(float(x), limit, shade) : x;
    }
}

// Develops every crystal whose dye cloud reaches the output grid and integrates the clouds into
// per-layer dye density (layer `only`, or all when negative), added to `density`. Cells are visited in one global
// order, so overlapping regions sum identically.
void simulate(const std::vector<double>& p, const float* planes, uint64_t seedKey, int only, std::vector<double>& density,
              CrystalInspect* inspect) {
    const int cx = int(p[C_CX]), nx = int(p[C_NX]), ow = int(p[C_OW]), oh = int(p[C_OH]), layers = int(p[C_LAYERS]);
    // One strip of output rows per thread. A strip visits every cell whose clouds reach it, in the global
    // order, so each pixel sums the same terms in the same order for any number of strips.
    int strips = 1;
#ifdef _OPENMP
    strips = std::clamp(omp_get_max_threads(), 1, std::max(1, oh));
#pragma omp parallel for schedule(static, 1)
#endif
    for (int s = 0; s < strips; ++s) {
        const int r0 = int(int64_t(oh) * s / strips), rows = int(int64_t(oh) * (s + 1) / strips) - r0;
        std::vector<double> q = p, part(size_t(layers) * ow * rows);
        q[C_GY] = p[C_GY] + r0, q[C_OH] = rows;
        const double reach = 3 * p[C_SIGMA] * 2;  // as setup()
        const int y0 = std::max(int(p[C_CY]), int(std::floor(q[C_GY] * p[C_PX] - reach)) - 1);
        const int y1 = std::min(int(p[C_CY] + p[C_NY]), int(std::floor((q[C_GY] + rows) * p[C_PX] + reach)) + 1);
        CrystalInspect mine;  // counts and masks only: list() fills the box
        if (inspect) mine.limit = 0, mine.counts.assign(inspect->counts.size(), 0), mine.developed.assign(size_t(ow) * rows, 0);
        Kernel k{q.data(), planes, seedKey, part.data(), inspect ? &mine : nullptr, false};
        for (int L = 0; L < layers; ++L) {
            if (only >= 0 && int(p[C_L(L) + L_OWNER]) != only) continue;
            const int bottom = int(p[C_L(L) + L_BOTTOM]), top = int(p[C_L(L) + L_TOP]);
            for (int y = y0; y < y1; ++y)
                for (int x = cx; x < cx + nx; ++x)
                    for (int z = bottom; z < top; ++z) {
                        const uint64_t key = k.cellKey(L, x, y, z);
                        for (int i = 0, n = k.population(L, key); i < n; ++i) k.crystal(L, x, y, z, key, i);
                    }
            addDye(p, L, &part[size_t(L) * ow * rows], 1, size_t(ow) * rows, density.data() + size_t(r0) * ow);
        }
        if (!inspect) continue;
        std::copy(mine.developed.begin(), mine.developed.end(), inspect->developed.begin() + ptrdiff_t(r0) * ow);
#ifdef _OPENMP
#pragma omp critical
#endif
        for (size_t i = 0; i < mine.counts.size(); ++i) inspect->counts[i] += mine.counts[i];
    }
}

// Lists the crystals centred in inspect->box as simulate() would, visiting only the cells inside it.
void list(const std::vector<double>& p, const float* planes, uint64_t seedKey, CrystalInspect* inspect) {
    Kernel k{p.data(), planes, seedKey, nullptr, inspect, true};
    const float* box = inspect->box;
    // A centre float(cell + u) can round up onto the next cell's edge, so start one cell early.
    auto span = [&](int first, int count, double lo, double hi, int& a, int& b) {
        a = int(std::max(double(first), std::floor(lo) - 1));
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

// Exposure planes (layers x (width + 2 margin) x (height + 2 margin)) of the region, as gold::render:
// projection, reference unit, ev and push speed, halation; and the crystal.inc parameters that
// read them for the region's output grid.
std::vector<double> regionParams(const CrystalStock& stock, const CrystalSettings& s, const Develop& d, int fullWidth,
                                 int fullHeight, const CrystalRegion& r, const Image& linear, std::vector<float>& planes) {
    const int bw = r.width + 2 * r.margin, bh = r.height + 2 * r.margin;
    if (r.width <= 0 || r.height <= 0 || r.margin < 0 || r.scale < 1 || fullWidth <= 0 || fullHeight <= 0)
        throw std::invalid_argument("Invalid crystal region");
    if (linear.width != bw || linear.height != bh) throw std::invalid_argument("Input must cover the region plus margin");
    const double pitch = s.gate * 1000 / std::max(fullWidth, fullHeight), px = pitch / r.scale;
    const gold::Stock& film = *stock.film;
    const bool glows = film.glow.thickness > 0;
    gold::Mat3 proj = gold::projection(s.kelvin, film);
    float unit = float(std::pow(10., film.reference) / .18 * std::exp2(s.ev + d.speed));
    std::vector<float> e(size_t(bw) * bh * 3);
    if (glows) {
        std::transform(linear.data.begin(), linear.data.end(), e.begin(), [](float v) { return std::max(v, 0.f); });
        const int x = r.x - r.margin, y = r.y - r.margin;
        const gold::Veil back = s.halo ? gold::veil(e.data(), bw, bh, film, s.kelvin, pitch, x, y) : gold::Veil{};
        gold::exposeGlowing(e, bw, bh, film, s.kelvin, unit, s.halo, pitch, back, x, y);
    } else
    for (size_t p = 0; p < size_t(bw) * bh; ++p)
        for (int k = 0; k < 3; ++k) {
            const float* l = &linear.data[p * 3];
            e[p * 3 + k] = (std::max(l[0], 0.f) * proj[0][k] + std::max(l[1], 0.f) * proj[1][k] +
                            std::max(l[2], 0.f) * proj[2][k]) * unit;
        }
    if (s.halo && !glows) {
        const float tint[3] = {.145f, .031f, .006f};
        std::vector<float> spread = e;
        for (int k = 0; k < 3; ++k) gold::blur(spread, bw, bh, 3, k, 80 / pitch);
        for (size_t i = 0; i < e.size(); ++i) e[i] += float(s.halo) * tint[i % 3] * spread[i];
    }
    const int layers = int(stock.layers.size());
    const size_t area = size_t(bw) * bh;
    planes.assign(layers * area, 0);
    for (int L = 0; L < layers; ++L)
        for (size_t p = 0; p < area; ++p)
            planes[L * area + p] = stock.mono ? e[p * 3] * pan[0] + e[p * 3 + 1] * pan[1] + e[p * 3 + 2] * pan[2]
                                              : e[p * 3 + stock.layers[L].dye];
    std::vector<double> prm = setup(stock, d, long(r.x) * r.scale, long(r.y) * r.scale, px, r.width * r.scale,
                                    r.height * r.scale);
    prm[C_LEFT] = (r.x - r.margin) * pitch, prm[C_TOP] = (r.y - r.margin) * pitch, prm[C_IPITCH] = 1 / pitch;
    prm[C_BW] = bw, prm[C_BH] = bh;
    setPlanes(prm, area);
    return prm;
}

// Mono silver is neutral: it is carried as the dye mix that gold renders as grey at the grey
// exposure (this, over the layer's grey density), then reduced to luma.
gold::Vec3 monoDye(const CrystalStock& stock) {
    gold::Vec3 grey;
    float g = float(std::pow(10., stock.film->reference));
    gold::latent({g, g, g}, grey, nullptr, *stock.film);
    for (float& v : grey) v /= stock.layers[0].grey;
    return grey;
}

// Scan: dye densities (layers x oh x ow) through the gold scanner and inversion.
Image scan(const CrystalStock& stock, const std::vector<double>& density, int ow, int oh) {
    const gold::Vec3 grey = monoDye(stock);
    Image out(ow, oh);
    const size_t n = size_t(ow) * oh;
    for (size_t p = 0; p < n; ++p) {
        gold::Vec3 dye{};
        if (stock.mono)
            for (int c = 0; c < 3; ++c) dye[c] = float(density[p] * grey[c]);
        else
            for (size_t L = 0; L < stock.layers.size(); ++L) dye[stock.layers[L].dye] += float(density[L * n + p]);
        gold::Vec3 v = gold::positive(dye, *stock.film);
        if (stock.mono) v.fill(v[0] * luma[0] + v[1] * luma[1] + v[2] * luma[2]);
        for (int c = 0; c < 3; ++c) out.data[p * 3 + c] = gold::encode(v[c]);
    }
    return out;
}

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

// Linear interpolation of a grain record at relative exposure h.
double lookup(const std::vector<float>& t, double h) {
    double x = std::clamp((std::log10(std::max(h, 1e-30)) - grainLogH0) / grainStep, 0., grainCount - 1.);
    int i = std::min(int(x), grainCount - 2);
    return t[i] + (t[i + 1] - t[i]) * (x - i);
}

uint64_t seedKey(const CrystalStock& stock, uint32_t seed, int frame) {
    return gold::key(gold::key(stock.id, seed), uint64_t(uint32_t(frame)));
}
#ifdef WITH_VULKAN
// crystal.comp's buffer: params (double), planes (float), density (int64, 2^-32 units), developed masks
// (uint), per-layer counts (int64), sRGB (float), scan tables (float), crystals for the exact pass (uint).
struct Developed {
    std::vector<uint64_t> buffer;
    CrystalPush push{};
    const int64_t* longs(int at) const { return reinterpret_cast<const int64_t*>(buffer.data()) + at; }
    const uint32_t* words(int at) const { return reinterpret_cast<const uint32_t*>(buffer.data()) + at; }
    const float* floats(int at) const { return reinterpret_cast<const float*>(buffer.data()) + at; }
};
// Develops and scans the output grid of `prm` on the GPU. Throws without a capable device.
// `room`: crystals the exact pass can take (0: one in 1000, three times what a photo needs).
Developed developOnGpu(const CrystalStock& stock, const std::vector<double>& prm, const std::vector<float>& planes,
                       uint64_t seedKey, int room = 0) {
    const int layers = int(prm[C_LAYERS]);
    const size_t n = size_t(prm[C_OW]) * size_t(prm[C_OH]);
    const gold::Vec3 grey = monoDye(stock);
    std::vector<float> tables{float(stock.mono), grey[0], grey[1], grey[2]};
    std::vector<float> scan = gold::scanTables(*stock.film);
    tables.insert(tables.end(), scan.begin(), scan.end());
    // Cell population CDF per coating (64 steps of poisson()'s recurrence, -1: use the exact sampler), then
    // 48 floats per coating for fast() in crystal.comp: the values below, class sensitivities, class CDF.
    for (int L = 0; L < layers; ++L) {
        const double mean = prm[C_L(L) + L_COUNT];
        Kernel k;
        double q = k.dexp(-mean), c = q;
        for (int i = 0; i < 64; ++i) {
            tables.push_back(mean < 30 ? float(c) : -1.f);
            q *= mean / double(i + 1);
            c += q;
        }
    }
    for (int L = 0; L < layers; ++L) {
        const double* l = &prm[C_L(L)];
        const double ipx = prm[C_IPX];
        for (double v : {ipx, prm[C_IPITCH], l[L_TABULAR], l[L_DIAMETER], l[L_SPREAD], l[L_ASPECT], l[L_PHOTONS] * l[L_QE],
                         l[L_YIELD] * prm[C_DEV] * ipx * ipx, prm[C_SIGMA] * ipx, prm[C_PDEV], prm[C_FOG], prm[C_CONSTANT],
                         prm[C_OW], prm[C_OH], prm[C_BW], prm[C_BH]})
            tables.push_back(float(v));
        for (int r = 0; r < 32; ++r) tables.push_back(float(l[L_CLASS + r]));
    }
    // Sensitivity per bucket of the class draw, -1 where a class boundary is in or next to the bucket.
    constexpr int buckets = 1024;
    for (int L = 0; L < layers; ++L) {
        const double* l = &prm[C_L(L)];
        for (int i = 0; i < buckets; ++i) {
            int r = 0;
            while (r < 15 && double(i + 1) / buckets + 1e-5 >= l[L_CLASS_CDF + r]) ++r;
            const bool whole = r == 0 || double(i) / buckets - 1e-5 > l[L_CLASS_CDF + r - 1];
            tables.push_back(whole ? float(l[L_CLASS + r]) : -1.f);
        }
    }
    uint32_t depth = 0;
    for (int L = 0; L < layers; ++L) depth += uint32_t(prm[C_L(L) + L_TOP] - prm[C_L(L) + L_BOTTOM]);
    size_t at = prm.size() * 8;
    auto place = [&](size_t bytes, size_t unit) {
        at = (at + 7) / 8 * 8;
        size_t offset = at / unit;
        at += bytes;
        return int(offset);
    };
    Developed out;
    CrystalPush& push = out.push;
    push.seedKey = seedKey;
    push.planes = place(planes.size() * 4, 4);
    push.density = place(layers * n * 8, 8);
    push.mask = place(n * 4, 4);
    push.counts = place(size_t(layers) * 3 * 8, 8);
    push.rgb = place(n * 12, 4);
    push.tables = place(tables.size() * 4, 4);
    if (!room) {
        double crystals = 0;
        for (int L = 0; L < layers; ++L) crystals += prm[C_L(L) + L_COUNT] * (prm[C_L(L) + L_TOP] - prm[C_L(L) + L_BOTTOM]);
        room = int(std::min(crystals * prm[C_NX] * prm[C_NY] / 1000, 4e6)) + 1024;
    }
    push.room = room;
    push.list = place(size_t(push.room) * 8 + 4, 4);
    out.buffer.resize((at + 7) / 8);
    char* bytes = reinterpret_cast<char*>(out.buffer.data());
    std::memcpy(bytes, prm.data(), prm.size() * 8);
    std::memcpy(bytes + push.planes * 4, planes.data(), planes.size() * 4);
    std::memcpy(bytes + push.tables * 4, tables.data(), tables.size() * 4);
    crystalDispatch(bytes, out.buffer.size() * 8, push, uint32_t(prm[C_NX]), uint32_t(prm[C_NY]), depth, uint32_t(prm[C_OW]),
                    uint32_t(prm[C_OH]));
    const uint32_t listed = out.words(push.list)[0];
    if (listed > uint32_t(push.room)) return developOnGpu(stock, prm, planes, seedKey, int(listed) + 1024);
    return out;
}
#endif
}  // namespace

void calibrate(CrystalStock& stock) {
    if (stock.layers.empty() || (stock.mono && stock.layers.size() != 1))
        throw std::invalid_argument("A stock needs layers; a mono stock exactly one");
    Develop nominal = develop(stock, CrystalSettings{});
    const double grey = std::pow(10., stock.film->reference);
    for (int L = 0; L < int(stock.layers.size()); ++L) {
        CrystalLayer& l = stock.layers[L];
        if (!l.parts.empty()) {
            fitCoatings(l, nominal, *stock.film);
            grainRecord(stock, L, CrystalSettings{}, l.mean, l.power, l.sigma);
            continue;
        }
        if (!(l.top > l.bottom && l.fraction > 0 && l.grey > 0 && l.dmax > l.grey))
            throw std::invalid_argument("Invalid crystal layer");
        // Every crystal developed: dye = yield x silver volume per um^2 x development.
        l.yield = l.dmax / (l.fraction * (l.top - l.bottom) * nominal.pdev);
        // Wider sensitivity spread flattens the curve: bisect it for gamma, photons for grey at each step.
        double slo = 0, shi = 5;
        for (int j = 0; j < 30; ++j) {
            l.sensitivity = (slo + shi) / 2;
            const Coating c = coatings(stock, L)[0];
            auto v = sample(c);
            double lo = -5, hi = 12;  // log10 photons per um^2 at relative exposure 1
            for (int i = 0; i < 40; ++i) {
                double mid = (lo + hi) / 2;
                (expected(c, v, std::pow(10., mid), grey, nominal) < l.grey ? lo : hi) = mid;
            }
            l.photons = std::pow(10., (lo + hi) / 2);
            double slope = expected(c, v, l.photons, grey * std::sqrt(10.), nominal) -
                           expected(c, v, l.photons, grey / std::sqrt(10.), nominal);
            (slope > l.gamma ? slo : shi) = l.sensitivity;
        }
        grainRecord(stock, L, CrystalSettings{}, l.mean, l.power, l.sigma);
    }
}

void scaleCrystals(CrystalStock& stock, double factor) {
    for (CrystalLayer& l : stock.layers) {
        l.diameter = float(l.diameter * factor);
        for (CrystalPart& p : l.parts) p.diameter = float(p.diameter * factor);
    }
    calibrate(stock);
}

CrystalStock colourStock(const gold::Stock& film) {
    CrystalStock s;
    s.id = film.id;
    s.film = &film;
    gold::Vec3 grey, up, down;
    float g = float(std::pow(10., film.reference)), r = float(std::sqrt(10.));
    gold::latent({g, g, g}, grey, nullptr, film);
    gold::latent({g * r, g * r, g * r}, up, nullptr, film);
    gold::latent({g / r, g / r, g / r}, down, nullptr, film);
    const float depth[3] = {0, 4, 8};
    for (int c = 0; c < 3; ++c) {
        CrystalLayer l;
        l.dye = c;
        l.bottom = depth[c];
        l.top = depth[c] + 3;
        for (int k = 0; k < 3; ++k) {  // 1 um each, the fastest on top
            const gold::Coat& p = film.coats[c][k];
            l.parts.push_back({l.bottom + 2 - k, l.bottom + 3 - k, p.fraction, p.diameter, p.spread, p.limit, p.slowest, p.fastest});
        }
        l.grey = grey[c];
        l.gamma = up[c] - down[c];
        l.dmax = film.dmax[c];
        l.base = film.base[c];
        s.layers.push_back(l);
    }
    calibrate(s);
    return s;
}

CrystalStock monoStock() {
    CrystalStock s;
    s.id = 0x100b;
    s.mono = true;
    s.cloud = .4f, s.growth = .7f;  // silver stays where its crystal was: no dye spreads around it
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
    int halo = !s.halo ? 0 : stock.film->glow.thickness > 0 ? int(gold::glowReach / pitch) + 2 : int(4 * 80 / pitch + .5);
    return halo + int(std::ceil((6 * develop(stock, s).sigma + 1) / pitch)) + 2;
}

Image renderRegion(const CrystalStock& stock, const CrystalSettings& s, uint32_t seed, int frame, int fullWidth,
                   int fullHeight, const CrystalRegion& r, const Image& linear, CrystalInspect* inspect,
                   CrystalDevice device) {
    const Develop d = develop(stock, s);
    std::vector<float> planes;
    std::vector<double> prm = regionParams(stock, s, d, fullWidth, fullHeight, r, linear, planes);
    const int layers = int(stock.layers.size());
    const int ow = r.width * r.scale, oh = r.height * r.scale;
    const size_t n = size_t(ow) * oh;
    if (inspect) {
        inspect->crystals.clear();
        inspect->total = 0;
        inspect->developed.assign(n, 0);
        inspect->counts.assign(size_t(layers) * 3, 0);
    }

    if (device != CrystalDevice::Cpu) {
#ifdef WITH_VULKAN
        try {
            const Developed gpu = developOnGpu(stock, prm, planes, seedKey(stock, seed, frame));
            Image out(ow, oh);
            std::memcpy(out.data.data(), gpu.floats(gpu.push.rgb), n * 12);
            const bool rescan = stock.film != &gold::goldStock();  // the shader's paper balance is Gold's
            if (inspect || rescan) {
                std::vector<double> density(layers * n);
                for (int L = 0; L < int(prm[C_LAYERS]); ++L)
                    addDye(prm, L, gpu.longs(gpu.push.density) + L * n, 0x1p-32, n, density.data());
                if (rescan) out = scan(stock, density, ow, oh);
                if (!inspect) return out;
                inspect->density.assign(density.begin(), density.end());
                const uint32_t* mask = gpu.words(gpu.push.mask);
                for (size_t i = 0; i < n; ++i) inspect->developed[i] = uint8_t(mask[i]);
                const int64_t* counts = gpu.longs(gpu.push.counts);
                for (int i = 0; i < layers * 3; ++i) inspect->counts[i] = uint64_t(counts[i]);
                list(prm, planes.data(), gpu.push.seedKey, inspect);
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
    if (inspect) list(prm, planes.data(), seedKey(stock, seed, frame), inspect);
    if (inspect) inspect->density.assign(density.begin(), density.end());
    return scan(stock, density, ow, oh);
}

void grainRecord(const CrystalStock& stock, int layer, const CrystalSettings& s, std::vector<float>& mean,
                 std::vector<float>& power, std::vector<float>& sigma, double pixel) {
    const Develop d = develop(stock, s);
    std::vector<double> m(grainCount), w(grainCount), inverse(grainCount);
    // Developed crystals form a marked Poisson process, so (Campbell) a coating's cloud density has mean
    // n E[P m] and noise power spectrum n E[P m^2 exp(-4 pi^2 sigma^2 f^2)]: n crystals per um^2,
    // P development chance, m coupled dye mass (density um^2), sigma the cloud of each crystal. coating()
    // bends the mean, and its slope there scales the noise.
    for (const Coating& l : coatings(stock, layer)) {
        const auto v = sample(l);
        double weight = 0;
        for (const Shape& c : v) weight += c.weight;
        const double perArea = l.fraction / meanVolume(v) * (l.top - l.bottom) / weight;
        std::vector<double> mass;
        for (const Shape& c : v) mass.push_back(l.yield * c.volume * d.dev * coupledShare(l, c, d));
        const double hidden = shade(l, v, d, pixel);
        for (int i = 0; i < grainCount; ++i) {
            const double h = std::pow(10., grainLogH0 + i * grainStep);
            double x = 0, x2 = 0, inv = 0;
            for (size_t j = 0; j < v.size(); ++j) {
                const Shape& c = v[j];
                double p = latentChance(h * l.photons * l.qe * c.area * c.sensitivity);
                double chance = d.pdev * p + d.fog * (1 - p), cloud = d.sigma * c.diameter;
                double u = c.weight * chance * mass[j] * mass[j];
                x += c.weight * chance * mass[j];
                x2 += u;
                inv += u / (cloud * cloud);
            }
            const double slope = coatingSlope(l, perArea * x, hidden);
            m[i] += coating(l, perArea * x, hidden);
            w[i] += slope * slope * perArea * x2;
            inverse[i] += slope * slope * perArea * inv;
        }
    }
    mean.assign(m.begin(), m.end());
    power.assign(w.begin(), w.end());
    // One Gaussian for the mixture of cloud sizes: the one with the same point variance.
    sigma.resize(grainCount);
    for (int i = 0; i < grainCount; ++i) sigma[i] = float(std::sqrt(w[i] / inverse[i]));
}

namespace {
// Both the Microscope and ordinary Gold photos use the same spatial distribution,
// cloud integral, exposure lookup and global seed. Each strip includes contributions
// from neighbouring emitters, so strip height and worker count cannot change results.
void emitClouds(double* plane, Kernel& field, int L, const std::vector<float>& power,
                const std::vector<float>& sigma, double px, long gx, long gy, int ow, int oh, uint64_t noiseKey) {
    std::vector<double> wx, wy;
    // Noise: every pixel of the output grid emits one Gaussian of the record's sigma at a hashed
    // position inside it, with a normal amplitude of variance power / px^2. This is the crystal
    // engine's process with one cloud per pixel: the same power at zero frequency, and the same
    // spectrum and pixel variance for a single cloud size. Hashed by global pixel, so regions agree.
    const int reach = int(std::ceil(3 * *std::max_element(sigma.begin(), sigma.end()) / px)) + 1;
    const uint64_t layerKey = key(noiseKey, uint64_t(L));
    for (long j = gy - reach; j < gy + oh + reach; ++j)
        for (long i = gx - reach; i < gx + ow + reach; ++i) {
            uint64_t k = key(layerKey, (uint64_t(uint32_t(j)) << 32) | uint32_t(i));
            double x = (i + uniform(k, 2)) * px, y = (j + uniform(k, 3)) * px, h = field.exposure(L, x, y);
            double amp = std::sqrt(std::max(lookup(power, h), 0.)) / px * normal(k, 0);
            splat(plane, amp, x, y, lookup(sigma, h), px, gx, gy, ow, oh, wx, wy);
        }
}

const CrystalStock& photoStock(const gold::Stock& film = gold::goldStock()) {
    static std::mutex lock;
    static std::map<const gold::Stock*, CrystalStock> stocks;
    std::lock_guard<std::mutex> hold(lock);
    const auto at = stocks.find(&film);
    return at != stocks.end() ? at->second : stocks.emplace(&film, colourStock(film)).first->second;
}

struct Records { std::vector<float> mean[3], power[3], sigma[3]; };  // per layer of photoStock()

// The photo stock's grain records for one development and pixel size; video asks for the same ones each frame.
std::shared_ptr<const Records> records(const CrystalSettings& s, double pixel, const CrystalStock& stock = photoStock()) {
    struct Last { std::array<double, 4> key; std::shared_ptr<const Records> made; };
    static std::mutex lock;
    static std::map<const CrystalStock*, Last> last;  // of each film
    const std::array<double, 4> wanted{s.time, s.temp, s.push, pixel};
    std::lock_guard<std::mutex> hold(lock);
    Last& l = last[&stock];
    if (!l.made || wanted != l.key) {
        auto r = std::make_shared<Records>();
        for (int L = 0; L < 3; ++L) grainRecord(stock, L, s, r->mean[L], r->power[L], r->sigma[L], pixel);
        l = {wanted, r};
    }
    return l.made;
}
}  // namespace

void crystalNoiseTables(const CrystalSettings& s, uint32_t seed, int frame, double pitch, std::vector<float>& tables,
                        uint64_t keys[3], double& largest) {
    const CrystalStock& stock = photoStock();
    const uint64_t noiseKey = key(seedKey(stock, seed, frame), 0x57a7);
    const auto grain = records(s, pitch, stock);
    std::vector<float> t[3];
    largest = 0;
    for (int L = 0; L < 3; ++L) {
        const auto& record = stock.layers[L];
        const std::vector<float>&power = grain->power[L], &sigma = grain->sigma[L];
        largest = std::max(largest, double(*std::max_element(sigma.begin(), sigma.end())));
        t[record.dye] = power;
        t[record.dye].insert(t[record.dye].end(), sigma.begin(), sigma.end());
        keys[record.dye] = key(noiseKey, uint64_t(L));
    }
    for (auto& v : t) tables.insert(tables.end(), v.begin(), v.end());
}

void addCrystalNoise(Image& noise, const std::vector<float>& exposure, const CrystalSettings& s,
                     uint32_t seed, int frame, int x, int y, double pitch, double amount, const gold::Stock& film) {
    const int w = noise.width, h = noise.height;
    if (w <= 0 || h <= 0 || exposure.size() != noise.data.size() || !(pitch > 0))
        throw std::invalid_argument("Invalid crystal exposure");
    const CrystalStock& stock = photoStock(film);
    const auto grain = records(s, pitch, stock);
    const uint64_t noiseKey = key(seedKey(stock, seed, frame), 0x57a7);
    std::vector<double> prm(C_SIZE(3));
    prm[C_LEFT] = x * pitch, prm[C_TOP] = y * pitch, prm[C_IPITCH] = 1 / pitch;
    prm[C_BW] = w, prm[C_BH] = h;
    // Reuse one exposure plane. Kernel::exposure bilinearly interpolates H between
    // pixel centres and clamps only at the input boundary. L_PLANE stays at offset 0.
    std::vector<float> layer(size_t(w) * h);
    Kernel field{prm.data(), layer.data()};
    for (int L = 0; L < 3; ++L) {
        const auto& record = stock.layers[L];
        for (size_t i = 0; i < layer.size(); ++i) layer[i] = exposure[3 * i + record.dye];
        const std::vector<float>&power = grain->power[L], &sigma = grain->sigma[L];
        constexpr int strip = 64;
#ifdef _OPENMP
#pragma omp parallel for schedule(static) if(h > strip)
#endif
        for (int row = 0; row < h; row += strip) {
            const int rows = std::min(strip, h - row);
            std::vector<double> values(size_t(w) * rows);
            emitClouds(values.data(), field, L, power, sigma, pitch, x, y + row, w, rows, noiseKey);
            for (size_t i = 0; i < values.size(); ++i)
                noise.data[3 * (size_t(w) * row + i) + record.dye] = float(amount * values[i]);
        }
    }
}

uint64_t addEveryCrystal(Image& noise, const std::vector<float>& exposure, const CrystalSettings& s, uint32_t seed,
                         int frame, int x, int y, double pitch, double amount, const CrystalWatch& watch,
                         CrystalDevice device, const gold::Stock& film) {
    using Clock = std::chrono::steady_clock;
    const int w = noise.width, h = noise.height;
    if (w <= 0 || h <= 0 || exposure.size() != noise.data.size() || !(pitch > 0))
        throw std::invalid_argument("Invalid crystal exposure");
    const CrystalStock& stock = photoStock(film);
    const Develop d = develop(stock, s);
    const uint64_t key = seedKey(stock, seed, frame);
    const auto grain = records(s, pitch, stock);
#ifndef WITH_VULKAN
    if (device == CrystalDevice::Vulkan) throw std::runtime_error("Vulkan disabled in this build");
    device = CrystalDevice::Cpu;
#endif
    struct Tile { int x, y, width, height; };
    const double reach = 6 * d.sigma + 2;  // um around a tile whose crystals reach into it
    const int border = int(std::ceil(reach / pitch)) + 1;
    Tile lit{};  // the pixels `planes` holds the light of: a tile and its border
    std::vector<float> planes, dye, loupe;
    std::vector<uint64_t> counts(9);
    // The dye of the crystals in `gw` x `gh` pixels of `px` um from grid point (gx, gy), under that light.
    const auto developed = [&](long gx, long gy, double px, int gw, int gh) {
        std::vector<double> prm = setup(stock, d, gx, gy, px, gw, gh);
        setLight(prm, double(x) + lit.x, double(y) + lit.y, lit.width, lit.height, pitch);
        const size_t cells = size_t(gw) * gh;
        std::vector<double> density(3 * cells);
#ifdef WITH_VULKAN
        if (device != CrystalDevice::Cpu) try {
            const Developed gpu = developOnGpu(stock, prm, planes, key);
            for (int L = 0; L < int(prm[C_LAYERS]); ++L)
                addDye(prm, L, gpu.longs(gpu.push.density) + L * cells, 0x1p-32, cells, density.data());
            std::copy_n(gpu.longs(gpu.push.counts), 9, counts.begin());
            return density;
        } catch (const std::exception&) {
            if (device == CrystalDevice::Vulkan) throw;
            device = CrystalDevice::Cpu;
        }
#endif
        CrystalInspect tally;
        tally.counts.assign(9, 0), tally.developed.assign(cells, 0);
        simulate(prm, planes.data(), key, -1, density, &tally);
        counts = tally.counts;
        return density;
    };
    // Tiles agree for any size and order. These grow from the middle of the frame, so that all four edges are reached at
    // about the same time, each up to two thirds of its size late, which leaves the growing edge uneven. They begin as a
    // fixed grid, 8 along the long side. One that would take longer than `most` at the last one's pace is halved, and its
    // halves again: short enough that the desktop stays usable and no driver watchdog fires, long enough to hide what a
    // submission and the crystals around a tile cost. The first is small, for a card that is slow or has to wake up.
    std::multimap<double, Tile> left;
    const auto add = [&](const Tile& t) {
        const double across = double(t.width) / w, down = double(t.height) / h;
        const double dx = std::abs((2. * t.x + t.width) / w - 1) - across, dy = std::abs((2. * t.y + t.height) / h - 1) - down;
        left.emplace(std::hypot(std::max(dx, 0.), std::max(dy, 0.)) + 2. / 3 * uniform(key, uint64_t(t.y) * w + t.x) * (across + down), t);
    };
    const int step = std::min((std::max(w, h) + 7) / 8, 1024), nx = (w + step - 1) / step, ny = (h + step - 1) / step;
    const auto cut = [](int size, int i, int n) { return int(int64_t(size) * i / n); };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            add({cut(w, i, nx), cut(h, j, ny), cut(w, i + 1, nx) - cut(w, i, nx), cut(h, j + 1, ny) - cut(h, j, ny)});

    CrystalProgress seen;
    size_t finished = 0;  // pixels
    double pace = 1e-6;   // seconds per um^2 of film, crystals around the tile included
    auto looked = Clock::time_point{};
    while (!left.empty()) {
        Tile t = left.extract(left.begin()).mapped();
        const double area = (t.width * pitch + 2 * reach) * (t.height * pitch + 2 * reach);
        double most = .14;
#ifdef WITH_VULKAN
        if (device != CrystalDevice::Cpu) most = longestDispatch();
#endif
        if (pace * area > most && std::max(t.width, t.height) > 1) {
            Tile half = t;
            if (t.width > t.height) t.x += half.width /= 2, t.width -= half.width;
            else t.y += half.height /= 2, t.height -= half.height;
            add(half), add(t);
            continue;
        }
        const auto start = Clock::now();
        lit.x = std::max(t.x - border, 0), lit.y = std::max(t.y - border, 0);
        lit.width = std::min(t.x + t.width + border, w) - lit.x, lit.height = std::min(t.y + t.height + border, h) - lit.y;
        planes.clear();
        for (int L = 0; L < 3; ++L)
            for (int j = lit.y; j < lit.y + lit.height; ++j)
                for (int i = lit.x; i < lit.x + lit.width; ++i) planes.push_back(exposure[(size_t(j) * w + i) * 3 + stock.layers[L].dye]);
        const std::vector<double> density = developed(long(x) + t.x, long(y) + t.y, pitch, t.width, t.height);
        pace = std::chrono::duration<double>(Clock::now() - start).count() / area;
        for (int L = 0; L < 3; ++L) {
            seen.crystals += counts[size_t(L) * 3], seen.developed += counts[size_t(L) * 3 + 2];
            const int c = stock.layers[L].dye;
            for (int j = 0; j < t.height; ++j)
                for (int i = 0; i < t.width; ++i) {
                    const size_t p = ((size_t(t.y) + j) * w + t.x + i) * 3 + c;
                    noise.data[p] = float(amount * (density[(size_t(L) * t.height + j) * t.width + i] - lookup(grain->mean[L], exposure[p])));
                }
        }
        finished += size_t(t.width) * t.height;
        if (!watch) continue;
        const auto perPixel = [&](const std::vector<double>& layers, std::vector<float>& out) {
            const size_t cells = layers.size() / 3;
            out.resize(layers.size());
            for (int L = 0; L < 3; ++L)
                for (size_t i = 0; i < cells; ++i) out[i * 3 + stock.layers[L].dye] = float(layers[L * cells + i]);
        };
        perPixel(density, dye);
        seen.done = double(finished) / double(size_t(w) * h);
        seen.x = t.x, seen.y = t.y, seen.width = t.width, seen.height = t.height, seen.dye = dye.data();
        seen.fullWidth = w, seen.fullHeight = h;
        seen.loupe = nullptr;
        if (const auto now = Clock::now(); now - looked > std::chrono::milliseconds(500)) {
            looked = now;
            constexpr double fine = .2;  // um
            constexpr int lw = 200, lh = 150;
            perPixel(developed(std::lround((x + t.x + t.width / 2.) * pitch / fine) - lw / 2,
                               std::lround((y + t.y + t.height / 2.) * pitch / fine) - lh / 2, fine, lw, lh), loupe);
            seen.loupe = loupe.data(), seen.loupeWidth = lw, seen.loupeHeight = lh, seen.loupePitch = fine;
        }
        watch(seen);
    }
    return seen.crystals;
}

Image renderStatistical(const CrystalStock& stock, const CrystalSettings& s, uint32_t seed, int frame, int fullWidth,
                        int fullHeight, const CrystalRegion& r, const Image& linear, std::vector<float>* out) {
    const Develop d = develop(stock, s);
    std::vector<float> planes;
    std::vector<double> prm = regionParams(stock, s, d, fullWidth, fullHeight, r, linear, planes);
    // This model has one noise field per layer, not per coating: exposure(L) reads layer L's plane.
    for (int L = 0; L < int(stock.layers.size()); ++L) prm[C_L(L) + L_PLANE] = double(L) * prm[C_BW] * prm[C_BH];
    Kernel field{prm.data(), planes.data()};  // for its exposure()
    const double px = prm[C_PX];
    const int ow = r.width * r.scale, oh = r.height * r.scale;
    const long gx = long(r.x) * r.scale, gy = long(r.y) * r.scale;
    const size_t n = size_t(ow) * oh;
    const uint64_t noiseKey = key(seedKey(stock, seed, frame), 0x57a7);
    std::vector<double> density(stock.layers.size() * n);
    std::vector<float> mean, power, sigma;
    for (int L = 0; L < int(stock.layers.size()); ++L) {
        const CrystalLayer& l = stock.layers[L];
        if (l.mean.size() != size_t(grainCount)) throw std::logic_error("Crystal stock is not calibrated");
        grainRecord(stock, L, s, mean, power, sigma, px);
        double* plane = &density[size_t(L) * n];
        for (int j = 0; j < oh; ++j)
            for (int i = 0; i < ow; ++i)
                plane[size_t(j) * ow + i] = lookup(mean, field.exposure(L, (gx + i + .5) * px, (gy + j + .5) * px));
        emitClouds(plane, field, L, power, sigma, px, gx, gy, ow, oh, noiseKey);
    }
    if (out) out->assign(density.begin(), density.end());
    return scan(stock, density, ow, oh);
}

double expectedDensity(const CrystalStock& stock, int layer, double h, const CrystalSettings& s) {
    const Develop d = develop(stock, s);
    double density = 0;
    for (const Coating& l : coatings(stock, layer)) {
        const auto v = sample(l);
        double sum = 0, volume = 0;
        for (const Shape& c : v) {
            const double p = latentChance(h * l.photons * l.qe * c.area * c.sensitivity);
            sum += c.weight * c.volume * coupledShare(l, c, d) * (d.pdev * p + d.fog * (1 - p));
            volume += c.weight * c.volume;
        }
        density += coating(l, l.yield * d.dev * l.fraction * (l.top - l.bottom) * sum / volume, shade(l, v, d, widePixel));
    }
    return density;
}

double cloudResponse(const CrystalStock& stock, int layer, double h, double frequency) {
    const Develop d = develop(stock, {});
    double all = 0, kept = 0;
    for (const Coating& l : coatings(stock, layer)) {
        const auto v = sample(l);
        double sum = 0, volume = 0, rise = 0, soft = 0;  // of the dye that a little more light adds, and what stays in the pattern
        for (const Shape& c : v) {
            const double hits = h * l.photons * l.qe * c.area * c.sensitivity, p = latentChance(hits);
            const double mass = c.weight * c.volume * coupledShare(l, c, d), more = mass * (latentChance(1.01 * hits) - p);
            const double cloud = 2 * pi * frequency / 1000 * d.sigma * c.diameter;
            sum += mass * (d.pdev * p + d.fog * (1 - p));
            volume += c.weight * c.volume;
            rise += more, soft += more * std::exp(-cloud * cloud / 2);
        }
        const double dye = l.yield * d.dev * l.fraction * (l.top - l.bottom) / volume;
        const double slope = dye * coatingSlope(l, dye * sum, shade(l, v, d, widePixel));
        all += slope * rise, kept += slope * soft;
    }
    return kept / all;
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

Granularity granularity(const CrystalStock& stock, int layer, uint32_t seed, const CrystalSettings& s, double net) {
    // Exposure giving the net density above base + fog, from the expected curve.
    double fog = expectedDensity(stock, layer, 0, s), lo = -6, hi = 3;
    for (int i = 0; i < 50; ++i) {
        double mid = (lo + hi) / 2;
        (expectedDensity(stock, layer, std::pow(10., mid), s) - fog < net ? lo : hi) = mid;
    }
    double h = std::pow(10., (lo + hi) / 2);
    const double side = 768, pixel = 1, aperture = 48;  // um; 16 x 16 non-overlapping apertures
    const int n = int(side / pixel), step = int(aperture / pixel), radius = step / 2;
    auto map = densityPatch(stock, layer, h, seed, side, pixel, s);
    std::vector<double> reading;
    double light = 0;
    for (float v : map) light += std::pow(10., -v) / double(map.size());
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
    return {1000 * std::sqrt(var), stock.layers.at(size_t(layer)).base - std::log10(light), h};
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

// Looking closer at a photo's crystals (crystal.h CrystalSpot).
namespace {
std::vector<float> layered(const CrystalStock& stock, const CrystalSpot& at) {  // its exposure, one plane per layer
    const size_t area = size_t(at.width) * at.height;
    std::vector<float> planes(3 * area);
    for (int L = 0; L < 3; ++L)
        for (size_t i = 0; i < area; ++i) planes[L * area + i] = at.exposure[i * 3 + stock.layers[L].dye];
    return planes;
}

// Dye per point (cyan, magenta, yellow) of w x h points of px um from grid point (gx, gy), under the spot's light.
// Any cut into tiles gives the same points. Theirs is at most .05 s of work, and buffers that stay in the cache, but
// wide beside the clouds that reach in from around it.
std::vector<float> drawDye(const CrystalStock& stock, const CrystalSpot& spot, const std::vector<float>& planes, const Develop& d, uint64_t key, long gx,
                           long gy, double px, int w, int h, CrystalDevice device, const std::function<void()>& between) {
    std::vector<float> out(size_t(w) * h * 3);
    const int step = std::clamp(int(1500 / px), 1, std::clamp(int(60 / px), 512, 1024));
    for (int ty = 0; ty < h; ty += step)
        for (int tx = 0; tx < w; tx += step) {
            if (between) between();
            const int tw = std::min(step, w - tx), th = std::min(step, h - ty);
            const size_t cells = size_t(tw) * th;
            std::vector<double> prm = setup(stock, d, gx + tx, gy + ty, px, tw, th), density(3 * cells);
            setLight(prm, spot.x, spot.y, spot.width, spot.height, spot.pitch);
#ifdef WITH_VULKAN
            if (device != CrystalDevice::Cpu) try {
                const Developed gpu = developOnGpu(stock, prm, planes, key);
#pragma omp parallel for
                for (int dye = 0; dye < 3; ++dye)
                    for (int L = 0; L < int(prm[C_LAYERS]); ++L)
                        if (int(prm[C_L(L) + L_OWNER]) == dye) addDye(prm, L, gpu.longs(gpu.push.density) + L * cells, 0x1p-32, cells, density.data());
            } catch (const std::exception&) {
                if (device == CrystalDevice::Vulkan) throw;
                device = CrystalDevice::Cpu;
                std::fill(density.begin(), density.end(), 0.);
            }
#else
            if (device == CrystalDevice::Vulkan) throw std::runtime_error("Vulkan disabled in this build");
            device = CrystalDevice::Cpu;
#endif
            if (device == CrystalDevice::Cpu) simulate(prm, planes.data(), key, -1, density, nullptr);
            for (int L = 0; L < 3; ++L)
                for (int j = 0; j < th; ++j)
                    for (int i = 0; i < tw; ++i)
                        out[((size_t(ty) + j) * w + tx + i) * 3 + stock.layers[L].dye] = float(density[(size_t(L) * th + j) * tw + i]);
        }
    return out;
}
}  // namespace

int crystalBorder(const CrystalSettings& s, double pitch, const gold::Stock& film) {
    return int(std::ceil((6 * develop(photoStock(film), s).sigma + 2) / pitch)) + 1;
}

std::vector<Crystal> listCrystals(const CrystalSpot& at, double x0, double y0, double x1, double y1, double slice, const CrystalSettings& s,
                                  uint32_t seed, int frame, const gold::Stock& film) {
    const CrystalStock& stock = photoStock(film);
    std::vector<double> prm = setup(stock, develop(stock, s), at.x, at.y, at.pitch, at.width, at.height);
    setLight(prm, at.x, at.y, at.width, at.height, at.pitch);
    const std::vector<float> planes = layered(stock, at);
    CrystalInspect in;
    in.limit = SIZE_MAX;
    for (const CrystalLayer& l : stock.layers) {
        const double box[] = {x0, y0, l.top - slice, x1, y1, l.top};
        std::copy(box, box + 6, in.box);
        list(prm, planes.data(), seedKey(stock, seed, frame), &in);
    }
    return std::move(in.crystals);
}

void drawCrystals(Image& view, const CrystalSpot& at, const CrystalSettings& s, uint32_t seed, int frame, CrystalDevice device,
                  const gold::Stock& film, const std::function<void()>& between) {
    const int w = view.width, h = view.height, nx = at.x1 - at.x0, ny = at.y1 - at.y0;
    std::fill(view.data.begin(), view.data.end(), 0.f);
    if (w <= 0 || h <= 0 || !(at.px > 0) || !(at.pitch > 0) || !at.exposure || !at.curve) throw std::invalid_argument("Invalid crystal view");
    if (nx <= 0 || ny <= 0) return;
    const CrystalStock& stock = photoStock(film);
    const Develop d = develop(stock, s);
    const uint64_t key = seedKey(stock, seed, frame);
    const auto grain = records(s, at.pitch, stock);
    const std::vector<float> planes = layered(stock, at);
    const auto draw = [&](long gx, long gy, double px, int gw, int gh) { return drawDye(stock, at, planes, d, key, gx, gy, px, gw, gh, device, between); };

    // The photo's own density of each pixel, as addEveryCrystal and gold::negative make it.
    const std::vector<float> whole = draw(at.x0, at.y0, at.pitch, nx, ny);
    std::vector<float> target = whole;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            for (int L = 0; L < 3; ++L) {
                const int dye = stock.layers[L].dye;
                const size_t p = ((size_t(at.y0 - at.y) + j) * at.width + at.x0 - at.x + i) * 3 + dye;
                float& t = target[(size_t(j) * nx + i) * 3 + dye];
                t = std::max(0.f, at.curve[p] + float(t - lookup(grain->mean[L], at.exposure[p])));
            }
    // The dye's scale per pixel, near 1. A few dark pixels want more than half as much again, which would make single
    // crystals too dense: they get the rest as an even veil. Found on `n` x `n` points in each pixel, whole pixels only,
    // so it is the same wherever the view stands.
    const int n = std::max(1, int(std::ceil(at.pitch / std::max(at.px, .5) - 1e-6)));
    std::vector<float> scale(target.size()), rest(target.size());
    const std::vector<float> fine = n > 1 ? draw(long(at.x0) * n, long(at.y0) * n, at.pitch / n, nx * n, ny * n) : whole;
#pragma omp parallel for schedule(dynamic, 4)
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            for (int c = 0; c < 3; ++c) {
                const float want = target[(size_t(j) * nx + i) * 3 + c];
                float k = 1, reads = 0;
                for (int round = 0; round < 8; ++round) {
                    float light = 0, slope = 0;
                    for (int v = 0; v < n; ++v)
                        for (int u = 0; u < n; ++u) {
                            const float f = fine[((size_t(j) * n + v) * nx * n + size_t(i) * n + u) * 3 + c], t = std::exp(-float(ln10) * k * f);
                            light += t, slope += t * f;
                        }
                    slope /= light;
                    reads = -std::log10(light / float(n * n));
                    if (std::abs(want - reads) < 1e-6f || slope < 1e-6f) break;
                    const float next = std::clamp(k + (want - reads) / slope, 0.f, 1.5f);
                    if (next == k) break;
                    k = next;
                }
                scale[(size_t(j) * nx + i) * 3 + c] = k;
                rest[(size_t(j) * nx + i) * 3 + c] = std::max(0.f, want - reads);
            }

    // A whole number of points to a pixel: the view is part of what was just drawn.
    if (std::abs(at.px * n - at.pitch) < 1e-9 * at.pitch) {
#pragma omp parallel for
        for (int j = 0; j < h; ++j) {
            const long row = at.gy + j - long(at.y0) * n;
            for (int i = 0; i < w; ++i) {
                const long column = at.gx + i - long(at.x0) * n;
                if (row >= 0 && row < long(ny) * n && column >= 0 && column < long(nx) * n)
                    std::copy_n(&fine[(size_t(row) * nx * n + size_t(column)) * 3], 3, &view.data[(size_t(j) * w + i) * 3]);
            }
        }
    } else {
        view.data = draw(at.gx, at.gy, at.px, w, h);
    }
    // A point over several pixels takes each one's share.
    struct Share { int first = 0, count = 0; std::vector<float> part; };
    const auto shares = [&](long g, int size, int low, int high) {
        std::vector<Share> v(size);
        for (int i = 0; i < size; ++i) {
            const double a = (g + i) * at.px / at.pitch, b = (g + i + 1) * at.px / at.pitch, middle = (a + b) / 2;
            if (middle < low || middle >= high) continue;
            v[i].first = std::max(low, int(std::floor(a + 1e-6)));
            double sum = 0;
            for (int p = v[i].first; p < high && p < b - 1e-6; ++p) {
                const double part = std::min(b, p + 1.) - std::max(a, double(p));
                v[i].part.push_back(float(part)), sum += part;
            }
            for (float& part : v[i].part) part = float(part / sum);
            v[i].count = int(v[i].part.size());
        }
        return v;
    };
    const std::vector<Share> across = shares(at.gx, w, at.x0, at.x1), down = shares(at.gy, h, at.y0, at.y1);
#pragma omp parallel for
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            float k[3] = {}, more[3] = {};
            for (int v = 0; v < down[j].count; ++v)
                for (int u = 0; u < across[i].count; ++u) {
                    const size_t p = (size_t(down[j].first - at.y0 + v) * nx + across[i].first - at.x0 + u) * 3;
                    const float part = down[j].part[v] * across[i].part[u];
                    for (int c = 0; c < 3; ++c) k[c] += part * scale[p + c], more[c] += part * rest[p + c];
                }
            float* out = &view.data[(size_t(j) * w + i) * 3];
            for (int c = 0; c < 3; ++c) out[c] = out[c] * k[c] + more[c];
        }
}
