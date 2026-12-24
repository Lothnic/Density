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

const float unit = float(std::pow(10., reference) / .18);
const Vec3 base = {.21f, .55f, .88f};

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

struct Tables {
    double basis[bands][3], weight[bands][3];
    float rate[rates], dyes[bands][3], scanner[bands][3];
    Vec3 mid;
    double inverse[3][3];
    Tables();
};

void latentWith(const Tables& t, const Vec3& h, Vec3& mean, Vec3* var);
Vec3 scanWith(const Tables& t, const Vec3& density);

const Tables& tables() {
    static const Tables t;
    return t;
}

Tables::Tables() {
    const double bc[] = {634, 543, 446}, bw[] = {32, 28, 30};
    const double sc[] = {636, 545, 446}, sw[] = {31, 25, 24};
    const double dc[] = {650, 548, 448}, dw[] = {48, 39, 36};
    const double nc[] = {645, 546, 449}, nw[] = {21, 18, 19};
    const double mx[] = {400, 450, 550, 650, 700}, my[] = {.94, .88, .55, .21, .18};
    auto ill = illuminant(6500);
    double norm[3] = {}, scan[3] = {};
    double raw[bands][3];
    for (int i = 0; i < bands; ++i) {
        double sum = 0, lens = .96 - .08 * std::pow((wave(i) - 550) / 150, 2);
        int s = 0;
        while (s < 3 && wave(i) > mx[s + 1]) ++s;
        double maskv = my[s] + (my[s + 1] - my[s]) * (wave(i) - mx[s]) / (mx[s + 1] - mx[s]);
        for (int k = 0; k < 3; ++k) {
            basis[i][k] = bell(i, bc[k], bw[k]);
            sum += basis[i][k];
            weight[i][k] = bell(i, sc[k], sw[k]) * wave(i) * lens;
            norm[k] += ill[i] * weight[i][k];
            dyes[i][k] = float(bell(i, dc[k], dw[k]));
            raw[i][k] = bell(i, nc[k], nw[k]) * wave(i) * std::pow(10., -maskv);
            scan[k] += raw[i][k];
        }
        for (int k = 0; k < 3; ++k) basis[i][k] /= sum;
    }
    for (int i = 0; i < bands; ++i)
        for (int k = 0; k < 3; ++k) {
            weight[i][k] /= norm[k];
            scanner[i][k] = float(raw[i][k] / scan[k]);
        }
    for (int r = 0; r < rates; ++r) rate[r] = float(4 * std::pow(10., -(-3.1 + 4.18 * r / 15)));

    // _reference(): scanner cross-talk inverted at middle grey, keeping the density curve's slope.
    Vec3 h;
    h.fill(float(std::pow(10., reference)));
    Vec3 d, hi, lo;
    latentWith(*this, h, d, nullptr);
    mid = scanWith(*this, d);
    double jac[3][3], gamma[3];
    for (int i = 0; i < 3; ++i) {
        Vec3 a = d, b = d;
        a[i] += .002f;
        b[i] -= .002f;
        Vec3 sa = scanWith(*this, a), sb = scanWith(*this, b);
        for (int j = 0; j < 3; ++j) jac[i][j] = (double(sa[j]) - sb[j]) / (double(a[i]) - b[i]);
    }
    Vec3 up = h, down = h;
    for (auto& v : up) v = float(v * std::pow(10., .5));
    for (auto& v : down) v = float(v * std::pow(10., -.5));
    latentWith(*this, up, hi, nullptr);
    latentWith(*this, down, lo, nullptr);
    for (int i = 0; i < 3; ++i) gamma[i] = double(hi[i]) - lo[i];
    double det = jac[0][0] * (jac[1][1] * jac[2][2] - jac[1][2] * jac[2][1]) -
                 jac[0][1] * (jac[1][0] * jac[2][2] - jac[1][2] * jac[2][0]) +
                 jac[0][2] * (jac[1][0] * jac[2][1] - jac[1][1] * jac[2][0]);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            int i1 = (j + 1) % 3, i2 = (j + 2) % 3, j1 = (i + 1) % 3, j2 = (i + 2) % 3;
            inverse[i][j] = (jac[i1][j1] * jac[i2][j2] - jac[i1][j2] * jac[i2][j1]) / det / gamma[j];
        }
}

void latentWith(const Tables& t, const Vec3& h, Vec3& mean, Vec3* var) {
    mean.fill(0);
    if (var) var->fill(0);
    for (int r = 0; r < rates; ++r)
        for (int k = 0; k < 3; ++k) {
            float q = std::min(h[k] * t.rate[r], 32.f);
            float p = std::clamp(1 - std::exp(-q) * (1 + q * (1 + q * (.5f + q / 6))), 0.f, 1.f);
            mean[k] += mass[r][k] * p;
            if (var) (*var)[k] += mass[r][k] * p * (1 - p);
        }
}

Vec3 scanWith(const Tables& t, const Vec3& density) {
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

Mat3 projection(double kelvin) {
    const Tables& t = tables();
    auto ill = illuminant(kelvin);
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
    const Tables& t = tables();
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

void latent(const Vec3& h, Vec3& mean, Vec3* var) { latentWith(tables(), h, mean, var); }

float classRate(int r) { return tables().rate[r]; }
float classMass(int r, int layer) { return mass[r][layer]; }

Vec3 scanDensity(const Vec3& density) { return scanWith(tables(), density); }

Vec3 positive(const Vec3& density) {
    const Tables& t = tables();
    static const float balance[3] = {1.045f, 1.f, .94f};
    Vec3 s = scanDensity(density), v;
    for (int j = 0; j < 3; ++j) {
        double e = 0;
        for (int i = 0; i < 3; ++i) e += (double(s[i]) - t.mid[i]) * t.inverse[i][j];
        v[j] = shoulder(float(.18 * std::pow(10., e)) * balance[j]);
    }
    return v;
}

std::vector<float> scanTables() {
    const Tables& t = tables();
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
    p.proj = projection(o.kelvin);
    p.scale = float(std::pow(10., reference) / .18 * std::exp2(p.ev));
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
    // scipy filters axis 0 (rows) first, then axis 1, rounding to float32 in between.
    for (int pass = 0; pass < 2; ++pass) {
        int n = pass ? width : height, lines = pass ? height : width;
        #pragma omp parallel for schedule(guided)
        for (int l = 0; l < lines; ++l) {
            std::vector<float> line(n);
            auto at = [&](int i) -> float& {
                return data[(size_t(pass ? l : i) * width + (pass ? i : l)) * channels + channel];
            };
            for (int i = 0; i < n; ++i) line[i] = at(i);
            for (int i = 0; i < n; ++i) {
                double acc = 0;
                for (int j = -r; j <= r; ++j) acc += w[j + r] * line[reflect(i + j, n)];
                at(i) = float(acc);
            }
        }
    }
}

Image render(const Image& x, const RenderOptions& o) {
    const Tables& t = tables();
    const int w = x.width, h = x.height;
    const size_t n = size_t(w) * h;
    Image linear(w, h), base(w, h), out(w, h);
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < x.data.size(); ++i) {
        linear.data[i] = decode(x.data[i]);
        base.data[i] = o.ev ? encode(linear.data[i] * float(std::exp2(o.ev))) : std::clamp(x.data[i], 0.f, 1.f);
    }
    if (o.mix <= 0) return base;
    const Plan pl = plan(o, w, h);
    // Crystal records already include push, temperature and development gain.
    const double grain = o.crystalGrain ? 0 : pl.grain, pitch = pl.pitch, sites = pl.sites;
    const float gain = pl.gain, scale = pl.scale;
    const Mat3& proj = pl.proj;
    std::vector<float> e(n * 3);
#pragma omp parallel for schedule(guided)
    for (size_t p = 0; p < n; ++p)
        for (int k = 0; k < 3; ++k) {
            const float* l = &linear.data[p * 3];
            e[p * 3 + k] = (l[0] * proj[0][k] + l[1] * proj[1][k] + l[2] * proj[2][k]) * scale;
        }
    if (o.halo) {
        // Reflected photons re-expose the emulsion through the backing.
        const float tint[3] = {.145f, .031f, .006f};
        std::vector<float> spread = e;
        for (int k = 0; k < 3; ++k) blur(spread, w, h, 3, k, 80 / pitch);
        for (size_t i = 0; i < e.size(); ++i) e[i] += float(o.halo) * tint[i % 3] * spread[i];
    }
    const bool crystals = o.crystalGrain && o.grain > 0;
    if (crystals) {
        // Reuse the projected, halated exposure. Only the fluctuations come from the
        // crystal population, retaining the Gold curve and scanner for every mode.
        CrystalSettings cs;
        cs.time = o.time;
        cs.temp = o.temp;
        cs.push = o.push;
        if (o.everyCrystal) addEveryCrystal(out, e, cs, o.seed - uint32_t(o.frame), o.frame, o.x, o.y, pitch, o.grain, *o.everyCrystal);
        else addCrystalNoise(out, e, cs, o.seed - uint32_t(o.frame), o.frame, o.x, o.y, pitch, o.grain);
    }
    std::vector<float> noise(grain ? n * 3 : 0);
    const uint64_t seedKey = mix64(o.seed);
#pragma omp parallel for schedule(guided)
    for (size_t p = 0; p < n; ++p) {
        Vec3 hv = {e[p * 3], e[p * 3 + 1], e[p * 3 + 2]}, d, var;
        latent(hv, d, &var);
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
                    double cnt = std::max(1., std::rint(double(mass[r][c]) * sites));
                    uint64_t ck = key(k, uint64_t(c * rates + r));
                    double hits = 0;
                    // ponytail: exact Bernoulli sum up to 256 sites, normal approximation above.
                    if (cnt <= 256)
                        for (int s = 0; s < int(cnt); ++s) hits += uniform(ck, uint64_t(s) + 2) < pr;
                    else
                        hits = cnt * pr + normal(ck, 0) * std::sqrt(cnt * pr * (1 - pr));
                    dev += (hits / cnt - pr) * mass[r][c];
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
#pragma omp parallel for schedule(guided)
    for (size_t p = 0; p < n; ++p) {
        const float scaleDensity = crystals ? 1.f : gain;
        Vec3 d = {out.data[p * 3] * scaleDensity, out.data[p * 3 + 1] * scaleDensity, out.data[p * 3 + 2] * scaleDensity};
        Vec3 v = positive(d);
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
            CrystalSettings cs;
            cs.time = o.time, cs.temp = o.temp, cs.push = o.push;
            double largest;
            q.flags = (q.flags & ~(4 | 8 | 16)) | 32;
            q.sites = float(pl.pitch), q.grain = float(o.grain), q.tables = int(t.size());
            crystalNoiseTables(cs, o.seed - uint32_t(o.frame), o.frame, pl.pitch, t, crystalKeys, largest);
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
