#include "paper.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include "exposure.h"

namespace latent {
namespace {
constexpr int bands = gold::bands;  // 400..700 nm in 10 nm steps
constexpr float ln10 = 2.302585093f;

// Dye density of a colour paper (process RA-4) per unit of cyan, magenta and yellow dye, read from the vector paths of
// the graph on page 5 of https://business.kodakmoments.com/sites/default/files/files/products/e4070.pdf (Dec 2017).
constexpr float dye[bands][3] = {
    {0.122, 0.079, 0.588},    {0.094, 0.066, 0.722},    {0.065, 0.056, 0.832},
    {0.048, 0.055, 0.937},    {0.037, 0.064, 0.997},    {0.030, 0.085, 0.985},
    {0.028, 0.124, 0.928},    {0.030, 0.185, 0.821},    {0.032, 0.266, 0.671},
    {0.035, 0.372, 0.509},    {0.041, 0.507, 0.360},    {0.048, 0.654, 0.241},
    {0.060, 0.787, 0.157},    {0.078, 0.885, 0.100},    {0.108, 0.962, 0.064},
    {0.156, 1.001, 0.042},    {0.223, 0.944, 0.027},    {0.302, 0.779, 0.016},
    {0.408, 0.557, 0.010},    {0.544, 0.358, 0.008},    {0.699, 0.216, 0.008},
    {0.830, 0.127, 0.009},    {0.903, 0.077, 0.010},    {0.944, 0.049, 0.010},
    {0.982, 0.032, 0.010},    {1.000, 0.023, 0.010},    {0.956, 0.016, 0.010},
    {0.852, 0.013, 0.008},    {0.702, 0.010, 0.007},    {0.548, 0.009, 0.005},
    {0.421, 0.008, 0.004},
};
// What the eye makes of the print in daylight: CIE 1931 x y z times CIE D65 / 100.
constexpr double eye[bands][3] = {
    {0.0118, 0.0003, 0.0562},    {0.0398, 0.0011, 0.1898},    {0.1256, 0.0037, 0.6032},
    {0.2461, 0.0101, 1.2010},    {0.3652, 0.0241, 1.8320},    {0.3934, 0.0445, 2.0735},
    {0.3426, 0.0707, 1.9665},    {0.2244, 0.1045, 1.4789},    {0.1108, 0.1611, 0.9424},
    {0.0348, 0.2263, 0.5062},    {0.0054, 0.3532, 0.2974},    {0.0100, 0.5422, 0.1705},
    {0.0663, 0.7440, 0.0819},    {0.1782, 0.9283, 0.0454},    {0.3032, 0.9961, 0.0212},
    {0.4510, 1.0353, 0.0091},    {0.5945, 0.9950, 0.0039},    {0.7341, 0.9171, 0.0020},
    {0.8777, 0.8334, 0.0016},    {0.9102, 0.6714, 0.0010},    {0.9561, 0.5680, 0.0007},
    {0.8983, 0.4507, 0.0003},    {0.7493, 0.3341, 0.0002},    {0.5351, 0.2207, 0.0000},
    {0.3749, 0.1465, 0.0000},    {0.2269, 0.0856, 0.0000},    {0.1323, 0.0489, 0.0000},
    {0.0719, 0.0263, 0.0000},    {0.0366, 0.0133, 0.0000},    {0.0158, 0.0057, 0.0000},
    {0.0082, 0.0029, 0.0000},

};
constexpr double display[3][3] = {  // XYZ to linear sRGB, IEC 61966-2-1
    {3.2404542, -1.5371385, -.4985314}, {-.9692660, 1.8760108, .0415560}, {.0556434, -.2040259, 1.0572252}};
constexpr float luminance[3] = {.2126f, .7152f, .0722f};

// The characteristic curve: density over log exposure as a toe and a shoulder, d = toe(slope x (log light)). On page 4
// of the same publication the mean of the three layers is this formula to .008 density with slope 7.5 per decade of
// exposure, toe 1, range 2.43, shoulder .85. Only the slope is ours: behind a negative of contrast .59 the paper's own
// would be 4.4 per decade of the scene. 2.7 makes the print as contrasty as a camera's own picture (docs/paper.md).
constexpr float slope = 2.7f, middle = .1865f;  // solved for: grey .18 prints as .18
constexpr float range = 2.43f, shoulder = .85f;
constexpr float clear = .005f;  // clear film reads as this much light; the paper is exposed so that it prints black
// On the curve alone orange turns yellow and blue turns cyan as they brighten. The colour in the middle is moved to where
// it keeps the hue of the light, by at most this much density: beyond that one bright lamp would dim its surroundings.
constexpr float hue = .1f;
// Couplers that make up for the dyes' stray absorption: density of each layer (row) per wanted density of red, green,
// blue. Rows add to 1, so greys are untouched. Fitted to keep the hue of skin, lamps, foliage, sky and eight more
// colours at three exposures, half of them through Gold (docs/paper.md).
constexpr float couplers[3][3] = {{1.0903f, -.0950f, .0047f}, {-.2571f, 1.3244f, -.0673f}, {-.0833f, -.0485f, 1.1318f}};

constexpr int steps = 288;
constexpr float densest = 3.6f;

float softplus(float x) { return x > 20 ? x : std::log1p(std::exp(x)); }

float curve(float light) {
    light = light * light / (light + clear) + 1e-7f;
    const float toe = softplus(middle - slope * std::log10(light / .18f));
    return shoulder * (softplus(range / shoulder) - softplus((range - toe) / shoulder));
}

struct Sheet {
    float view[bands][3];               // transmitted light to linear sRGB, bare paper = 1
    float amount[steps + 1][3];         // dye of each layer that together make a grey of this density
    float black;
    Sheet() {
        double v[bands][3], white[3] = {};
        for (int i = 0; i < bands; ++i)
            for (int k = 0; k < 3; ++k) {
                v[i][k] = 0;
                for (int j = 0; j < 3; ++j) v[i][k] += display[k][j] * eye[i][j];
                white[k] += v[i][k];
            }
        for (int i = 0; i < bands; ++i)
            for (int k = 0; k < 3; ++k) view[i][k] = float(v[i][k] /= white[k]);
        double c[3] = {};
        for (int s = 0; s <= steps; ++s) {
            const double wanted = std::pow(10., -double(densest) * s / steps);
            for (int turn = 0; turn < 12; ++turn) {  // Newton: three dyes, three colours
                double out[3] = {-wanted, -wanted, -wanted}, m[3][3] = {};
                for (int i = 0; i < bands; ++i) {
                    const double t = std::exp(-double(ln10) * (c[0] * dye[i][0] + c[1] * dye[i][1] + c[2] * dye[i][2]));
                    for (int k = 0; k < 3; ++k) {
                        out[k] += t * v[i][k];
                        for (int j = 0; j < 3; ++j) m[k][j] += double(ln10) * t * v[i][k] * dye[i][j];
                    }
                }
                const auto det = [](const double (&a)[3][3]) {
                    return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                           a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                           a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
                };
                const double whole = det(m);
                for (int j = 0; j < 3; ++j) {
                    double part[3][3];
                    for (int k = 0; k < 3; ++k)
                        for (int q = 0; q < 3; ++q) part[k][q] = q == j ? out[k] : m[k][q];
                    c[j] += det(part) / whole;
                }
            }
            for (int j = 0; j < 3; ++j) amount[s][j] = float(c[j]);
        }
        black = std::exp(-ln10 * curve(0));
    }
};
const Sheet& sheet() {
    static const Sheet s;
    return s;
}

// A dye print can be deeper in colour than a screen: brought back towards grey of the same brightness, gently from
// four fifths of the way to the edge.
void fit(Vec3& v) {
    const float y = std::clamp(v[0] * luminance[0] + v[1] * luminance[1] + v[2] * luminance[2], 1e-6f, 1 - 1e-6f);
    float far = 0;
    for (float c : v) {
        float r = c > y ? (c - y) / (1 - y) : (y - c) / y;
        r *= r, r *= r;
        far += r * r;
    }
    far = std::pow(far, .125f);
    constexpr float from = .8f;
    if (far > from) {
        const float keep = (1 - (1 - from) * std::exp(-(far - from) / (1 - from))) / far;
        for (float& c : v) c = y + (c - y) * keep;
    }
    for (float& c : v) c = std::clamp(c, 0.f, 1.f);
}

// printLight() of a grey scene, and the scene: evenly spaced in log light.
struct Drift {
    static constexpr int count = 256;
    static constexpr float first = .01f, last = 23;
    float read[3][count], scene[count];  // natural logarithms
    explicit Drift(const gold::Stock& film) {
        for (int i = 0; i < count; ++i) {
            const float g = first * std::pow(last / first, float(i) / (count - 1)), h = g * film.unit;
            Vec3 density;
            gold::latent({h, h, h}, density, nullptr, film);
            const Vec3 l = gold::printLight(density, film);
            scene[i] = std::log(g);
            for (int c = 0; c < 3; ++c) read[c][i] = std::max(std::log(l[c]), i ? read[c][i - 1] + 1e-6f : -100.f);
        }
    }
};
}  // namespace

Vec3 paper(Film, const Vec3& scene) {
    const Sheet& s = sheet();
    Vec3 light, aim, d, amount;
    for (int c = 0; c < 3; ++c) light[c] = scene[c] > 0 ? std::min(scene[c], 1e6f) : 0;  // NaN: 0
    for (int c = 0; c < 3; ++c) d[c] = curve(light[c]), aim[c] = std::exp(-ln10 * d[c]);
    const auto [low, high] = std::minmax({light[0], light[1], light[2]});
    const auto [least, most] = std::minmax({aim[0], aim[1], aim[2]});
    if (high > low)
        for (int c = 0; c < 3; ++c) {
            // As far between the darkest and the brightest of the three as it is in the light.
            const float same = least + (light[c] - low) / (high - low) * (most - least);
            d[c] -= hue * std::tanh(std::log10(same / aim[c]) / hue);
        }
    const Vec3 wanted = d;
    for (int k = 0; k < 3; ++k) d[k] = couplers[k][0] * wanted[0] + couplers[k][1] * wanted[1] + couplers[k][2] * wanted[2];
    // A held-back layer runs out of dye softly, never below none. Greys have no spread and stay exact.
    const float a = d[0] - d[1], b = d[1] - d[2], e = d[2] - d[0], spread = .0025f * (a * a + b * b + e * e);
    for (int k = 0; k < 3; ++k) {
        d[k] = .5f * (d[k] + std::sqrt(d[k] * d[k] + spread));
        const float x = std::min(d[k] / densest * steps, float(steps));  // more than the table holds: its last grey
        const int i = std::min(int(x), steps - 1);
        amount[k] = s.amount[i][k] + (s.amount[i + 1][k] - s.amount[i][k]) * (x - i);
    }
    Vec3 out{};
    for (int i = 0; i < bands; ++i) {
        const float t = std::exp(-ln10 * (amount[0] * dye[i][0] + amount[1] * dye[i][1] + amount[2] * dye[i][2]));
        for (int c = 0; c < 3; ++c) out[c] += t * s.view[i][c];
    }
    for (float& c : out) c = (c - s.black) / (1 - s.black);
    fit(out);
    return out;
}

Vec3 neutral(Film film, const Vec3& light) {
    static const Drift gold(stock(Film::Gold)), silver(stock(Film::Silver));
    const Drift& t = film == Film::Silver ? silver : gold;
    Vec3 out;
    for (int c = 0; c < 3; ++c) {
        const float* r = t.read[c];
        const float x = std::log(std::max(light[c], 1e-12f));
        const int i = int(std::clamp<ptrdiff_t>(std::upper_bound(r, r + Drift::count, x) - r - 1, 0, Drift::count - 2));
        const float f = (x - r[i]) / (r[i + 1] - r[i]);
        const float y = f < 0   ? t.scene[0] + x - r[0]
                        : f > 1 ? t.scene[Drift::count - 1] + x - r[Drift::count - 1]
                                : t.scene[i] + (t.scene[i + 1] - t.scene[i]) * f;
        out[c] = std::exp(y);
    }
    return out;
}

}  // namespace latent
