// Crystal generation, latent image, development and dye splat of emulsion cells. Shared verbatim
// by the CPU path (included in struct Kernel in crystal.cpp) and crystal.comp, so both draw the
// same crystals. Geometry is rounded to binary32 on both paths. Probability calculations use
// double precision with shared exp/log/cos, so both sides take the same decisions up to rounding.
// The includer defines:
//   D(x)       double literal (glslang keeps an unsuffixed literal's full precision as a double;
//              the GLSL suffix LF is not C++), FREXP(x, e), BITS(u) (the double with bits u),
//   HIT_CAP    largest hit count worth counting, uint64_t seedKey,
//   double param(int), float plane(int),
//   void deposit(int layer, int i, int j, double density)  (pixel relative to the output grid),
//   void tally(int layer, int i, int j, float x, float y, float z, float diameter, float thickness,
//              double photons, int hits, bool tabular, bool latent, bool developed)  ((i, j): centre pixel).

// param() layout: header, then 64 per coating (CrystalPart) from C_L(coating); `L` below is a coating.
// deposit() and tally() get the coating too; L_OWNER is the public layer it belongs to.
#define C_IPX 0       // output pixels per um
#define C_PX 1        // um per output pixel
#define C_GX 2        // output grid origin, output pixels
#define C_GY 3
#define C_OW 4
#define C_OH 5
#define C_LEFT 6      // um of the exposure buffer's top-left corner
#define C_TOP 7
#define C_IPITCH 8    // exposure pixels per um
#define C_BW 9        // exposure buffer size; 0 = constant exposure C_CONSTANT
#define C_BH 10
#define C_CONSTANT 11
#define C_DEV 12
#define C_PDEV 13
#define C_FOG 14
#define C_SIGMA 15    // dye cloud sigma per um of diameter
#define C_CX 16       // first cell and cell counts visited
#define C_CY 17
#define C_NX 18
#define C_NY 19
#define C_LAYERS 20
#define C_STEP 21     // 1: exposure constant over each exposure pixel (photos), 0: bilinear between centres
#define C_LAYER 32
#define L_DIAMETER 0
#define L_SPREAD 1
#define L_TABULAR 2
#define L_ASPECT 3
#define L_PHOTONS 5
#define L_QE 6
#define L_COUNT 7     // mean crystals per cell
#define L_YIELD 8
#define L_BOTTOM 9
#define L_TOP 10
#define L_PLANE 11    // offset of the layer's exposure plane
#define L_DYE 12
#define L_OWNER 13
#define L_LIMIT 14    // dye density when every coupler is used, 0: no limit
#define L_SHADE 15    // ln 10 x density at the centre of a cloud, as far as it varies inside a pixel
#define L_CLASS 32    // 16 entries: relative sensitivity of gold latent class r (gold rate ratio ^ exponent)
#define L_CLASS_CDF 48  // 16 entries: cumulative class probability, proportional to the class's gold dye mass
#define C_L(L) (C_LAYER + 64 * (L))
#define C_SIZE(layers) C_L(layers)

#define K64(hi, lo) ((uint64_t(hi) << 32) | uint64_t(lo))  // glslang rejects 64-bit hex literals here

uint64_t mix64(uint64_t z) {  // splitmix64
    z += K64(0x9e3779b9u, 0x7f4a7c15u);
    z = (z ^ (z >> 30)) * K64(0xbf58476du, 0x1ce4e5b9u);
    z = (z ^ (z >> 27)) * K64(0x94d049bbu, 0x133111ebu);
    return z ^ (z >> 31);
}
uint64_t key(uint64_t a, uint64_t b) { return mix64(a ^ mix64(b)); }
double uni(uint64_t k, uint64_t counter) {  // open interval (0, 1): 52 random bits as a double in [1, 2)
    return BITS(key(k, counter) >> 12 | K64(0x3ff00000u, 0u)) - D(.99999999999999988898);  // 1 - 2^-53
}

double dexp(double x) {
    x = clamp(x, D(-745.), D(709.));
    double n = floor(x * D(1.4426950408889634074) + D(.5));
    double r = (x - n * D(0.693145751953125)) - n * D(1.42860682030941723212e-6);  // Cody-Waite ln 2
    double s = D(1.0) + r * (D(1.0) + r * (D(0.5) + r * (D(0.16666666666666666) + r * (D(0.041666666666666664) + r * (D(0.008333333333333333) + r * (D(0.001388888888888889) + r * (D(0.0001984126984126984) + r * (D(2.48015873015873e-05) + r * (D(2.7557319223985893e-06) + r * (D(2.755731922398589e-07) + r * (D(2.505210838544172e-08) + r * (D(2.08767569878681e-09) + r * (D(1.6059043836821613e-10))))))))))))));  // Taylor to r^13
    int n1 = int(n) / 2;  // two normal powers of two, so subnormal results round once, as ldexp
    return s * BITS(uint64_t(n1 + 1023) << 52) * BITS(uint64_t(int(n) - n1 + 1023) << 52);
}
double dlog(double x) {  // x > 0
    int e = 0;
    double m = FREXP(x, e);
    if (m < D(.70710678118654752440)) {
        m *= D(2.);
        e -= 1;
    }
    double s = (m - D(1.)) / (m + D(1.)), s2 = s * s;
    double sum = D(1.0) + s2 * (D(0.3333333333333333) + s2 * (D(0.2) + s2 * (D(0.14285714285714285) + s2 * (D(0.1111111111111111) + s2 * (D(0.09090909090909091) + s2 * (D(0.07692307692307693) + s2 * (D(0.06666666666666667) + s2 * (D(0.058823529411764705) + s2 * (D(0.05263157894736842) + s2 * (D(0.047619047619047616) + s2 * (D(0.043478260869565216) + s2 * (D(0.04)))))))))))));  // 2 atanh(s) / 2s to s^24
    return D(2.) * s * sum + double(e) * D(0.69314718055994530942);
}
double dcos2pi(double v) {  // cos(2 pi v)
    double q = floor(v * D(4.) + D(.5));
    double x = (v - q * D(.25)) * D(6.28318530717958647693);  // |x| <= pi / 4
    double x2 = x * x;
    double c = D(1.0) + x2 * (D(-0.5) + x2 * (D(0.041666666666666664) + x2 * (D(-0.001388888888888889) + x2 * (D(2.48015873015873e-05) + x2 * (D(-2.755731922398589e-07) + x2 * (D(2.08767569878681e-09) + x2 * (D(-1.1470745597729725e-11) + x2 * (D(4.779477332387385e-14) + x2 * (D(-1.5619206968586225e-16))))))))));
    double sn = x * (D(1.0) + x2 * (D(-0.16666666666666666) + x2 * (D(0.008333333333333333) + x2 * (D(-0.0001984126984126984) + x2 * (D(2.7557319223985893e-06) + x2 * (D(-2.505210838544172e-08) + x2 * (D(1.6059043836821613e-10) + x2 * (D(-7.647163731819816e-13) + x2 * (D(2.8114572543455206e-15) + x2 * (D(-8.22063524662433e-18)))))))))));
    int k = int(q - D(4.) * floor(q * D(.25)));
    return k == 0 ? c : k == 1 ? -sn : k == 2 ? -c : sn;
}
// Standard normal (Box-Muller), counters 2 counter and 2 counter + 1.
double gauss(uint64_t k, uint64_t counter) {
    double u = uni(k, uint64_t(2) * counter), v = uni(k, uint64_t(2) * counter + uint64_t(1));
    return sqrt(D(-2.) * dlog(u)) * dcos2pi(v);
}
// erf in float (dye weights only, not decisions): Chebyshev fit of erfc, relative error < 1.2e-7
// (Numerical Recipes erfcc), with the platform's float exp.
float erf1(float x) {
    float z = abs(x), t = 1.f / (1.f + .5f * z);
    float c = t * exp(-z * z - 1.26551223f + t * (1.00002368f + t * (.37409196f + t * (.09678418f +
              t * (-.18628806f + t * (.27886807f + t * (-1.13520398f + t * (1.48851587f +
              t * (-.82215223f + t * .17087277f)))))))));
    return x >= 0.f ? 1.f - c : c - 1.f;
}

// Dye that lies unevenly counts for less, twice over: where clouds meet they run short of couplers, and a pixel
// reads the light that gets through, most of it between the clouds. Both are averages of an exponential:
// a cloud reaching exponent q at its centre counts for integral(1 - exp(-q g)) / integral(q g) of its dye,
// g the unit Gaussian; that is Ein(q) / q. Clouds land independently, so the factors of all of them multiply. Fit in q / (q + 6), relative error 1.1e-5 to q = 40.
float counted(float q) {
    float u = min(q, 40.f) / (min(q, 40.f) + 6.f);
    return 1.f + u * (-1.50002764f + u * (.501049596f + u * (.234534212f + u * (.0257966752f + u * (-.65796167f +
           u * (1.22150784f + u * (-2.04824723f + u * (1.93880144f - u * .709040403f))))))));
}
// How much of a cloud's unevenness is between pixels, where the pixel's own density shows it, and not inside
// one: 1 when pixels are far smaller than the cloud (sigma um), 0 when far larger. Mean of the cloud's
// autocorrelation over a pixel, b = pixel / (2 sigma).
float resolved(float b) {
    float q = min(b * b, 1e12f);
    if (q < .25f) q = 1.f + q * (-.16666667f + q * (.033333333f - q * .0059523810f));
    else q = (1.77245385f * sqrt(q) * erf1(sqrt(q)) + exp(-q) - 1.f) / q;
    return q * q;
}
// The density a pixel reads from a coating with mean cloud density x. The clouds' unevenness is lost to the eye
// as the couplers run out, so the light's share follows what is left of the slope there.
float coating(float x, float limit, float shade) {
    if (limit <= 0.f) return x;
    float left = exp(-x / limit), made = limit * (1.f - left);
    return made * counted(shade * left * left * (x > .001f * limit ? x / made : 1.f));
}

// Inversion below 30, normal approximation above. Stops at `cap` (HIT_CAP is the host's cap for hits:
// the GPU only needs to know whether there are four).
int poisson(double lambda, uint64_t k, uint64_t counter, int cap) {
    if (lambda >= D(30.)) {  // clamp in double: an int conversion out of range is undefined (+inf input too)
        double l = min(lambda, D(1e15));
        return int(clamp(floor(l + sqrt(l) * gauss(k, counter + uint64_t(1)) + D(.5)), D(0.), double(cap)));
    }
    double u = uni(k, counter), p = dexp(-lambda), c = p;
    int n = 0;
    while (u > c && n < cap) {
        ++n;
        p *= lambda / double(n);
        c += p;
    }
    return n;
}

float geometry32(double x) {
#ifdef __cplusplus
    return float(x);
#else
    // Some Vulkan optimisers elide double -> float -> double and move crystals across
    // pixel or development thresholds. Round geometry (zero or normal binary32 range)
    // explicitly. Discard 52 - 23 bits, adding half a step minus one plus the retained
    // low bit for nearest, ties to even. Carry into the exponent is intentional.
    uint64_t bits = pack64(unpackDouble2x32(x));
    bits = (bits + uint64_t(0x0fffffffu) + ((bits >> 29) & uint64_t(1))) & ~uint64_t(0x1fffffffu);
    return float(BITS(bits));
#endif
}

struct Shape { float x, y, z, diameter, thickness, area, volume, sensitivity; bool tabular; };

// Geometry of a crystal of layer parameters at b, from its own key: independent of exposure and region.
Shape shape(int b, uint64_t ck, int cx, int cy, int cz) {
    Shape s;
    s.x = geometry32(double(cx) + uni(ck, uint64_t(0)));
    s.y = geometry32(double(cy) + uni(ck, uint64_t(1)));
    s.z = geometry32(double(cz) + uni(ck, uint64_t(2)));
    s.diameter = geometry32(clamp(param(b + L_DIAMETER) * dexp(param(b + L_SPREAD) * gauss(ck, uint64_t(2))), D(.2), D(2.)));
    s.tabular = uni(ck, uint64_t(6)) < param(b + L_TABULAR);
    s.area = geometry32(D(.78539816339744830962) * double(s.diameter) * double(s.diameter));  // projected area defines the ECD
    s.thickness = geometry32(s.tabular ? double(s.diameter) / param(b + L_ASPECT)
                                       : double(s.diameter) * D(.88622692545275801365));
    s.volume = geometry32(s.tabular ? double(s.area) * double(s.thickness)
                                    : double(s.thickness) * double(s.thickness) * double(s.thickness));
    double u = uni(ck, uint64_t(8));  // sensitivity class
    int cls = 15;
    for (int r = 0; r < 16; ++r)
        if (u < param(b + L_CLASS_CDF + r)) {
            cls = r;
            break;
        }
    s.sensitivity = geometry32(param(b + L_CLASS + cls));
    return s;
}

// Relative exposure of a layer at (x, y) um: bilinear between exposure pixel centres, or its pixel's own.
double exposure(int L, double x, double y) {
    int bw = int(param(C_BW)), bh = int(param(C_BH));
    if (bw == 0) return param(C_CONSTANT);
    if (param(C_STEP) != D(0.)) {
        int i = int(floor(x * param(C_IPITCH)) - floor(param(C_LEFT) * param(C_IPITCH) + D(.5)));
        int j = int(floor(y * param(C_IPITCH)) - floor(param(C_TOP) * param(C_IPITCH) + D(.5)));
        return double(plane(int(param(C_L(L) + L_PLANE)) + clamp(j, 0, bh - 1) * bw + clamp(i, 0, bw - 1)));
    }
    double fx = clamp((x - param(C_LEFT)) * param(C_IPITCH) - D(.5), D(0.), double(bw - 1));
    double fy = clamp((y - param(C_TOP)) * param(C_IPITCH) - D(.5), D(0.), double(bh - 1));
    int x0 = min(int(fx), max(bw - 2, 0)), y0 = min(int(fy), max(bh - 2, 0));
    int x1 = min(x0 + 1, bw - 1), y1 = min(y0 + 1, bh - 1);
    double ax = fx - double(x0), ay = fy - double(y0);
    int o = int(param(C_L(L) + L_PLANE));
    double a = double(plane(o + y0 * bw + x0)), b = double(plane(o + y0 * bw + x1));
    double c = double(plane(o + y1 * bw + x0)), d = double(plane(o + y1 * bw + x1));
    a += (b - a) * ax;
    c += (d - c) * ax;
    return a + (c - a) * ay;
}

uint64_t cellKey(int L, int cx, int cy, int cz) {
    return key(key(key(key(seedKey, uint64_t(L)), uint64_t(int64_t(cx))), uint64_t(int64_t(cy))), uint64_t(int64_t(cz)));
}

// Crystals in a cell: Poisson(L_COUNT). Counters far from the crystal indices keyed off ck0.
int population(int L, uint64_t ck0) {
    return poisson(param(C_L(L) + L_COUNT), ck0, K64(0xffffffffu, 0xfffffffdu), 1 << 20);
}

// Crystal k of cell (cx, cy, cz) um of coating L: latent image, development, dye splat.
void crystal(int L, int cx, int cy, int cz, uint64_t ck0, int k) {
    int b = C_L(L);
    double ipx = param(C_IPX), px = param(C_PX);
    int gx = int(param(C_GX)), gy = int(param(C_GY)), ow = int(param(C_OW)), oh = int(param(C_OH));
    uint64_t ck = key(ck0, uint64_t(k));
    Shape c = shape(b, ck, cx, cy, cz);
    // Latent image: Poisson absorbed photons, four or more hits.
    double lambda = exposure(L, double(c.x), double(c.y)) * param(b + L_PHOTONS) * param(b + L_QE) * double(c.area) *
                    double(c.sensitivity);
    int hits = poisson(lambda, ck, uint64_t(10), HIT_CAP);
    bool latent = hits >= 4;
    bool developed = uni(ck, uint64_t(14)) < (latent ? param(C_PDEV) : param(C_FOG));
    tally(L, int(floor(double(c.x) * ipx)) - gx, int(floor(double(c.y) * ipx)) - gy, c.x, c.y, c.z, c.diameter,
          c.thickness, lambda, hits, c.tabular, latent, developed);
    if (!developed) return;
    // Gaussian dye cloud; its integral through depth is a 2D Gaussian of the same mass, integrated
    // exactly over each pixel with erf. Truncated to the pixels within 3 sigma and renormalised over
    // them, so all of the mass lands (as calibrate() and the statistical splat assume).
    double sigma = param(C_SIGMA) * double(c.diameter), inv = D(1.) / (sigma * D(1.4142135623730950488));
    int ux0 = int(floor((double(c.x) - D(3.) * sigma) * ipx)), ux1 = int(floor((double(c.x) + D(3.) * sigma) * ipx));
    int uy0 = int(floor((double(c.y) - D(3.) * sigma) * ipx)), uy1 = int(floor((double(c.y) + D(3.) * sigma) * ipx));
    double kept = double(.5f * (erf1(float((double(ux1 + 1) * px - double(c.x)) * inv)) - erf1(float((double(ux0) * px - double(c.x)) * inv)))) *
                  double(.5f * (erf1(float((double(uy1 + 1) * px - double(c.y)) * inv)) - erf1(float((double(uy0) * px - double(c.y)) * inv))));
    double m = param(b + L_YIELD) * double(c.volume) * param(C_DEV) * ipx * ipx / kept;
    if (param(b + L_LIMIT) > D(0.)) {
        float s = float(sigma * ipx);
        m *= double(counted(float(m * kept / param(b + L_LIMIT)) / (6.28318531f * s * s) * (1.f - resolved(.5f / s))));
    }
    int ax = max(ux0, gx), bx = min(ux1, gx + ow - 1), ay = max(uy0, gy), by = min(uy1, gy + oh - 1);
    // Pixel weights are differences of erf at pixel edges. ponytail: x weights in chunks of 16,
    // y weights recomputed per chunk; spans are a few pixels.
    float wx[16];
    for (int i0 = ax; i0 <= bx; i0 += 16) {
        int i1 = min(i0 + 15, bx);
        float e0 = erf1(float((double(i0) * px - double(c.x)) * inv));
        for (int i = i0; i <= i1; ++i) {
            float e1 = erf1(float((double(i + 1) * px - double(c.x)) * inv));
            wx[i - i0] = .5f * (e1 - e0);
            e0 = e1;
        }
        e0 = erf1(float((double(ay) * px - double(c.y)) * inv));
        for (int j = ay; j <= by; ++j) {
            float e1 = erf1(float((double(j + 1) * px - double(c.y)) * inv));
            double wy = double(.5f * (e1 - e0));
            e0 = e1;
            for (int i = i0; i <= i1; ++i) deposit(L, i - gx, j - gy, m * double(wx[i - i0]) * wy);
        }
    }
}
