// 1.0 lab.damage: aged-emulsion texture, colour mottle and edge fog, scaled by lab.age_params.
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include "frames.h"
#include "gpu.h"
#include "print.h"

namespace {
const int STORAGE_C[3] = {5, 20, 35};
const double FOG[4][3] = {{1, .6, .3}, {.35, .7, 1}, {1, .4, .9}, {1, 1, 1}};  // lab.CASTS[hue][0]

double luma(const double* p) { return p[0] * .2126 + p[1] * .7152 + p[2] * .0722; }

// scipy gaussian_filter, mode "nearest", truncate 4, one float32 axis at a time (rows first).
void gauss(std::vector<float>& x, int w, int h, double sd) {
    int r = int(4 * sd + .5);
    std::vector<double> k(2 * r + 1);
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[i + r] = std::exp(-.5 * i * i / (sd * sd));
    for (auto& v : k) v /= sum;
    for (int axis = 0; axis < 2; ++axis) {
        std::vector<float> out(x.size());
        for (int y = 0; y < h; ++y)
            for (int xx = 0; xx < w; ++xx)
                for (int c = 0; c < 3; ++c) {
                    double s = 0;
                    for (int i = -r; i <= r; ++i) {
                        int sx = axis ? std::clamp(xx + i, 0, w - 1) : xx, sy = axis ? y : std::clamp(y + i, 0, h - 1);
                        s += k[i + r] * x[(size_t(sy) * w + sx) * 3 + c];
                    }
                    out[(size_t(y) * w + xx) * 3 + c] = float(s);
                }
        x.swap(out);
    }
}

// lab.resize: per channel mode "F" bilinear.
std::vector<float> resize3(const std::vector<float>& x, int w, int h, int ow, int oh) {
    std::vector<float> out(size_t(ow) * oh * 3), ch(size_t(w) * h);
    for (int c = 0; c < 3; ++c) {
        for (size_t i = 0; i < ch.size(); ++i) ch[i] = x[i * 3 + c];
        auto r = pil::resize(ch, w, h, ow, oh, pil::Bilinear);
        for (size_t i = 0; i < r.size(); ++i) out[i * 3 + c] = r[i];
    }
    return out;
}

// lab.blur: downscale wide blurs by sigma/3 first.
std::vector<float> blur(const std::vector<float>& x, int w, int h, double sigma) {
    double s = std::max(1.0, sigma / 3);
    if (s <= 1) {
        auto out = x;
        gauss(out, w, h, sigma);
        return out;
    }
    int sw = std::max(1, int(std::nearbyint(w / s))), sh = std::max(1, int(std::nearbyint(h / s)));
    auto small = resize3(x, w, h, sw, sh);
    gauss(small, sw, sh, sigma / s);
    return resize3(small, sw, sh, w, h);
}

// lab.age_params strength `a`, fog weights and the roll's draws, for both paths.
struct Aging {
    double a, fw[3], edge[4];
    uint64_t key;
};
Aging aging(const Settings& p) {
    const int storage = p.integer("Storage"), hue = p.flag("profile.is_bw") ? 3 : p.integer("Character");
    if (storage < 0 || storage >= 3) throw std::invalid_argument("Storage out of range");
    if (hue < 0 || hue >= 4) throw std::invalid_argument("Character out of range");
    // engine.render passes the stock profile with the Grain ISO override already applied.
    double iso = p.number("Grain ISO") ? 50 * p.number("Grain ISO") : p.number("profile.iso", 200);
    double age = p.number("Years") * std::pow(2.0, (STORAGE_C[storage] - 20) / 10.0);
    double a = 1 - std::exp(-age / 40 * std::pow(std::max(50.0, iso) / 200, .4));
    double fog[3], fmax = 0;
    for (int c = 0; c < 3; ++c) fmax = std::max(fmax, fog[c] = .1 * a * FOG[hue][c]);
    Aging g;
    g.a = a;
    for (int c = 0; c < 3; ++c) g.fw[c] = fog[c] / std::max(fmax, 1e-6);
    g.key = rnd::key({305 + p.integer("Roll")});
    for (int i = 0; i < 4; ++i) g.edge[i] = .45 + rnd::uniform(g.key, 1000 + i);
    return g;
}

// 13 x 17 x 3 normal draws, each mixed with its cell's mean.
std::vector<float> mottleGrid(uint64_t key) {
    std::vector<float> grid(13 * 17 * 3);
    for (size_t i = 0; i < grid.size(); ++i) grid[i] = float(rnd::normal(key, int64_t(i)));
    for (size_t i = 0; i < grid.size(); i += 3) {
        float mean = (grid[i] + grid[i + 1] + grid[i + 2]) / 3;
        for (int c = 0; c < 3; ++c) grid[i + c] = .65f * mean + .35f * grid[i + c];
    }
    return grid;
}
}  // namespace

// print.comp mode 7; the texture blur and the mottle resize as Pillow/SciPy, in float.
bool DamageStage::gpu(GpuFrame& g, const Settings& p, const FrameInfo&) const {
    if (!p.number("Years")) return true;
    const Aging d = aging(p);
    PrintPush q{};
    q.w = g.width(), q.h = g.height();
    std::vector<float> t;
    if (p.number("Texture")) {
        q.flags |= PrintPush::TEXTURE, q.v[0] = float(p.number("Texture") / 20 * d.a);
        if (!printBlur(g, q, t, std::max(.55, std::max(q.w, q.h) * .0012))) return false;
    }
    if (p.number("Mottle")) {
        q.flags |= PrintPush::MOTTLE, q.v[1] = float(p.number("Mottle") / 20 * d.a * .145);
        const std::vector<float> grid = mottleGrid(d.key);
        q.grid = int(t.size());
        t.insert(t.end(), grid.begin(), grid.end());
        q.mH = printTaps(t, 17, q.w), q.mV = printTaps(t, 13, q.h);
    }
    if (p.number("Edge Fog")) {
        q.flags |= PrintPush::EDGE, q.v[2] = float(d.a * .25 * (p.number("Edge Fog") / 20));
        for (int i = 0; i < 4; ++i) q.v[6 + i] = float(d.edge[i]);
    }
    for (int c = 0; c < 3; ++c) q.v[3 + c] = float(d.fw[c]);
    printPass(g, q, 7, q.w, q.h, t);
    return true;
}

Image DamageStage::apply(Image in, const Settings& p, const FrameInfo&) const {
    if (!p.number("Years")) return in;
    int w = in.width, h = in.height;
    const Aging d = aging(p);
    const double a = d.a, *fw = d.fw;
    std::vector<double> x(in.data.begin(), in.data.end());
    if (p.number("Texture")) {
        double amt = p.number("Texture") / 20 * a;
        auto b = blur(in.data, w, h, std::max(.55, std::max(w, h) * .0012));
        for (size_t i = 0; i < x.size(); ++i) x[i] += (b[i] - x[i]) * amt * .6;
    }
    if (p.number("Mottle")) {
        auto noise = resize3(mottleGrid(d.key), 17, 13, w, h);
        double k = p.number("Mottle") / 20 * a * .145;
        for (size_t i = 0; i < x.size(); i += 3) {
            double shade = std::pow(std::max(1 - luma(&x[i]) / .7, 0.0), 1.2);
            for (int c = 0; c < 3; ++c) x[i + c] += noise[i + c] * fw[c] * shade * k;
        }
    }
    if (p.number("Edge Fog")) {
        const double* edge = d.edge;
        double k = a * .25 * (p.number("Edge Fog") / 20);
        for (int y = 0; y < h; ++y)
            for (int xx = 0; xx < w; ++xx) {
                double u = w > 1 ? double(xx) / (w - 1) : 0, v = h > 1 ? double(y) / (h - 1) : 0;
                double f = edge[0] * std::exp(-u * 13) + edge[1] * std::exp(-(1 - u) * 13) +
                           edge[2] * std::exp(-v * 13) + edge[3] * std::exp(-(1 - v) * 13);
                for (int c = 0; c < 3; ++c) x[(size_t(y) * w + xx) * 3 + c] += f * fw[c] * k;
            }
    }
    Image out(w, h);
    out.luma = in.luma;  // 1.0 `y` for the grain stage
    for (size_t i = 0; i < x.size(); ++i) out.data[i] = float(std::clamp(x[i], 0.0, 1.0));
    return out;
}
