#pragma once
// Crystal engine: a per-crystal simulation of the emulsion, reusing the gold model's spectral
// exposure and scanner. Crystals are never stored: each 1 um^3 cell of a layer regenerates its
// crystals from a counter-based hash of (stock, seed, frame, layer, cell), so any region of the
// frame is reproducible and tiles agree. CPU reference; see docs/crystal.md. Status: Experimental.
#include <cstdint>
#include <functional>
#include <vector>
#include "film/gold.h"
#include "image.h"

// One coating of a layer. Colour negative layers are coated two or three times: large, fast crystals on top
// and finer, slower ones below, each with only so many couplers, so a fast coating runs out of them in the
// highlights and its grain disappears into an even density.
struct CrystalPart {
    float bottom = 0, top = 1;   // um; whole micrometres, inside the layer
    float fraction = .15f, diameter = .7f, spread = .25f;  // as CrystalLayer
    float limit = 1;             // dye density when every coupler is used, > 0
    int slowest = 0, fastest = 15;  // gold sensitivity classes it may hold
    // Set by calibrate(): as CrystalLayer, and the share of its crystals in each class.
    double photons = 0, yield = 0, share[16] = {};
};

// One sensitised layer. Depths are heights above the film base in um (light arrives from the top).
struct CrystalLayer {
    int dye = 0;               // gold layer index: 0 red-sensitive/cyan, 1 green/magenta, 2 blue/yellow (also its sensitivity classes)
    float bottom = 0, top = 3; // um; whole micrometres (cells are 1 um^3)
    float fraction = .15f;     // silver halide volume fraction
    float diameter = .7f;      // median equivalent circular diameter, um (lognormal, clamped .2-2)
    float spread = .45f;       // lognormal sigma of the diameter
    float tabular = .3f;       // share of tabular crystals; the rest are cubic
    float aspect = 6;          // tabular diameter / thickness
    float qe = .2f;            // mean quantum efficiency (absorbed photons that form latent silver)
    // Calibration targets: dye density at the grey exposure, its rise from 10^-.5 to 10^.5 times grey,
    // and the density with every crystal developed.
    float grey = .9f, gamma = .6f, dmax = 2.2f;
    // Coatings, fastest first. Empty: the layer is one coating of the values above, with couplers to spare.
    // Otherwise fraction, diameter and spread above are not used, and calibrate() fits the coatings together
    // to gold's curve for `dye` instead of to grey, gamma and dmax.
    std::vector<CrystalPart> parts;
    float base = .2f;          // diffuse density of the unexposed base under this layer's dye
    // Set by calibrate(): the exponent applied to the gold latent model's sensitivity-class rates (the
    // spread of the fast/medium/slow blend; it sets the latitude, 1 is gold's own), photons per um^2 at
    // relative exposure 1, and dye density per um^3 of developed silver per um^2.
    double sensitivity = 0, photons = 0, yield = 0;
    // Set by calibrate(): the full-frame statistical grain record at nominal development, at log10
    // exposure grainLogH0 + i * grainStep. `mean`: expected dye density (fog included). `power`: noise
    // power at zero frequency, density^2 um^2 (48 um RMS granularity x 1000 = 1000 sqrt(power / (pi 24^2))).
    // Density as a wide aperture reads it: from the light that gets through (coatings only).
    // `sigma`: um, the Gaussian whose spectrum best fits the dye clouds' noise power spectrum.
    std::vector<float> mean, power, sigma;
};
constexpr double grainLogH0 = -6, grainStep = .05;
constexpr int grainCount = 181;

struct CrystalStock {
    uint32_t id = 1;                 // hashed with the seed: different stocks draw different crystals
    const gold::Stock* film = &gold::goldStock();  // curves, spectra and glow the crystals are fitted to
    std::vector<CrystalLayer> layers;
    bool mono = false;               // one panchromatic silver layer, scanned as neutral density
    float fog = .003f;               // chance an unexposed crystal develops at nominal development
    // Dye cloud sigma per um of crystal diameter: at zero development, and added at nominal. The grain's noise then
    // falls with spatial frequency as real film's does (docs/crystal.md, "Dye cloud size").
    float cloud = .85f, growth = 1.45f;
};

CrystalStock colourStock(const gold::Stock& film = gold::goldStock());  // the film's three layers, calibrated to its curves
constexpr float colourDepth = 11;  // um from its base to its surface: layers of 3 um, 1 um apart
CrystalStock monoStock();    // one 5 um panchromatic layer
// Fits sensitivity, photons and yield of every layer to its grey, gamma and dmax targets. Call after editing a layer.
void calibrate(CrystalStock& stock);
// Scales every crystal diameter and calibrates again.
void scaleCrystals(CrystalStock& stock, double factor);

struct CrystalSettings {
    double ev = 0, kelvin = 6500, time = 100, temp = 38, push = 0, halo = 0;
    double gate = 36;  // image width (long side) on film, mm
};

// Region of the full image in image pixels. The input covers the region plus margin on every side;
// output pixels are image pixels divided by scale (the microscope zoom).
struct CrystalRegion {
    int x = 0, y = 0, width = 0, height = 0;
    int margin = 0, scale = 1;
};

struct Crystal {
    float x, y, z;               // centre, um from the full image's top-left corner and the base
    float diameter, thickness;   // equivalent circular diameter and thickness, um
    float photons;               // expected absorbed photons
    uint16_t hits;               // sampled absorbed photons
    uint8_t layer, tabular, latent, developed;
};

// Optional inspection buffers filled by renderRegion.
struct CrystalInspect {
    float box[6] = {};             // x0, y0, z0, x1, y1, z1 in um: crystals centred inside are listed
    size_t limit = 100000;         // list at most this many; `total` counts them all
    std::vector<Crystal> crystals;
    size_t total = 0;
    std::vector<float> density;    // layers x outHeight x outWidth dye density above base (fog included)
    std::vector<uint8_t> developed;  // outHeight x outWidth, bit L set when a developed crystal of layer L is centred there
    std::vector<uint64_t> counts;    // per layer: crystals, latent, developed, centred in the output
};

// CrystalDevice (gold.h): crystals in the inspection box are listed on the CPU either way (only the cells inside
// the box are revisited).

// Margin (image pixels) a region needs so that its pixels equal the full-frame render.
int crystalMargin(const CrystalStock& stock, const CrystalSettings& s, int fullWidth, int fullHeight);

// sRGB of region r at width*scale x height*scale. `linear` is linear RGB of the region plus margin,
// (width + 2 margin) x (height + 2 margin).
Image renderRegion(const CrystalStock& stock, const CrystalSettings& s, uint32_t seed, int frame,
                   int fullWidth, int fullHeight, const CrystalRegion& r, const Image& linear,
                   CrystalInspect* inspect = nullptr, CrystalDevice device = CrystalDevice::Auto);

// Full-frame statistical model with the same exposure and scan: each layer's dye density is its expected
// density plus Gaussian noise with the layer's grain record (power, Gaussian spectrum of `sigma`), drawn
// per output pixel from a position hash, so regions agree. Same region convention as renderRegion;
// `density` (optional) receives layers x outHeight x outWidth dye density.
Image renderStatistical(const CrystalStock& stock, const CrystalSettings& s, uint32_t seed, int frame,
                        int fullWidth, int fullHeight, const CrystalRegion& r, const Image& linear,
                        std::vector<float>* density = nullptr);
// The grain record of one layer at settings s (calibrate() stores it for nominal development), as read
// through pixels of `pixel` um: a pixel wider than a dye cloud averages the light around and through it.
constexpr double widePixel = 1e9;
void grainRecord(const CrystalStock& stock, int layer, const CrystalSettings& s, std::vector<float>& mean,
                 std::vector<float>& power, std::vector<float>& sigma, double pixel = widePixel);

// Production path for photos. Exposure is interleaved layer H after EV, projection and backing
// reflection. Write signed developed-density fluctuations (no mean or scanner pass).
void addCrystalNoise(Image& noise, const std::vector<float>& exposure, const CrystalSettings& settings,
                     uint32_t seed, int frame, int x, int y, double pitch, double amount,
                     const gold::Stock& film = gold::goldStock());
// The same fluctuations from the crystals themselves: every crystal of the area is developed, as
// renderRegion does, and the density expected at the pixel's exposure is taken off. Light falls evenly over
// each pixel. Runs in tiles on `device`, from the middle outwards; any x, y and size agree on shared pixels (but for a
// border of a few um at the image's own edge). `watch` gets every finished tile, and may throw to stop. Returns the
// number of crystals.
uint64_t addEveryCrystal(Image& noise, const std::vector<float>& exposure, const CrystalSettings& settings,
                         uint32_t seed, int frame, int x, int y, double pitch, double amount,
                         const CrystalWatch& watch = {}, CrystalDevice device = CrystalDevice::Auto,
                         const gold::Stock& film = gold::goldStock());
// The statistical noise for gold.comp: appends power[grainCount], sigma[grainCount] per dye, sets each dye's
// noise key and the largest cloud sigma (um).
void crystalNoiseTables(const CrystalSettings& s, uint32_t seed, int frame, double pitch, std::vector<float>& tables,
                        uint64_t keys[3], double& largest);

// Datasheet-style measurements on a uniformly exposed patch of one layer.
// Expected (not sampled) dye density at relative exposure h through a wide aperture.
double expectedDensity(const CrystalStock& stock, int layer, double h, const CrystalSettings& s = {});
// Share of the contrast of a fine pattern, `frequency` cycles/mm, that the dye clouds keep around relative exposure h.
double cloudResponse(const CrystalStock& stock, int layer, double h, double frequency);
// Simulated dye density map of a side x side um patch at relative exposure h, `pixel` um per sample.
std::vector<float> densityPatch(const CrystalStock& stock, int layer, double h, uint32_t seed, double side,
                                double pixel, const CrystalSettings& s = {});
// Mean diffuse density (base + dye) of a simulated patch at each log10 exposure.
std::vector<double> densityCurve(const CrystalStock& stock, int layer, const std::vector<double>& logH,
                                 uint32_t seed, const CrystalSettings& s = {});
struct Granularity { double rms, density, h; };
// RMS granularity x 1000 through a 48 um circular aperture at a diffuse density `net` above base + fog.
Granularity granularity(const CrystalStock& stock, int layer, uint32_t seed, const CrystalSettings& s = {}, double net = 1);
// Radially averaged noise power spectrum of an n x n density map (n a power of two is not required):
// pairs of (cycles/mm, power in density^2 um^2), from the mean-removed map.
std::vector<std::pair<double, double>> noisePower(const std::vector<float>& map, int n, double pixel);

// A spot of a photo whose every crystal was developed (addEveryCrystal), for looking closer (gold::closer).
struct CrystalSpot {
    int x = 0, y = 0, width = 0, height = 0;  // pixels of the photo `exposure` and `curve` cover, interleaved
    const float* exposure = nullptr;          // layer H, as addEveryCrystal takes it
    const float* curve = nullptr;             // the dye density the photo has there before its grain
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;       // of those, the pixels the view touches. The others only border them.
    double pitch = 0;                         // um per pixel of the photo
    long gx = 0, gy = 0;                      // the view's first point on the film, in points of `px` um
    double px = 0;                            // um per point, at most `pitch`
};
// Pixels of the photo around the view whose crystals reach into it.
int crystalBorder(const CrystalSettings& s, double pitch, const gold::Stock& film = gold::goldStock());
// Fills `view` with the dye density of those same crystals at px um. The photo's pixels hold a little more or less dye
// than the crystals drawn finely (the film's own curve, and the shortcut for light between clouds), so the dye in each
// is scaled until the light through it is the photo's. Points outside x0..x1, y0..y1 stay 0. `between` is called
// before every tile, at most .05 s apart on a graphics card; throwing from it gives up.
void drawCrystals(Image& view, const CrystalSpot& spot, const CrystalSettings& s, uint32_t seed, int frame,
                  CrystalDevice device = CrystalDevice::Auto, const gold::Stock& film = gold::goldStock(),
                  const std::function<void()>& between = {});
// Those same crystals one by one, on the CPU: the ones centred within x0..x1, y0..y1 um of the photo's corner, of each
// layer the uppermost `slice` um. The spot's pixels are the ones that touch them; of the rest it needs only `pitch`.
std::vector<Crystal> listCrystals(const CrystalSpot& spot, double x0, double y0, double x1, double y1, double slice, const CrystalSettings& s,
                                  uint32_t seed, int frame, const gold::Stock& film = gold::goldStock());
