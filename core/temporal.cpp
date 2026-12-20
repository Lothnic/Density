// 1.0 temporal.py and the dust/scratch/weave lines of engine.render.
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include "frames.h"
#include "gpu.h"
#ifdef WITH_VULKAN
#include "texture_comp.h"
#endif

namespace {
uint64_t mix(uint64_t z) {  // splitmix64 finaliser
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}
const int64_t FLICKER = 7101, WEAVE_X = 7102, WEAVE_Y = 7103, DUST = 7104, SCRATCH = 7105;
int64_t floorDiv(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }
}  // namespace

namespace rnd {
uint64_t key(std::initializer_list<int64_t> parts) {
    uint64_t h = 0x6a09e667f3bcc909ull;
    for (int64_t p : parts) h = mix(h ^ (uint64_t(p) + 0x9e3779b97f4a7c15ull));
    return h;
}
double uniform(uint64_t k, int64_t i) { return double(mix(k + 0x9e3779b97f4a7c15ull * uint64_t(i + 1)) >> 11) * 0x1p-53; }
double normal(uint64_t k, int64_t i) {
    double u = 1.0 - uniform(k, 2 * i), v = uniform(k, 2 * i + 1);
    return std::sqrt(-2.0 * std::log(u)) * std::cos(2 * M_PI * v);
}
}  // namespace rnd

namespace temporal {

int64_t exposure(int64_t frame, int64_t fpsNum, int64_t fpsDen, const Settings& s) {
    int64_t film = s.integer("Film fps");
    if (!film || !fpsNum) return frame;
    return floorDiv(frame * film * fpsDen, fpsNum);
}

double smooth(int64_t seed, int64_t tag, double e, double period) {
    double t = e / period, i = std::floor(t), f = t - i;
    f = f * f * (3 - 2 * f);
    double a = rnd::normal(rnd::key({seed, tag, int64_t(i)})), b = rnd::normal(rnd::key({seed, tag, int64_t(i) + 1}));
    return a + (b - a) * f;
}

double flicker(const Settings& s, int64_t e) { return smooth(s.integer("Seed"), FLICKER, double(e), 3); }

void weave(const Settings& s, int64_t e, double m, double& a, double& b) {
    int64_t seed = s.integer("Seed");
    a = m * (1 + std::clamp(smooth(seed, WEAVE_X, double(e), 7), -1.0, 1.0));
    b = m * (1 + .4 * std::clamp(smooth(seed, WEAVE_Y, double(e), 11), -1.0, 1.0));
}

// engine.render's gate transform: t maps output pixels to input (Pillow AFFINE), t[1] = t[3] = 0.
void gateTransform(const Settings& s, int frame, double a, double b, int w, int h, double* t) {
    double m = s.number("Weave") * .00008, z = s.number("Breathing") * .00016 * (1 + std::sin(frame * .095));
    double j = s.number("Jitter") * .00008;
    const double u[6] = {1 - 2 * m - 2 * z, 0, (a + z) * w, 0, 1 - 2 * m - 2 * j - 2 * z,
                         (b + z + j * (1 + std::sin(frame * 1.72))) * h};
    std::copy(u, u + 6, t);
}

Plane weaveImage(const Plane& in, const Settings& s, int frame, double a, double b) {
    double t[6];
    gateTransform(s, frame, a, b, in.w, in.h, t);
    return pil::affine(in, t);
}

}  // namespace temporal

namespace {
// DustStage's specks in drawing order: ellipse box (a, b)..(a+rad, b+rad) and grey level.
struct Speck { int a, b, rad; uint8_t c; };
std::vector<Speck> specks(const Settings& s, const FrameInfo& f, int w, int h) {
    int n = int(s.number("Dust") * .7);
    bool film = s.number("Film fps") != 0;
    int64_t seed = s.integer("Seed"), life = std::max(1, s.integer("Dust life")), e = f.frame;
    std::vector<Speck> out;
    for (int i = 0; i < n; ++i) {
        // Film fps: each speck lives Dust life exposures, births staggered. Otherwise per-frame specks.
        uint64_t k = film ? rnd::key({seed, DUST, i, floorDiv(e + floorDiv(i * life, n), life)})
                          : rnd::key({int64_t(f.seed) + f.frame, DUST, i});
        int a = int(rnd::uniform(k, 0) * w), b = int(rnd::uniform(k, 1) * h);
        int rad = std::max(1, int((.0003 + .0014 * rnd::uniform(k, 2)) * std::max(w, h)));
        out.push_back({a, b, rad, uint8_t(rnd::uniform(k, 3) < .5 ? 33 : 223)});
    }
    return out;
}

// ScratchStage's scratches in drawing order: first column, alpha, target level; `width` columns each.
std::vector<float> scratches(const Settings& s, const FrameInfo& f, int w, int& width) {
    double k = s.number("Scratches") / 100;
    width = std::max(1, int(std::nearbyint(w / 1500.0)));
    int64_t seed = s.integer("Seed"), e = f.frame;
    double drift = s.number("Scratch drift") / 100;
    std::vector<float> out;
    int count = 1 + int(std::nearbyint(4 * k));
    for (int i = 0; i < count; ++i) {
        uint64_t r = rnd::key({seed, SCRATCH, i}), fr = rnd::key({seed, SCRATCH, i, e});
        double u = .05 + .9 * rnd::uniform(r, 0);
        bool bright = rnd::uniform(r, 1) < .75;
        if (rnd::uniform(fr, 0) < .15) continue;  // a scratch breaks up on some exposures
        u += drift * .12 * temporal::smooth(seed, SCRATCH + 1 + i, double(e), 24);
        int c = std::min(w - width, std::max(0, int(std::nearbyint(u * w))));
        out.insert(out.end(), {float(c), float(k * (.35 + .3 * rnd::uniform(fr, 1))), bright ? 235.f : 25.f});
    }
    return out;
}

// WeaveStage's offsets a, b for this exposure.
void offsets(const Settings& s, const FrameInfo& f, double& a, double& b) {
    double m = s.number("Weave") * .00008;
    if (s.number("Film fps")) temporal::weave(s, f.frame, m, a, b);
    else {
        uint64_t k = rnd::key({int64_t(f.seed) + f.frame, WEAVE_X});
        a = 2 * m * rnd::uniform(k, 0), b = 2 * m * rnd::uniform(k, 1);
    }
}
bool weaves(const Settings& s, int w, int h) {
    return (s.number("Weave") || s.number("Jitter") || s.number("Breathing")) && std::min(w, h) > 4;
}

struct TexturePush { int mode, w, h, n, width; };
void texturePass(GpuFrame& g, TexturePush q, std::vector<float> tables = {}, bool swap = false) {
#ifdef WITH_VULKAN
    bool scatter = q.mode == 1;
    uint32_t gx = scatter ? uint32_t(q.n + 255) / 256 : uint32_t(q.w + 15) / 16, gy = scatter ? 1 : uint32_t(q.h + 15) / 16;
    g.pass(texture_comp, sizeof texture_comp, q, gx, gy, std::move(tables), swap);
#endif
}
}  // namespace

// texture.comp: the 8-bit quantising, speck pixels and per-column/row resample terms come from the
// host; the per-pixel work runs on the device. Speck shapes are drawn on the host with pil::ellipse.
bool DustStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const {
    int w = g.width(), h = g.height();
    std::vector<Speck> list = specks(s, f, w, h);
    if (list.empty()) return true;
    std::unordered_map<int64_t, uint8_t> px;  // later specks paint over earlier ones, as on the CPU
    std::vector<int64_t> order;
    const uint8_t one[1] = {1};
    for (const Speck& k : list) {
        Plane m(k.rad + 1, k.rad + 1, 1);
        pil::ellipse(m, 0, 0, k.rad, k.rad, one);
        for (int y = 0; y < m.h; ++y)
            for (int x = 0; x < m.w; ++x) {
                int X = k.a + x, Y = k.b + y;
                if (!*m.at(x, y) || X >= w || Y >= h) continue;
                int64_t i = int64_t(Y) * w + X;
                if (px.insert_or_assign(i, k.c).second) order.push_back(i);
            }
    }
    std::vector<float> t;
    for (int64_t i : order) t.insert(t.end(), {float(i % w), float(i / w), float(px[i])});
    texturePass(g, {0, w, h, 0, 0});
    texturePass(g, {1, w, h, int(order.size()), 0}, std::move(t));  // order is not moved
    return true;
}

bool ScratchStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const {
    if (!s.number("Scratches")) return true;
    int width;
    std::vector<float> t = scratches(s, f, g.width(), width);
    int n = int(t.size() / 3);  // before the move: argument order is unspecified
    texturePass(g, {2, g.width(), g.height(), n, width}, std::move(t));
    return true;
}

bool WeaveStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const {
    int w = g.width(), h = g.height();
    if (!weaves(s, w, h)) return true;
    double a, b, m[6];
    offsets(s, f, a, b);
    temporal::gateTransform(s, f.frame, a, b, w, h, m);
    // pil::affine's coordinates, separable because m[1] = m[3] = 0: cell, fraction as float hi + lo, inside.
    std::vector<float> t;
    auto axis = [&](int n, double scale, double off) {
        for (int i = 0; i < n; ++i) {
            double v = scale * (i + 0.5) + off;
            bool inside = !(v < 0.0 || v >= n);
            v -= 0.5;
            double c = std::floor(v), d = v - c;
            t.insert(t.end(), {float(c), float(d), float(d - double(float(d))), float(inside)});
        }
    };
    axis(w, m[0], m[2]);
    axis(h, m[4], m[5]);
    texturePass(g, {3, w, h, 0, 0}, std::move(t), true);
    return true;
}

Image DustStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    if (!int(s.number("Dust") * .7)) return in;
    Plane p = pil::fromImage(in);
    for (const Speck& k : specks(s, f, p.w, p.h)) {
        uint8_t ink[3] = {k.c, k.c, k.c};
        pil::ellipse(p, k.a, k.b, k.a + k.rad, k.b + k.rad, ink);
    }
    return pil::toImage(p);
}

Image ScratchStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    if (!s.number("Scratches")) return in;
    Plane p = pil::fromImage(in);
    int w = p.w, width;
    std::vector<float> x(p.v.begin(), p.v.end()), list = scratches(s, f, w, width);
    for (size_t i = 0; i < list.size(); i += 3) {
        int c = int(list[i]);
        float alpha = list[i + 1], target = list[i + 2];
        for (int y = 0; y < p.h; ++y)
            for (int xx = c; xx < c + width; ++xx)
                for (int ch = 0; ch < 3; ++ch) {
                    float& v = x[(size_t(y) * w + xx) * 3 + ch];
                    v += (target - v) * alpha;
                }
    }
    for (size_t i = 0; i < x.size(); ++i) p.v[i] = uint8_t(std::clamp(x[i] + .5f, 0.f, 255.f));
    return pil::toImage(p);
}

Image WeaveStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    if (!weaves(s, in.width, in.height)) return in;
    double a, b;
    offsets(s, f, a, b);
    return pil::toImage(temporal::weaveImage(pil::fromImage(in), s, f.frame, a, b));
}
