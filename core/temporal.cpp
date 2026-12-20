// 1.0 temporal.py and the dust/scratch/weave lines of engine.render.
#include <algorithm>
#include <cmath>
#include "frames.h"
#include "gpu.h"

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

Plane weaveImage(const Plane& in, const Settings& s, int frame, double a, double b) {
    double m = s.number("Weave") * .00008, z = s.number("Breathing") * .00016 * (1 + std::sin(frame * .095));
    double j = s.number("Jitter") * .00008;
    double t[6] = {1 - 2 * m - 2 * z, 0, (a + z) * in.w, 0, 1 - 2 * m - 2 * j - 2 * z,
                   (b + z + j * (1 + std::sin(frame * 1.72))) * in.h};
    return pil::affine(in, t);
}

}  // namespace temporal

// ponytail: no GPU paths yet; idle grades leave the device-resident frame alone.
bool DustStage::gpu(GpuFrame&, const Settings& s, const FrameInfo&) const { return !int(s.number("Dust") * .7); }
bool ScratchStage::gpu(GpuFrame&, const Settings& s, const FrameInfo&) const { return !s.number("Scratches"); }
bool WeaveStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo&) const {
    return !(s.number("Weave") || s.number("Jitter") || s.number("Breathing")) || std::min(g.width(), g.height()) <= 4;
}

Image DustStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    int n = int(s.number("Dust") * .7);
    if (!n) return in;
    Plane p = pil::fromImage(in);
    int w = p.w, h = p.h;
    bool film = s.number("Film fps") != 0;
    int64_t seed = s.integer("Seed"), life = std::max(1, s.integer("Dust life")), e = f.frame;
    for (int i = 0; i < n; ++i) {
        // Film fps: each speck lives Dust life exposures, births staggered. Otherwise per-frame specks.
        uint64_t k = film ? rnd::key({seed, DUST, i, floorDiv(e + floorDiv(i * life, n), life)})
                          : rnd::key({int64_t(f.seed) + f.frame, DUST, i});
        int a = int(rnd::uniform(k, 0) * w), b = int(rnd::uniform(k, 1) * h);
        int rad = std::max(1, int((.0003 + .0014 * rnd::uniform(k, 2)) * std::max(w, h)));
        uint8_t c = rnd::uniform(k, 3) < .5 ? 33 : 223, ink[3] = {c, c, c};
        pil::ellipse(p, a, b, a + rad, b + rad, ink);
    }
    return pil::toImage(p);
}

Image ScratchStage::apply(Image in, const Settings& s, const FrameInfo& f) const {
    double k = s.number("Scratches") / 100;
    if (!k) return in;
    Plane p = pil::fromImage(in);
    int w = p.w, width = std::max(1, int(std::nearbyint(w / 1500.0)));
    int64_t seed = s.integer("Seed"), e = f.frame;
    double drift = s.number("Scratch drift") / 100;
    std::vector<float> x(p.v.begin(), p.v.end());
    int count = 1 + int(std::nearbyint(4 * k));
    for (int i = 0; i < count; ++i) {
        uint64_t r = rnd::key({seed, SCRATCH, i}), fr = rnd::key({seed, SCRATCH, i, e});
        double u = .05 + .9 * rnd::uniform(r, 0);
        bool bright = rnd::uniform(r, 1) < .75;
        if (rnd::uniform(fr, 0) < .15) continue;  // a scratch breaks up on some exposures
        u += drift * .12 * temporal::smooth(seed, SCRATCH + 1 + i, double(e), 24);
        int c = std::min(w - width, std::max(0, int(std::nearbyint(u * w))));
        float alpha = float(k * (.35 + .3 * rnd::uniform(fr, 1))), target = bright ? 235 : 25;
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
    if (!(s.number("Weave") || s.number("Jitter") || s.number("Breathing")) || std::min(in.width, in.height) <= 4) return in;
    double m = s.number("Weave") * .00008, a, b;
    if (s.number("Film fps")) temporal::weave(s, f.frame, m, a, b);
    else {
        uint64_t k = rnd::key({int64_t(f.seed) + f.frame, WEAVE_X});
        a = 2 * m * rnd::uniform(k, 0), b = 2 * m * rnd::uniform(k, 1);
    }
    return pil::toImage(temporal::weaveImage(pil::fromImage(in), s, f.frame, a, b));
}
