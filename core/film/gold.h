#pragma once
// Gold 200 spectral negative and scanner model, ported from 1.0 gold_physics.py (see Physical.md).
// Layer order is red-sensitive/cyan, green-sensitive/magenta, blue-sensitive/yellow.
#include <array>
#include <cstdint>
#include <functional>
#include <vector>
#include "stage.h"

namespace gold {

using Vec3 = std::array<float, 3>;
using Mat3 = std::array<Vec3, 3>;  // [row][column], applied as a row vector times the matrix

constexpr int bands = 31;          // 400..700 nm in 10 nm steps
constexpr double reference = -1.14;  // log exposure of the 18% grey patch
extern const float unit;            // 10^reference / .18: relative exposure of linear 1.0
extern const Vec3 base;             // unexposed Status M density (graph start)

std::array<double, bands> illuminant(double kelvin);  // relative blackbody power, mean 1
Mat3 projection(double kelvin);                       // linear RGB -> layer exposure (before unit)
Vec3 exposeSpectrum(const double* radiance, double ev = 0);  // 31 nonnegative samples
double development(double timePct = 100, double tempC = 38);
struct PushPull { double density, speed, grain; };
PushPull pushPull(double stops);

void latent(const Vec3& h, Vec3& mean, Vec3* var = nullptr);  // expected dye density (and variance)
// The latent model's sensitivity classes: hits per unit relative exposure, and each class's dye
// density per layer when fully developed (latent mean = sum of mass x P(at least four hits)).
constexpr int classes = 16;
float classRate(int r);
float classMass(int r, int layer);
Vec3 scanDensity(const Vec3& density);
Vec3 positive(const Vec3& density);  // linear RGB with the soft shoulder
// positive()'s tables for GPU ports: dyes[bands][3], scanner[bands][3], mid[3], inverse[3][3].
std::vector<float> scanTables();
float encode(float v);
float decode(float v);

// scipy.ndimage.gaussian_filter along x and y of one channel of an interleaved image, mode 'reflect'.
void blur(std::vector<float>& data, int width, int height, int channels, int channel, double sigma);

// Counter-based random numbers shared with the crystal engine.
inline uint64_t mix64(uint64_t z) {
    z += 0x9e3779b97f4a7c15ull;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}
inline uint64_t key(uint64_t a, uint64_t b) { return mix64(a ^ mix64(b)); }
inline double uniform(uint64_t k, uint64_t counter) {  // open interval (0, 1)
    return (double(key(k, counter) >> 11) + .5) * 0x1p-53;
}
double normal(uint64_t k, uint64_t counter);  // uses counters 2*counter and 2*counter+1

// Statistical stand-ins for the NumPy draws of 1.0 (grain is matched by statistics, not values).
struct RenderOptions {
    double ev = 0, mix = 1, grain = 0, halo = 0, gate = 36, kelvin = 6500;
    double time = 100, temp = 38, size = 4, push = 0;
    bool discrete = false;
    bool crystalGrain = false;
    const std::function<void(double)>* everyCrystal = nullptr;  // with crystalGrain: FrameInfo::crystals
    int frame = 0;  // crystal keys keep seed and exposure index separate
    uint32_t seed = 0;
    int fullWidth = 0, fullHeight = 0, x = 0, y = 0;  // region placement for pitch and noise
};
Image render(const Image& srgb, const RenderOptions& o);  // 1.0 gold_physics.render

}  // namespace gold

// 1.0 engine.render's Renderer 1 path. Disabled (returns the input) unless "Renderer" == 1.
class GoldStage : public Stage {
public:
    std::string name() const override { return "gold"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};
