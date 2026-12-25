#pragma once
// Gold 200 spectral negative and scanner model, ported from 1.0 gold_physics.py (see Physical.md), and the same
// model for any other colour negative: a Stock holds all that tells one film from another. Gold is the default.
// Layer order is red-sensitive/cyan, green-sensitive/magenta, blue-sensitive/yellow.
#include <array>
#include <cstdint>
#include <functional>
#include <vector>
#include "stage.h"

// Where crystals are simulated. Auto: Vulkan compute (crystal.comp) when a device with 64-bit integer, float and
// atomic support is present, else the CPU.
enum class CrystalDevice { Auto, Cpu, Vulkan };
struct Crystal;  // crystal.h

namespace gold {

using Vec3 = std::array<float, 3>;
using Mat3 = std::array<Vec3, 3>;  // [row][column], applied as a row vector times the matrix

constexpr int bands = 31;          // 400..700 nm in 10 nm steps
constexpr double reference = -1.14;  // log exposure of the 18% grey patch
extern const float unit;            // 10^reference / .18: relative exposure of linear 1.0
extern const Vec3 base;             // unexposed Status M density (graph start)

constexpr int classes = 16;        // sensitivity classes of a layer

// What light does under the emulsion (film/glow.cpp). A film with a Glow takes its spread from here; goldStock(), as
// the old app develops it, from the red-biased 80 um Gaussian of gold::negative.
struct Glow {
    double thickness = 0;      // clear base, um
    double index = 1.48;       // its refractive index, cellulose triacetate
    double absorption = 0;     // density of one straight pass through it
    double plate = 0;          // reflectance of the camera's pressure plate behind it
    double narrow = 0;         // share of the light leaving the emulsion within a narrow cone; the rest is diffuse
    double again[3] = {};      // per layer's light: share the emulsion scatters back down for another round
    // The spread inside the emulsion itself, um: a Gaussian's sigma, and the reach of the long tail real emulsions
    // have, which takes contrast down by 1 / (1 + (2 pi tail f)^2) at f cycles per um.
    double scatter[3] = {}, tail[3] = {};
    double weight[bands][3] = {};  // sensitivity to the light on its first way back, scaled as Stock::weight
    // With an anti-halation layer, per layer's light (all 0 without one):
    double undercoat[3] = {};  // density of that layer, between emulsion and base, to one straight pass
    double above[3] = {};      // density from there up to the layer. `weight` has it for light coming straight up,
                               // the kernel what slanting light meets on top of that
    // Light that lamps cut off at white may bring in, mean over the picture: a camera would have closed down for more, so
    // a large white area is a sky and hardly brighter than it looks. Only the glow is then made of that light; the lamp's own
    // place on the film stays as the photo has it. 0: every lamp is taken for what lamp() says, there as well.
    double lampLight = 0;
};

struct Coat {  // one coating of a layer (CrystalPart), fastest first
    float fraction, diameter, spread, limit;
    int slowest, fastest;  // first and last sensitivity class it may hold; class 0 needs the least light
};

struct Stock {
    uint32_t id = 0;            // hashed with the seed: another film draws other crystals
    double reference = 0;       // log exposure of the 18% grey patch
    float unit = 0;             // 10^reference / .18
    double white = 6500;        // K, the light it is balanced for (weight is scaled to it),
    double unknown = 6500;      // and the light taken for a photo that doesn't say (RenderOptions::kelvin 0)
    Vec3 base{}, dmax{};        // unexposed Status M density; dye density with everything developed
    float rate[classes] = {};   // sensitivity classes: hits per unit relative exposure,
    float mass[classes][3] = {};  // and dye density of each when fully developed
    // Per 10 nm: spectrum of an RGB primary, layer sensitivity to energy (a white of the film's balance exposes
    // to 1), dye density of one unit of each dye, scanner band behind the mask.
    double basis[bands][3] = {}, weight[bands][3] = {};
    float dyes[bands][3] = {}, scanner[bands][3] = {};
    Vec3 mid{};                 // scanner density of grey,
    double inverse[3][3] = {};  // and scanner density -> log exposure around it
    Vec3 black{};               // light that clear film would print as, taken off; 0: nothing is
    Coat coats[3][3] = {};      // crystals, tools/crystal_fit
    Glow glow;                  // none when its thickness is 0
};
const Stock& goldStock();
const Stock& stillStock();   // goldStock() with an anti-halation layer instead of the Gaussian: Latent's Gold (docs/gold.md)
const Stock& silverStock();  // film/silver.cpp
// Fills in basis; and, for a film with everything else set, mid and inverse: the slope of its curves is taken from
// 10^-reach to 10^reach times grey.
void primaries(Stock& s);
void balance(Stock& s, double reach);

std::array<double, bands> illuminant(double kelvin);  // relative blackbody power, mean 1
// Linear RGB -> layer exposure (before unit) under light of this colour temperature, which the picture no longer
// shows: its white is a white surface in that light. A white comes out grey at the film's own balance.
Mat3 projection(double kelvin, const Stock& film = goldStock());
Vec3 exposeSpectrum(const double* radiance, double ev = 0);  // 31 nonnegative samples, Gold
double development(double timePct = 100, double tempC = 38);
struct PushPull { double density, speed, grain; };
PushPull pushPull(double stops);

void latent(const Vec3& h, Vec3& mean, Vec3* var = nullptr, const Stock& film = goldStock());  // expected dye density (and variance)
// The latent model's sensitivity classes: hits per unit relative exposure, and each class's dye
// density per layer when fully developed (latent mean = sum of mass x P(at least four hits)).
float classRate(int r);
float classMass(int r, int layer);
Vec3 scanDensity(const Vec3& density, const Stock& film = goldStock());
// positive() = paper(printLight()): the scene light the scanner reads back from the negative (.18 is grey), then
// the soft shoulder. Printing decisions (brighter, warmer) belong between the two, where highlights still exist.
Vec3 printLight(const Vec3& density, const Stock& film = goldStock());
Vec3 paper(const Vec3& light);
Vec3 positive(const Vec3& density, const Stock& film = goldStock());  // linear RGB with the soft shoulder
// positive()'s tables for GPU ports: dyes[bands][3], scanner[bands][3], mid[3], inverse[3][3].
std::vector<float> scanTables(const Stock& film = goldStock());
float encode(float v);
float decode(float v);

// scipy.ndimage.gaussian_filter along x and y of one channel of an interleaved image, mode 'reflect'.
void blur(std::vector<float>& data, int width, int height, int channels, int channel, double sigma);

// The light that comes back through the base of a film with a Glow, on a coarse grid over the whole picture. `rgb` is
// linear RGB, w x h; pixel (0, 0) lies at (x, y) of the frame.
struct Veil {
    int width = 0, height = 0, step = 1;  // cells, and pixels per cell
    int cx = 0, cy = 0;                   // first cell, counted from the frame's corner
    std::vector<float> light;             // relative exposure of the three layers, before unit and EV
    float top = 0;                        // where lamps were cut off, for lamp(). 0: nowhere
};
// `white`: what a lamp that the photo cut off reads. 0: not known, then the brightest pixel is one if it reaches 1.
Veil veil(const float* rgb, int w, int h, const Stock& film, double kelvin, double pitch, int x = 0, int y = 0, double white = 0);
// Layer exposure of any window of that picture, in place. `strength` 1 moves the light that goes through the emulsion
// to where it comes back, 0 lets it fall where it was: the sum over the picture is the same. Within scatterReach()
// pixels of a window's edge the emulsion's own small blur lacks its neighbours.
void exposeGlowing(std::vector<float>& rgb, int w, int h, const Stock& film, double kelvin, float scale, double strength,
                   double pitch, const Veil& back, int x = 0, int y = 0);
int scatterReach(const Stock& film, double pitch);
// How many times brighter than its pixel a clipped lamp is taken to be, in a picture whose lamps are cut off at `top`.
float lamp(const float* rgb, float top);
// One round through the base: share of the light leaving the emulsion that comes back to a layer per um^2 at r um, and in all.
double glowKernel(const Glow& g, double r, int layer = 0);
double returned(const Glow& g, int layer = 0);
// Reach of one round as veil() draws it, um. 1% of the light goes farther; it is given to the rest.
constexpr double glowReach = 1500;
// So few pixels one thread lights alone, in 10 ms at most: sixteen often wait 40 ms for one of them that another program
// has pushed off its core.
constexpr size_t few = 1 << 16;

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
    const Stock* film = &goldStock();
    double ev = 0, mix = 1, grain = 0, halo = 0, gate = 36, kelvin = 6500;  // kelvin 0: Stock::unknown
    double white = 0;  // veil()
    double time = 100, temp = 38, size = 4, push = 0;
    bool discrete = false;
    bool crystalGrain = false;
    const CrystalWatch* everyCrystal = nullptr;  // with crystalGrain: FrameInfo::crystals
    CrystalDevice device = CrystalDevice::Auto;  // everyCrystal only
    int frame = 0;  // crystal keys keep seed and exposure index separate
    uint32_t seed = 0;
    int fullWidth = 0, fullHeight = 0, x = 0, y = 0;  // region placement for pitch and noise
};
Image negative(Image linear, const RenderOptions& o);     // dye density above base, before any scan; ignores mix
Image render(const Image& srgb, const RenderOptions& o);  // 1.0 gold_physics.render: negative(), positive(), mix

// A spot of negative(linear, o) with o.everyCrystal: width x height points of `px` um (at most a pixel of the photo)
// around (x, y), 0..1 of the picture. The same crystals, and the same density when averaged as light over a pixel.
// Points lie on whole multiples of px, so views that overlap agree. Off the picture the film is clear (0).
// `back`: veil() of the picture for a film with a Glow, if the caller kept it from the last view; it takes a while.
Image closer(const Image& linear, const RenderOptions& o, double x, double y, double px, int width, int height, const Veil* back = nullptr,
             const std::function<void()>& between = {});  // between: as drawCrystals()
Veil closerVeil(const Image& linear, const RenderOptions& o);  // empty for the other films
// The crystals of that negative themselves (crystal.h), those centred in width x height um around (x, y) um from the
// picture's corner: of each layer the uppermost `slice` um. Its pixels are gate * 1000 / long side um wide.
std::vector<Crystal> crystals(const Image& linear, const RenderOptions& o, double x, double y, double width, double height, double slice,
                              const Veil* back = nullptr);

}  // namespace gold

// 1.0 engine.render's Renderer 1 path. Disabled (returns the input) unless "Renderer" == 1.
class GoldStage : public Stage {
public:
    std::string name() const override { return "gold"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};
