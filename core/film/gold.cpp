#include "film/gold.h"
#include "film/crystal.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include "film.h"
#include "gpu.h"
#include "tone.h"
#ifdef WITH_VULKAN
#include "gold_comp.h"
#endif

namespace gold {

namespace {
constexpr int rates = classes;
// gold_physics.MASS: nonnegative least-squares dye contributions per sensitivity class (float32),
// fitted in 1.0 to the Status M graph. Printed by tools/ref_gold.py --mass.
constexpr float mass[rates][3] = {
    {0.f, 0.f, 0.f},
    {0.f, 0.00649422919f, 0.00307184458f},
    {0.0909460932f, 0.0872064903f, 0.147696555f},
    {0.144524857f, 0.171663731f, 0.184562534f},
    {0.18674542f, 0.175132081f, 0.15896897f},
    {0.189646453f, 0.174060479f, 0.175899565f},
    {0.11381907f, 0.204466f, 0.228278473f},
    {0.147971064f, 0.159195259f, 0.19056195f},
    {0.177874833f, 0.149504066f, 0.176949263f},
    {0.141117364f, 0.155681401f, 0.196699336f},
    {0.110432945f, 0.16020368f, 0.15305151f},
    {0.133611649f, 0.130097434f, 0.147765934f},
    {0.160640791f, 0.0993795618f, 0.157060444f},
    {0.0866820067f, 0.191992819f, 0.12674439f},
    {0.21414499f, 0.129970536f, 0.126018092f},
    {0.362910599f, 0.0341525674f, 0.145516828f},
};

double wave(int i) { return 400 + 10 * i; }
double bell(int i, double center, double width) { return std::exp(-.5 * std::pow((wave(i) - center) / width, 2)); }
double orange(int i) {  // density of clear developed film: the mask
    const double mx[] = {400, 450, 550, 650, 700}, my[] = {.94, .88, .55, .21, .18};
    int m = 0;
    while (m < 3 && wave(i) > mx[m + 1]) ++m;
    return my[m] + (my[m + 1] - my[m]) * (wave(i) - mx[m]) / (mx[m + 1] - mx[m]);
}

Stock makeGold() {
    Stock s;
    s.id = 0x200c;
    s.reference = reference;
    s.unit = float(std::pow(10., reference) / .18);
    s.base = {.21f, .55f, .88f};
    s.dmax = {2.261068f, 2.0292f, 2.3188457f};  // sum of mass
    std::copy(&mass[0][0], &mass[0][0] + rates * 3, &s.mass[0][0]);
    // Fitted by tools/crystal_fit to the curves above and a data sheet's grain (docs/crystal.md).
    const Coat coats[3][3] = {
        {{.071f, .725f, .25f, .24f, 0, 6}, {.157f, .443f, .18f, .68f, 3, 11}, {.393f, .289f, .18f, 2.06f, 8, 15}},
        {{.350f, .944f, .28f, .24f, 0, 6}, {.293f, .460f, .18f, .68f, 4, 9}, {.322f, .270f, .18f, 1.49f, 5, 15}},
        {{.231f, 1.182f, .50f, .23f, 0, 5}, {.139f, .772f, .18f, .73f, 4, 10}, {.246f, .328f, .18f, 2.08f, 6, 15}}};
    std::copy(&coats[0][0], &coats[0][0] + 9, &s.coats[0][0]);
    primaries(s);
    const double sc[] = {636, 545, 446}, sw[] = {31, 25, 24};
    const double dc[] = {650, 548, 448}, dw[] = {48, 39, 36};
    const double nc[] = {645, 546, 449}, nw[] = {21, 18, 19};
    auto ill = illuminant(6500);
    double norm[3] = {}, scan[3] = {};
    double raw[bands][3];
    for (int i = 0; i < bands; ++i) {
        double lens = .96 - .08 * std::pow((wave(i) - 550) / 150, 2);
        double maskv = orange(i);
        for (int k = 0; k < 3; ++k) {
            s.weight[i][k] = bell(i, sc[k], sw[k]) * wave(i) * lens;
            norm[k] += ill[i] * s.weight[i][k];
            s.dyes[i][k] = float(bell(i, dc[k], dw[k]));
            raw[i][k] = bell(i, nc[k], nw[k]) * wave(i) * std::pow(10., -maskv);
            scan[k] += raw[i][k];
        }
    }
    for (int i = 0; i < bands; ++i)
        for (int k = 0; k < 3; ++k) {
            s.weight[i][k] /= norm[k];
            s.scanner[i][k] = float(raw[i][k] / scan[k]);
        }
    for (int r = 0; r < rates; ++r) s.rate[r] = float(4 * std::pow(10., -(-3.1 + 4.18 * r / 15)));
    balance(s, .5);
    return s;
}

// Gold as it lies in a still camera: the same film to the last crystal, on a real base with an anti-halation layer.
// docs/gold.md says where each number comes from.
Stock makeStill() {
    Stock s = goldStock();
    Glow& g = s.glow;
    g.thickness = 130, g.index = 1.48;
    g.absorption = .03;
    g.plate = .05;
    g.narrow = .2;
    // Inside the emulsion light spreads as far as VERITA 200D's modulation transfer says, less what the dye clouds take of it
    // (crystal_fit prints these). It is the film Gold's grain is taken from as well.
    g.scatter[0] = 2.2, g.scatter[1] = 2.4;
    g.tail[0] = 4.6, g.tail[1] = 2.5, g.tail[2] = 4;
    // Black colloidal silver, a little denser to blue. `again` stays 0: a second round would cross it twice more.
    g.undercoat[0] = g.undercoat[1] = .5, g.undercoat[2] = .6;
    g.lampLight = .18;  // as much again as an evenly grey picture has
    constexpr double through = .6, absorbs = .4, filter = 1;  // as Silver's (silver.cpp)

    double best[3] = {}, down[3] = {}, up[3] = {}, first[bands][3];
    for (const auto& row : s.weight)
        for (int k = 0; k < 3; ++k) best[k] = std::max(best[k], row[k]);
    const auto light = illuminant(s.white);
    for (int i = 0; i < bands; ++i) {
        double passes[3];
        for (int k = 0; k < 3; ++k) passes[k] = 1 - absorbs * s.weight[i][k] / best[k];
        // Couplers coloured before development, above 500 nm in the red layer and below it in the green one.
        const double mask = std::pow(10., orange(bands - 1) - orange(i)), yellow = std::pow(10., -filter * s.dyes[i][2]);
        const double redLayer = passes[0] * (wave(i) >= 500 ? mask : 1), greenLayer = passes[1] * (wave(i) >= 500 ? 1 : mask);
        const double under[3] = {1, redLayer, redLayer * greenLayer * yellow};  // between the base and each layer
        const double own[3] = {redLayer, greenLayer, passes[2]};
        for (int k = 0; k < 3; ++k) {
            const double leaves = light[i] * s.weight[i][k] * through * own[k] * under[k];
            first[i][k] = through * own[k] * under[k] * under[k];
            down[k] += leaves, up[k] += leaves * under[k];
        }
    }
    for (int k = 0; k < 3; ++k) {
        g.above[k] = std::log10(down[k] / up[k]);
        // The film's speed includes the light that comes back: only its share of what the layer sees is moved.
        const double back = returned(g, k);
        for (int i = 0; i < bands; ++i) g.weight[i][k] = s.weight[i][k] * first[i][k] / (1 + back * first[i][k]);
    }
    return s;
}

void latentWith(const Stock& t, const Vec3& h, Vec3& mean, Vec3* var);
Vec3 scanWith(const Stock& t, const Vec3& density);
}  // namespace

const Stock& goldStock() {
    static const Stock s = makeGold();
    return s;
}
const Stock& stillStock() {
    static const Stock s = makeStill();
    return s;
}
const float unit = goldStock().unit;
const Vec3 base = goldStock().base;

void primaries(Stock& s) {
    const double bc[] = {634, 543, 446}, bw[] = {32, 28, 30};
    for (int i = 0; i < bands; ++i) {
        double sum = 0;
        for (int k = 0; k < 3; ++k) sum += s.basis[i][k] = bell(i, bc[k], bw[k]);
        for (int k = 0; k < 3; ++k) s.basis[i][k] /= sum;
    }
}

void balance(Stock& s, double reach) {
    // _reference(): scanner cross-talk inverted at middle grey, keeping the density curve's slope.
    Vec3 h;
    h.fill(float(std::pow(10., s.reference)));
    Vec3 d, hi, lo;
    latentWith(s, h, d, nullptr);
    s.mid = scanWith(s, d);
    double jac[3][3], gamma[3];
    for (int i = 0; i < 3; ++i) {
        Vec3 a = d, b = d;
        a[i] += .002f;
        b[i] -= .002f;
        Vec3 sa = scanWith(s, a), sb = scanWith(s, b);
        for (int j = 0; j < 3; ++j) jac[i][j] = (double(sa[j]) - sb[j]) / (double(a[i]) - b[i]);
    }
    Vec3 up = h, down = h;
    for (auto& v : up) v = float(v * std::pow(10., reach));
    for (auto& v : down) v = float(v * std::pow(10., -reach));
    latentWith(s, up, hi, nullptr);
    latentWith(s, down, lo, nullptr);
    for (int i = 0; i < 3; ++i) gamma[i] = double(hi[i]) - lo[i];
    double det = jac[0][0] * (jac[1][1] * jac[2][2] - jac[1][2] * jac[2][1]) -
                 jac[0][1] * (jac[1][0] * jac[2][2] - jac[1][2] * jac[2][0]) +
                 jac[0][2] * (jac[1][0] * jac[2][1] - jac[1][1] * jac[2][0]);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            int i1 = (j + 1) % 3, i2 = (j + 2) % 3, j1 = (i + 1) % 3, j2 = (i + 2) % 3;
            s.inverse[i][j] = (jac[i1][j1] * jac[i2][j2] - jac[i1][j2] * jac[i2][j1]) / det / gamma[j];
        }
}

namespace {
void latentWith(const Stock& t, const Vec3& h, Vec3& mean, Vec3* var) {
    mean.fill(0);
    if (var) var->fill(0);
    for (int r = 0; r < rates; ++r)
        for (int k = 0; k < 3; ++k) {
            float q = std::min(h[k] * t.rate[r], 32.f);
            float p = std::clamp(1 - std::exp(-q) * (1 + q * (1 + q * (.5f + q / 6))), 0.f, 1.f);
            mean[k] += t.mass[r][k] * p;
            if (var) (*var)[k] += t.mass[r][k] * p * (1 - p);
        }
}

Vec3 scanWith(const Stock& t, const Vec3& density) {
    double light[3] = {};
    for (int i = 0; i < bands; ++i) {
        double a = density[0] * t.dyes[i][0] + density[1] * t.dyes[i][1] + density[2] * t.dyes[i][2];
        double tr = std::exp(-a * std::log(10.));
        for (int k = 0; k < 3; ++k) light[k] += tr * t.scanner[i][k];
    }
    Vec3 out;
    for (int k = 0; k < 3; ++k) out[k] = float(-std::log10(std::max(light[k], 1e-9)));
    return out;
}

float shoulder(float v) { return std::min(.78f, v) + .22f * float(-std::expm1(-std::max(0.f, v - .78f) / .22)); }
}  // namespace

std::array<double, bands> illuminant(double kelvin) {
    std::array<double, bands> s;
    double mean = 0;
    for (int i = 0; i < bands; ++i) {
        double w = wave(i) * 1e-9;
        s[i] = 1 / (std::pow(w, 5) * std::expm1(.01438776877 / (w * kelvin)));
        mean += s[i] / bands;
    }
    for (auto& v : s) v /= mean;
    return s;
}

Mat3 projection(double kelvin, const Stock& t) {
    auto ill = illuminant(kelvin > 0 ? kelvin : t.unknown);
    Mat3 m{};
    for (int c = 0; c < 3; ++c)
        for (int k = 0; k < 3; ++k) {
            double sum = 0;
            for (int i = 0; i < bands; ++i) sum += t.basis[i][c] * ill[i] * t.weight[i][k];
            m[c][k] = float(sum);
        }
    return m;
}

Vec3 exposeSpectrum(const double* radiance, double ev) {
    const Stock& t = goldStock();
    Vec3 h{};
    for (int i = 0; i < bands; ++i)
        if (!(radiance[i] >= 0) || !std::isfinite(radiance[i]))
            throw std::invalid_argument("Expected 31 nonnegative finite spectral samples");
    for (int k = 0; k < 3; ++k) {
        double sum = 0;
        for (int i = 0; i < bands; ++i) sum += radiance[i] * t.weight[i][k];
        h[k] = float(sum * std::pow(10., reference) / .18 * std::exp2(ev));
    }
    return h;
}

double development(double timePct, double tempC) {
    if (!(timePct >= 1 && timePct <= 300 && tempC >= 0 && tempC <= 60))
        throw std::invalid_argument("Invalid development settings");
    return -std::expm1(-2 * timePct / 100 * std::exp2((tempC - 38) / 10)) / -std::expm1(-2.);
}

PushPull pushPull(double stops) {
    if (!(stops >= -2 && stops <= 3)) throw std::invalid_argument("Push/pull must be between -2 and +3 stops");
    return {1 + .12 * stops, .3 * stops, std::exp2(.25 * stops)};
}

void latent(const Vec3& h, Vec3& mean, Vec3* var, const Stock& film) { latentWith(film, h, mean, var); }

float classRate(int r) { return goldStock().rate[r]; }
float classMass(int r, int layer) { return mass[r][layer]; }

Vec3 scanDensity(const Vec3& density, const Stock& film) { return scanWith(film, density); }

Vec3 printLight(const Vec3& density, const Stock& t) {
    Vec3 s = scanWith(t, density), v;
    for (int j = 0; j < 3; ++j) {
        double e = 0;
        for (int i = 0; i < 3; ++i) e += (double(s[i]) - t.mid[i]) * t.inverse[i][j];
        v[j] = float(.18 * std::pow(10., e));
        if (t.black[j] > 0) v[j] = std::max(1e-7f, .18f * (v[j] - t.black[j]) / (.18f - t.black[j]));
    }
    return v;
}

Vec3 paper(const Vec3& light) {
    static const float balance[3] = {1.045f, 1.f, .94f};
    return {shoulder(light[0] * balance[0]), shoulder(light[1] * balance[1]), shoulder(light[2] * balance[2])};
}

Vec3 positive(const Vec3& density, const Stock& film) { return paper(printLight(density, film)); }

std::vector<float> scanTables(const Stock& t) {
    std::vector<float> v(&t.dyes[0][0], &t.dyes[0][0] + bands * 3);
    v.insert(v.end(), &t.scanner[0][0], &t.scanner[0][0] + bands * 3);
    v.insert(v.end(), t.mid.begin(), t.mid.end());
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) v.push_back(float(t.inverse[i][j]));
    return v;
}

float encode(float v) {
    float e = v <= .0031308f ? v * 12.92f : 1.055f * std::pow(std::max(v, 0.f), 1 / 2.4f) - .055f;
    return std::clamp(e, 0.f, 1.f);
}

float decode(float v) {
    v = std::clamp(v, 0.f, 1.f);
    return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
}

double normal(uint64_t k, uint64_t counter) {
    double u = uniform(k, 2 * counter), v = uniform(k, 2 * counter + 1);
    return std::sqrt(-2 * std::log(u)) * std::cos(6.283185307179586 * v);
}

namespace {
// blur()'s normalised taps, radius int(4 sigma + .5) (also gold.comp's blur tables).
std::vector<double> gaussian(double sigma) {
    int r = int(4 * sigma + .5);
    std::vector<double> w(2 * r + 1);
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += w[i + r] = std::exp(-.5 / (sigma * sigma) * i * i);
    for (auto& v : w) v /= sum;
    return w;
}

// Share of each layer's light that comes back through the base of a film without a Glow, times RenderOptions::halo.
constexpr float backing[3] = {.145f, .031f, .006f};

CrystalSettings bath(const RenderOptions& o) {  // what develops the crystals
    CrystalSettings s;
    s.time = o.time, s.temp = o.temp, s.push = o.push;
    return s;
}

// render()'s per-grade quantities after the mix test (shared with GoldStage::gpu).
struct Plan {
    double ev, grain;
    float gain, scale;
    Mat3 proj;
    double pitch, sites, radius;
};
Plan plan(const RenderOptions& o, int w, int h) {
    Plan p{o.ev, o.grain, float(development(o.time, o.temp))};
    if (o.push) {
        PushPull pp = pushPull(o.push);
        p.gain *= float(pp.density);
        p.ev += pp.speed;
        p.grain *= pp.grain;
    }
    p.proj = projection(o.kelvin, *o.film);
    p.scale = float(std::pow(10., o.film->reference) / .18 * std::exp2(p.ev));
    int fw = o.fullWidth ? o.fullWidth : w, fh = o.fullHeight ? o.fullHeight : h;
    p.pitch = o.gate * 1000 / std::max(fw, fh);
    p.sites = std::max(8., .55 * p.pitch * p.pitch * std::pow(4 / o.size, .65));
    p.radius = (2 + o.size) / p.pitch;
    return p;
}
}  // namespace

void blur(std::vector<float>& data, int width, int height, int channels, int channel, double sigma) {
    const std::vector<double> w = gaussian(sigma);
    const int r = int(w.size()) / 2;
    auto reflect = [](int i, int n) {
        int m = ((i % (2 * n)) + 2 * n) % (2 * n);
        return m < n ? m : 2 * n - 1 - m;
    };
    // scipy filters axis 0 (rows) first, then axis 1, rounding to float32 in between. Each pixel adds its taps in
    // scipy's order; neighbours do so together, which is what makes wide blurs quick.
    constexpr int together = 16, span = 512;
    for (int pass = 0; pass < 2; ++pass) {
        const int n = pass ? width : height, lines = pass ? height : width;
        #pragma omp parallel for schedule(guided)
        for (int first = 0; first < lines; first += together) {
            const int count = std::min(together, lines - first);
            const size_t padded = size_t(n) + 2 * size_t(r);
            auto at = [&](int l, int i) -> float& {
                return data[(size_t(pass ? l : i) * width + (pass ? i : l)) * channels + channel];
            };
            std::vector<double> line(padded * count);  // with its mirror image on either side
            for (int i = 0; i < n; ++i)
                for (int l = 0; l < count; ++l) line[padded * l + r + i] = at(first + l, i);
            std::vector<float> out(size_t(n) * count);
            for (int l = 0; l < count; ++l) {
                double* in = &line[padded * l + r];
                for (int i = 1; i <= r; ++i) in[-i] = in[reflect(-i, n)], in[n - 1 + i] = in[reflect(n - 1 + i, n)];
                for (int from = 0; from < n; from += span) {
                    const int size = std::min(span, n - from);
                    double sum[span] = {};
                    for (int j = -r; j <= r; ++j) {
                        const double tap = w[j + r], *x = in + from + j;
                        for (int i = 0; i < size; ++i) sum[i] += tap * x[i];
                    }
                    for (int i = 0; i < size; ++i) out[size_t(n) * l + from + i] = float(sum[i]);
                }
            }
            for (int i = 0; i < n; ++i)
                for (int l = 0; l < count; ++l) at(first + l, i) = out[size_t(n) * l + i];
        }
    }
}

// Dye density above base of `linear` (linear sRGB) on this film: exposed, halated and developed, before any scan.
// Takes the picture over: at most two frame-sized buffers are alive while the crystals develop.
Image negative(Image linear, const RenderOptions& o) {
    const Stock& t = *o.film;
    const int w = linear.width, h = linear.height;
    const size_t n = size_t(w) * h;
    const Plan pl = plan(o, w, h);
    // Crystal records already include push, temperature and development gain.
    const double grain = o.crystalGrain ? 0 : pl.grain, pitch = pl.pitch, sites = pl.sites;
    const float gain = pl.gain, scale = pl.scale;
    const Mat3& proj = pl.proj;
    std::vector<float> e = std::move(linear.data);
    if (t.glow.thickness > 0) {
        const Veil back = o.halo ? veil(e.data(), w, h, t, o.kelvin, pitch, o.x, o.y, o.white) : Veil{};
        exposeGlowing(e, w, h, t, o.kelvin, scale, o.halo, pitch, back, o.x, o.y);
    } else {
#pragma omp parallel for schedule(guided)
        for (size_t p = 0; p < n; ++p) {
            const Vec3 l = {e[p * 3], e[p * 3 + 1], e[p * 3 + 2]};
            for (int k = 0; k < 3; ++k) e[p * 3 + k] = (l[0] * proj[0][k] + l[1] * proj[1][k] + l[2] * proj[2][k]) * scale;
        }
    }
    if (o.halo && !(t.glow.thickness > 0)) {
        // Reflected photons re-expose the emulsion through the backing.
        std::vector<float> spread = e;
        for (int k = 0; k < 3; ++k) blur(spread, w, h, 3, k, 80 / pitch);
        for (size_t i = 0; i < e.size(); ++i) e[i] += float(o.halo) * backing[i % 3] * spread[i];
    }
    Image out(w, h);
    const bool crystals = o.crystalGrain && o.grain > 0;
    if (crystals) {
        // Reuse the projected, halated exposure. Only the fluctuations come from the
        // crystal population, retaining the Gold curve and scanner for every mode.
        const CrystalSettings cs = bath(o);
        if (o.everyCrystal) addEveryCrystal(out, e, cs, o.seed - uint32_t(o.frame), o.frame, o.x, o.y, pitch, o.grain, *o.everyCrystal, o.device, t);
        else addCrystalNoise(out, e, cs, o.seed - uint32_t(o.frame), o.frame, o.x, o.y, pitch, o.grain, t);
    }
    std::vector<float> noise(grain ? n * 3 : 0);
    const uint64_t seedKey = mix64(o.seed);
#pragma omp parallel for schedule(guided)
    for (size_t p = 0; p < n; ++p) {
        Vec3 hv = {e[p * 3], e[p * 3 + 1], e[p * 3 + 2]}, d, var;
        latentWith(t, hv, d, &var);
        if (grain) {
            int px = int(p % w) + o.x, py = int(p / w) + o.y;
            uint64_t k = key(seedKey, (uint64_t(uint32_t(py)) << 32) | uint32_t(px));
            for (int c = 0; c < 3; ++c) {
                if (!o.discrete) {
                    noise[p * 3 + c] = float(normal(k, c) * std::sqrt(var[c] / sites));
                    continue;
                }
                // Binomial count of developable sites per class, relative to its expectation.
                double dev = 0;
                for (int r = 0; r < rates; ++r) {
                    float q = std::min(hv[c] * t.rate[r], 32.f);
                    double pr = std::clamp(1 - std::exp(-q) * (1 + q * (1 + q * (.5f + q / 6))), 0.f, 1.f);
                    double cnt = std::max(1., std::rint(double(t.mass[r][c]) * sites));
                    uint64_t ck = key(k, uint64_t(c * rates + r));
                    double hits = 0;
                    // ponytail: exact Bernoulli sum up to 256 sites, normal approximation above.
                    if (cnt <= 256)
                        for (int s = 0; s < int(cnt); ++s) hits += uniform(ck, uint64_t(s) + 2) < pr;
                    else
                        hits = cnt * pr + normal(ck, 0) * std::sqrt(cnt * pr * (1 - pr));
                    dev += (hits / cnt - pr) * t.mass[r][c];
                }
                noise[p * 3 + c] = float(dev);
            }
        }
        for (int c = 0; c < 3; ++c) {
            float& density = out.data[p * 3 + c];
            density = crystals ? std::max(0.f, d[c] * gain + density) : d[c];
        }
    }
    if (grain) {
        const double radius = pl.radius;
        if (radius > .25)
            for (int c = 0; c < 3; ++c) blur(noise, w, h, 3, c, radius);
        for (size_t i = 0; i < out.data.size(); ++i)
            out.data[i] = std::max(0.f, out.data[i] + float(grain) * noise[i]);
    }
    if (!crystals && gain != 1)
        for (float& d : out.data) d *= gain;
    return out;
}

Image render(const Image& x, const RenderOptions& o) {
    const size_t n = size_t(x.width) * x.height;
    Image linear(x.width, x.height), base(x.width, x.height);
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < x.data.size(); ++i) {
        linear.data[i] = decode(x.data[i]);
        base.data[i] = o.ev ? encode(linear.data[i] * float(std::exp2(o.ev))) : std::clamp(x.data[i], 0.f, 1.f);
    }
    if (o.mix <= 0) return base;
    Image out = negative(std::move(linear), o);
#pragma omp parallel for schedule(guided)
    for (size_t p = 0; p < n; ++p) {
        Vec3 v = positive({out.data[p * 3], out.data[p * 3 + 1], out.data[p * 3 + 2]}, *o.film);
        for (int c = 0; c < 3; ++c) {
            float b = base.data[p * 3 + c];
            out.data[p * 3 + c] = b + (encode(v[c]) - b) * float(o.mix);
        }
    }
    return out;
}

}  // namespace gold

namespace {
gold::RenderOptions options(const Settings& s, const FrameInfo& f) {
    gold::RenderOptions o;
    o.ev = exposureEv(s, f);  // Exposure / 10 plus flicker, as 1.0 passes ev
    o.mix = s.number("Mix") / 100;
    o.grain = s.number("Grain") / 100;
    o.halo = s.number("Halation") / 100 * (1 - s.number("AH backing") / 100);
    o.push = s.number("Push pull");
    int gauge = s.integer("Gauge");
    if (gauge < 0 || gauge >= int(std::size(gates))) throw std::invalid_argument("Gauge out of range");
    o.gate = gates[gauge];
    o.kelvin = 100 * s.number("Illuminant");
    o.time = s.number("Dev time");
    o.temp = s.number("Dev temp");
    o.size = s.number("Size");
    o.discrete = s.integer("Discrete sites") == 1;
    o.crystalGrain = s.integer("Discrete sites") >= 2;
    if (s.integer("Discrete sites") == 3) o.everyCrystal = f.crystals;
    o.frame = f.frame;
    o.seed = f.seed + uint32_t(s.integer("Seed")) + uint32_t(f.frame);
    o.fullWidth = f.fullWidth;
    o.fullHeight = f.fullHeight;
    o.x = f.x;
    o.y = f.y;
    return o;
}

// gold.comp push constants.
struct GoldPush {
    int mode, w, h, ch, x0, y0, flags, haloTaps, noiseTaps;
    uint32_t seedLo, seedHi;
    float halo, scale, gain, grain, sites, mix, evGain;
    float proj[9];
    int tables;
};
}  // namespace

// gold.comp, per channel c (the film model is per layer until the scan): 1 vertical halation blur of
// the exposure into luma (scratch), 2 exposure (+ horizontal blur) into binding 1, 3 vertical blur of
// the grain noise into luma, 4 developed density (+ horizontal blur of the noise) into binding 1;
// then 5 scan, shoulder and mix into the frame. Crystal statistics: 6 gathers the noise
// clouds into luma and 4 adds them. Luma is not read after this stage under Renderer 1
// (classic grain and the film stage are off), and the CPU path drops it.
bool GoldStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const {
    if (s.integer("Renderer") != 1) return true;
    const gold::RenderOptions o = options(s, f);
    const bool crystals = o.grain && o.crystalGrain;
    if (crystals && o.everyCrystal && o.mix > 0) return false;  // apply() runs crystal.comp in tiles
    uint64_t crystalKeys[3];
    GoldPush q{};
    q.w = g.width(), q.h = g.height(), q.x0 = o.x, q.y0 = o.y;
    q.mix = float(o.mix), q.evGain = float(std::exp2(o.ev));
    q.flags = o.ev ? 1 : 0;
    std::vector<float> t;
    std::vector<std::pair<int, int>> passes;  // (mode, channel)
    if (o.mix > 0) {
        const gold::Plan pl = gold::plan(o, q.w, q.h);
        q.gain = pl.gain, q.scale = pl.scale, q.grain = float(pl.grain), q.sites = float(pl.sites);
        q.halo = float(o.halo);
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k) q.proj[c * 3 + k] = pl.proj[c][k];
        const uint64_t key = gold::mix64(o.seed);
        q.seedLo = uint32_t(key), q.seedHi = uint32_t(key >> 32);
        // Tables: rate[16], mass[16][3], scanTables(), halation taps, noise taps (layout in gold.comp).
        for (int r = 0; r < gold::classes; ++r) t.push_back(gold::classRate(r));
        for (int r = 0; r < gold::classes; ++r)
            for (int k = 0; k < 3; ++k) t.push_back(gold::classMass(r, k));
        const std::vector<float> scan = gold::scanTables();
        t.insert(t.end(), scan.begin(), scan.end());
        if (o.halo) {
            const std::vector<double> w = gold::gaussian(80 / pl.pitch);
            q.haloTaps = int(w.size()) / 2, q.flags |= 2;
            t.insert(t.end(), w.begin(), w.end());
        }
        if (pl.grain) q.flags |= 4 | (o.discrete ? 16 : 0);
        if (pl.grain && pl.radius > .25) {
            const std::vector<double> w = gold::gaussian(pl.radius);
            q.noiseTaps = int(w.size()) / 2, q.flags |= 8;
            // ponytail: each tap redraws its pixel's sites, and one submission of many seconds trips the GPU
            // watchdog on integrated parts. Past this the CPU renders; store the raw noise to lift it.
            if (o.discrete && double(q.w) * q.h * q.noiseTaps > 5e8) return false;
            t.insert(t.end(), w.begin(), w.end());
        }
        if (crystals) {
            double largest;
            q.flags = (q.flags & ~(4 | 8 | 16)) | 32;
            q.sites = float(pl.pitch), q.grain = float(o.grain), q.tables = int(t.size());
            crystalNoiseTables(gold::bath(o), o.seed - uint32_t(o.frame), o.frame, pl.pitch, t, crystalKeys, largest);
            q.noiseTaps = int(std::ceil(3 * largest / pl.pitch));
        }
        for (int c = 0; c < 3; ++c) {
            if (o.halo) passes.push_back({1, c});
            passes.push_back({2, c});
            if (q.flags & 8) passes.push_back({3, c});
            if (crystals) passes.push_back({6, c});
            passes.push_back({4, c});
        }
    }
    passes.push_back({5, 0});
#ifdef WITH_VULKAN
    for (auto [mode, c] : passes) {
        q.mode = mode, q.ch = c;
        if (crystals) q.seedLo = uint32_t(crystalKeys[c]), q.seedHi = uint32_t(crystalKeys[c] >> 32);
        g.pass(gold_comp, sizeof gold_comp, q, uint32_t(q.w + 15) / 16, uint32_t(q.h + 15) / 16, t);
    }
#endif
    return true;
}

Image GoldStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    if (s.integer("Renderer") != 1) return in;
    return gold::render(in, options(s, f));
}

// Looking closer: negative()'s exposure around a spot, then the crystals there (crystal.h drawCrystals).
namespace gold {
Veil closerVeil(const Image& linear, const RenderOptions& o) {
    if (!(o.film->glow.thickness > 0) || !o.halo) return {};
    return veil(linear.data.data(), linear.width, linear.height, *o.film, o.kelvin, plan(o, linear.width, linear.height).pitch, 0, 0, o.white);
}

// The light on width x height pixels of the picture from (x, y), as negative() works it out for all of them.
static std::vector<float> lightOn(const Image& linear, const RenderOptions& o, const Plan& pl, int x, int y, int width, int height, const Veil* known) {
    const int w = linear.width, h = linear.height;
    const Stock& film = *o.film;
    const bool glowing = film.glow.thickness > 0, halo = o.halo && !glowing;
    const std::vector<double> taps = halo ? gaussian(80 / pl.pitch) : std::vector<double>(1, 1.);
    const int r = glowing ? scatterReach(film, pl.pitch) : int(taps.size()) / 2;  // pixels around them whose light comes in too
    const int rx = std::max(x - r, 0), ry = std::max(y - r, 0);
    const int rw = std::min(x + width + r, w) - rx, rh = std::min(y + height + r, h) - ry;
    std::vector<float> e(size_t(rw) * rh * 3);
#pragma omp parallel for if (size_t(rw) * rh > few)
    for (int j = 0; j < rh; ++j)
        for (int i = 0; i < rw; ++i) {
            const float* l = &linear.data[((size_t(ry) + j) * w + rx + i) * 3];
            for (int k = 0; k < 3; ++k) e[(size_t(j) * rw + i) * 3 + k] = glowing ? l[k] : (l[0] * pl.proj[0][k] + l[1] * pl.proj[1][k] + l[2] * pl.proj[2][k]) * pl.scale;
        }
    if (glowing) {
        const Veil made = known ? Veil{} : closerVeil(linear, o);
        exposeGlowing(e, rw, rh, film, o.kelvin, pl.scale, o.halo, pl.pitch, known ? *known : made, rx, ry);
    }
    // blur() of the part that is needed, with its sums in its order: the same floats.
    const size_t line = size_t(rw) * 3, own = size_t(width) * 3;
    std::vector<float> lit(own * height);
    const auto reflect = [](int i, int n) {
        const int m = ((i % (2 * n)) + 2 * n) % (2 * n);
        return m < n ? m : 2 * n - 1 - m;
    };
#pragma omp parallel for schedule(guided) if (size_t(rw) * rh > few)
    for (int j = 0; j < height; ++j) {
        const int row = y + j;
        float* out = &lit[size_t(j) * own];
        std::copy_n(&e[size_t(row - ry) * line + size_t(x - rx) * 3], own, out);
        if (!halo) continue;
        // Rows and columns past the picture's edge are its mirror image; past the part read they are never asked for.
        std::vector<double> sum(line);
        for (int t = -r; t <= r; ++t) {
            const float* from = &e[size_t(reflect(row + t, h) - ry) * line];
            const double part = taps[size_t(t + r)];
            for (size_t i = 0; i < line; ++i) sum[i] += part * from[i];
        }
        std::vector<float> wide(own + size_t(2 * r) * 3);  // one row, r pixels more on either side
        for (int i = -r; i < width + r; ++i)
            for (int k = 0; k < 3; ++k) wide[size_t(i + r) * 3 + k] = float(sum[size_t(reflect(x + i, w) - rx) * 3 + k]);
        std::vector<double> spread(own);
        for (int t = 0; t <= 2 * r; ++t)
            for (size_t i = 0; i < own; ++i) spread[i] += taps[size_t(t)] * wide[i + size_t(t) * 3];
        for (size_t i = 0; i < own; ++i) out[i] += float(o.halo) * backing[i % 3] * float(spread[i]);
    }
    return lit;
}

Image closer(const Image& linear, const RenderOptions& o, double x, double y, double px, int width, int height, const Veil* known,
             const std::function<void()>& between) {
    const int w = linear.width, h = linear.height;
    if (w <= 0 || h <= 0 || linear.data.size() != size_t(w) * h * 3) throw std::invalid_argument("Invalid picture");
    const Plan pl = plan(o, w, h);
    if (!(x >= 0 && x <= 1 && y >= 0 && y <= 1) || width <= 0 || height <= 0 || !(px >= .01) || px > pl.pitch * (1 + 1e-6))
        throw std::invalid_argument("Invalid view of the crystals");
    const CrystalSettings cs = bath(o);
    CrystalSpot spot;
    spot.pitch = pl.pitch, spot.px = std::min(px, pl.pitch);
    spot.gx = std::lround(x * w * pl.pitch / spot.px - width / 2.), spot.gy = std::lround(y * h * pl.pitch / spot.px - height / 2.);
    // The pixels the view touches, and around them those whose crystals count too.
    const auto pixel = [&](long g, bool last) { return int(last ? std::ceil(g * spot.px / pl.pitch - 1e-6) : std::floor(g * spot.px / pl.pitch + 1e-6)); };
    spot.x0 = std::clamp(pixel(spot.gx, false), 0, w), spot.x1 = std::clamp(pixel(spot.gx + width, true), spot.x0, w);
    spot.y0 = std::clamp(pixel(spot.gy, false), 0, h), spot.y1 = std::clamp(pixel(spot.gy + height, true), spot.y0, h);
    Image view(width, height);
    if (spot.x0 == spot.x1 || spot.y0 == spot.y1) return view;
    const int border = crystalBorder(cs, pl.pitch, *o.film);
    spot.x = std::max(spot.x0 - border, 0), spot.y = std::max(spot.y0 - border, 0);
    spot.width = std::min(spot.x1 + border, w) - spot.x, spot.height = std::min(spot.y1 + border, h) - spot.y;
    const std::vector<float> lit = lightOn(linear, o, pl, spot.x, spot.y, spot.width, spot.height, known);
    std::vector<float> curve(lit.size());
#pragma omp parallel for schedule(guided)
    for (size_t p = 0; p < lit.size() / 3; ++p) {
        Vec3 d;
        latent({lit[p * 3], lit[p * 3 + 1], lit[p * 3 + 2]}, d, nullptr, *o.film);
        for (int c = 0; c < 3; ++c) curve[p * 3 + c] = d[c] * pl.gain;
    }
    spot.exposure = lit.data(), spot.curve = curve.data();
    drawCrystals(view, spot, cs, o.seed - uint32_t(o.frame), o.frame, o.device, *o.film, between);
    return view;
}

std::vector<Crystal> crystals(const Image& linear, const RenderOptions& o, double x, double y, double width, double height, double slice, const Veil* known) {
    const int w = linear.width, h = linear.height;
    if (w <= 0 || h <= 0 || linear.data.size() != size_t(w) * h * 3) throw std::invalid_argument("Invalid picture");
    const Plan pl = plan(o, w, h);
    const double x0 = std::max(0., x - width / 2), x1 = std::min(x + width / 2, w * pl.pitch);
    const double y0 = std::max(0., y - height / 2), y1 = std::min(y + height / 2, h * pl.pitch);
    if (!(x0 < x1 && y0 < y1 && slice > 0)) return {};
    CrystalSpot spot;
    spot.pitch = pl.pitch;
    spot.x = std::min(int(x0 / pl.pitch), w - 1), spot.y = std::min(int(y0 / pl.pitch), h - 1);
    spot.width = std::min(int(x1 / pl.pitch) + 1, w) - spot.x, spot.height = std::min(int(y1 / pl.pitch) + 1, h) - spot.y;
    const std::vector<float> lit = lightOn(linear, o, pl, spot.x, spot.y, spot.width, spot.height, known);
    spot.exposure = lit.data();
    return listCrystals(spot, x0, y0, x1, y1, slice, bath(o), o.seed - uint32_t(o.frame), o.frame, *o.film);
}
}  // namespace gold
