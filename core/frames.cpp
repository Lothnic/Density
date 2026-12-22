// 1.0 frames.py: procedural camera gates and paper frames. Measurements scale with the short side.
#include <algorithm>
#include <cmath>
#include <functional>
#include <string_view>
#include "frames.h"
#include "gpu.h"

namespace {

// Planes that depend only on the frame settings, seed and size (never the frame number), kept until one
// changes. kept() calls run in the same order for the same key.
struct Masks {
    std::vector<double> key;
    std::vector<Plane> planes;
    size_t next = 0;
};
thread_local Masks masks;
template <class F> const Plane& kept(F make) {
    if (masks.next == masks.planes.size()) masks.planes.push_back(make());
    return masks.planes[masks.next++];
}

using Fn = std::function<double(double)>;
const uint8_t WHITE[1] = {255};

double round2(double v) { return std::nearbyint(v); }  // Python round(): half to even

Plane blur(const Plane& m, double sigma) { return pil::gaussianBlur(m, std::max(.35, sigma)); }

// Image.point with a Python function: a 256-entry table rounded half to even.
Plane point(const Plane& m, const Fn& f) {
    uint8_t lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = uint8_t(std::clamp(round2(f(i)), 0.0, 255.0));
    Plane out = m;
    for (auto& v : out.v) v = lut[v];
    return out;
}

Plane chop(const Plane& a, const Plane& b, const std::function<int(int, int)>& op) {
    Plane out = a;
    for (size_t i = 0; i < out.v.size(); ++i) out.v[i] = uint8_t(std::clamp(op(a.v[i], b.v[i]), 0, 255));
    return out;
}
int multiply(int a, int b) { return a * b / 255; }

void layer(Plane& out, uint8_t r, uint8_t g, uint8_t b, const Plane& mask) {
    uint8_t ink[3] = {r, g, b};
    pil::fill(out, ink, mask);
}

void rough(Plane& m, int s, uint64_t key, double amount) {
    double sd = std::max(.75, s * .0028) * amount;
    for (int pass = 0; pass < 2; ++pass) {  // rows, then columns (1.0: a, then a.T)
        int n = pass ? m.w : m.h, len = pass ? m.h : m.w;
        uint64_t k = rnd::key({int64_t(key), 1, pass});
        std::vector<uint8_t> line(len);
        for (int r = 0; r < n; ++r)
            for (int half = 0; half < 2; ++half) {
                int off = int(round2(sd * rnd::normal(k, r * 2 + half)));
                if (!off) continue;
                int lo = half ? len / 2 : 0, hi = half ? len : len / 2, size = hi - lo;
                auto px = [&](int i) -> uint8_t& { return pass ? *m.at(r, lo + i) : *m.at(lo + i, r); };
                for (int i = 0; i < size; ++i) line[i] = px(std::clamp(i - off, 0, size - 1));
                for (int i = 0; i < size; ++i) px(i) = line[i];
            }
    }
}

Plane holes(int w, int h, int style, double rim) {
    Plane mask(w, h, 1);
    if (style == 3) {
        double cx = rim * .46, cy = h * .5, dx = rim * .30, dy = rim * .41;
        pil::roundedRectangle(mask, cx - dx, cy - dy, cx + dx, cy + dy, rim * .1, WHITE);
    } else {
        // Rotate the whole strip for portrait compositions.
        int major = std::max(w, h), minor = std::min(w, h);
        int count = std::min(160, std::max(4, int(round2(major / (minor * .194)))));
        double pitch = double(major) / count, dx = std::min(pitch * .205, rim * .36), dy = rim * .24;
        for (int i = 0; i < count; ++i) {
            double x = (i + .5) * pitch;
            for (double y : {rim * .43, minor - 1 - rim * .43}) {
                double r = std::min(dx, dy) * .31;
                if (w >= h) pil::roundedRectangle(mask, x - dx, y - dy, x + dx, y + dy, r, WHITE);
                else pil::roundedRectangle(mask, y - dy, x - dx, y + dy, x + dx, r, WHITE);
            }
        }
    }
    return blur(mask, std::min(w, h) * .00065);
}

void perforations(Plane& out, int style, double rim, const Settings& p, int frame, int64_t seed) {
    int s = std::min(out.w, out.h);
    const Plane& hole = kept([&] { return holes(out.w, out.h, style, rim); });
    double warmth = p.number("Hole warmth") / 100, glow = p.number("Hole glow") / 100, flash = 0;
    if (style == 3) flash = (-.32 + .64 * rnd::uniform(rnd::key({seed, frame, 581}))) * p.number("Gate flicker") / 100;
    double lit[3] = {248, 240 - 63 * warmth, 223 - 121 * warmth};
    uint8_t ink[3];
    for (int k = 0; k < 3; ++k) ink[k] = uint8_t(std::clamp(lit[k] * (.94 + flash), 0.0, 255.0));
    if (glow) {
        layer(out, 255, uint8_t(round2(192 - 78 * warmth)), 84, kept([&] { return point(blur(hole, .32 * rim), [&](double v) { return std::min(255.0, v * glow * 2.4); }); }));
    }
    layer(out, 135, 80, 48, kept([&] { return blur(hole, std::max(.65, s * .0023)); }));
    layer(out, ink[0], ink[1], ink[2], hole);
    double leak = p.number("Gate leaks") / 100;
    if (style == 3 && leak) {
        layer(out, 255, 103, 35, kept([&] { return point(blur(hole, .82 * rim), [&](double v) { return std::min(240.0, v * leak * 4); }); }));
    }
}

void paper(Plane& out, const Plane& gate, uint64_t key, const Settings& p, int s) {
    // A small repeating fibre sample stays stable between frames.
    const int N = 384;
    float strength = float(.8 + .063 * p.number("Instant texture"));
    uint64_t k = rnd::key({int64_t(key), 2});
    std::vector<float> noise(N * N), rolled(N * N);
    for (int i = 0; i < N * N; ++i) noise[i] = float(rnd::normal(k, i)) * strength;
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) rolled[y * N + x] = noise[y * N + x] + noise[y * N + (x + N - 1) % N] * .4f;
    const double base[3] = {242, 238, 227};
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x)
            for (int c = 0; c < 3; ++c)
                out.at(x, y)[c] = uint8_t(std::clamp(rolled[(y % N) * N + x % N] + base[c], 0.0, 255.0));
    // A shallow pressed seam around the emulsion.
    layer(out, 161, 149, 125, blur(gate, .004 * s));
}

Plane finishPaper(Plane out, const Plane& gate, uint64_t key, const Settings& p, int s) {
    int w = out.w, h = out.h;
    double chem = p.number("Instant chemistry") * .01;
    if (chem) {
        layer(out, 251, 195, 120, kept([&] {
            Plane bleed = chop(gate, blur(gate, s * .05), [](int a, int b) { return a - b; });
            Plane stains(16, 12, 1);
            uint64_t k = rnd::key({int64_t(key), 3});
            for (size_t i = 0; i < stains.v.size(); ++i) stains.v[i] = uint8_t(60 + int(rnd::uniform(k, int64_t(i)) * 195));
            Plane mask = chop(pil::resize(stains, w, h, pil::Bicubic), bleed, multiply);
            return point(mask, [&](double v) { return std::min(225.0, v * chem * 1.9); });
        }));
    }
    double sheen = p.number("Instant sheen") * .01;
    if (sheen) {
        layer(out, 255, 255, 250, kept([&] {
            const int N = 384;
            Plane gloss(N, N, 1);
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x) {
                    float u = float(x) / (N - 1), v = float(y) / (N - 1), t = u + .58f * v;
                    float g = 65 * std::exp(-((t - .49f) / .17f) * ((t - .49f) / .17f)) +
                              28 * std::exp(-((t - .76f) / .035f) * ((t - .76f) / .035f));
                    *gloss.at(x, y) = uint8_t(g * float(sheen));
                }
            return chop(gate, pil::resize(gloss, w, h, pil::Bilinear), multiply);
        }));
    }
    int scratch = p.integer("Instant scratches");
    if (scratch) {
        layer(out, 255, 248, 230, kept([&] {
            Plane lines(w, h, 1);
            uint64_t k = rnd::key({int64_t(key), 4});
            int width = std::max(1, int(round2(s * .00062)));
            for (int i = 0; i < 1 + scratch / 3; ++i) {
                double x = rnd::uniform(k, i * 5) * w, y = rnd::uniform(k, i * 5 + 1) * h;
                double x1 = x + rnd::normal(k, i * 5 + 2) * s * .022, y1 = y + (.01 + .14 * rnd::uniform(k, i * 5 + 3)) * s;
                uint8_t ink[1] = {uint8_t(18 + int(rnd::uniform(k, i * 5 + 4) * 62))};
                pil::line(lines, x, y, x1, y1, ink, width);
            }
            return chop(gate, lines, multiply);
        }));
    }
    double margin = p.number("Instant margin") * .01;
    if (margin) {
        // Leave the long paper lip intact. Shrink the entire print uniformly.
        double scale = 1 - 2 * margin;
        Plane print = pil::resize(out, std::max(1, int(round2(w * scale))), std::max(1, int(round2(h * scale))), pil::Lanczos);
        out = Plane(w, h, 3);
        for (size_t i = 0; i < out.v.size(); i += 3) out.v[i] = 30, out.v[i + 1] = 30, out.v[i + 2] = 29;
        int ox = (w - print.w) / 2, oy = (h - print.h) / 2;
        for (int y = 0; y < print.h; ++y) std::copy(print.at(0, y), print.at(0, y) + print.w * 3, out.at(ox, oy + y));
    }
    return out;
}

// ImageOps.fit(im, size, LANCZOS): centre crop to the aspect ratio, then resize.
Plane fit(const Plane& im, int w, int h) {
    double live = double(im.w) / im.h, ratio = double(w) / h, cw = im.w, ch = im.h;
    if (live != ratio) {
        if (live >= ratio) cw = ratio * im.h;
        else ch = im.w / ratio;
    }
    double l = (im.w - cw) * .5, t = (im.h - ch) * .5;
    return pil::resize(im, w, h, pil::Lanczos, {l, t, l + cw, t + ch});
}

}  // namespace

// ponytail: no GPU path yet; no frame style leaves the device-resident frame alone.
bool FrameStage::gpu(GpuFrame& g, const Settings& p, const FrameInfo&) const {
    return !p.integer("Frame style") || std::min(g.width(), g.height()) < 8;
}

Image FrameStage::apply(Image in, const Settings& p, const FrameInfo& f) const {
    int style = p.integer("Frame style"), w = in.width, h = in.height, s = std::min(w, h);
    if (!style || s < 8) return in;
    Plane im = pil::fromImage(in);
    int64_t seed = p.integer("Seed");
    uint64_t key = rnd::key({seed, style, 353});
    double border = 1 + p.number("Frame border") / 100;
    double m[4] = {.035, .035, .035, .035};
    if (style == 2) {
        if (w >= h) m[1] = m[3] = .118, m[0] = m[2] = .026;
        else m[0] = m[2] = .118, m[1] = m[3] = .026;
    } else if (style == 3) m[0] = .148, m[1] = .045, m[2] = .032, m[3] = .045;
    else if (style == 4) m[0] = m[1] = m[2] = .06, m[3] = .182;
    int e[4];
    for (int k = 0; k < 4; ++k) e[k] = std::max(1, int(round2(s * border * m[k])));
    int left = e[0], top = e[1], right = e[2], bottom = e[3];
    const double corner[5] = {0, .036, .018, .054, .006};
    double corners = corner[style] + p.number("Frame corners") / 100;
    double radius = std::min(s * corners, .5 * std::min(w - left - right, h - top - bottom));
    std::vector<double> id = {double(w), double(h), double(seed)};
    for (const Control& c : controls())
        if (std::string_view(c.panel) == "Frames") id.push_back(p.number(c.name));
    if (masks.key != id) masks.planes.clear();
    masks.key = std::move(id);
    masks.next = 0;
    masks.planes.reserve(16);  // more than any style keeps, so references stay valid
    // ponytail: planes past 9 MP (4K video fits, large stills do not) are freed after the frame.
    struct Release {
        bool large;
        ~Release() { if (large) masks = {}; }
    } release{size_t(w) * h > 9'000'000};
    const Plane& gate = kept([&] {
        Plane gate(w, h, 1);
        pil::roundedRectangle(gate, left, top, w - right - 1, h - bottom - 1, radius, WHITE);
        if (style != 4 && p.number("Gate roughness")) rough(gate, s, key, p.number("Gate roughness") / 100);
        double soft = .0006 + (style != 4 ? p.number("Gate softness") * .00015 : 0);
        return blur(gate, soft * s);
    });
    const uint8_t bg[5][3] = {{0, 0, 0}, {10, 10, 10}, {28, 17, 13}, {20, 13, 11}, {242, 238, 227}};
    Plane out = kept([&] {
        Plane out(w, h, 3);
        for (size_t i = 0; i < out.v.size(); ++i) out.v[i] = bg[style][i % 3];
        if (style == 4) paper(out, gate, key, p, s);
        return out;
    });
    // Crop without stretching. Extend the image a little underneath feathered edges.
    int width = w - left - right, height = h - top - bottom, pad = std::max(2, int(round2(.056 * s)));
    Plane opening = fit(im, width, height);
    #pragma omp parallel for schedule(static)
    for (int y = std::max(0, top - pad); y < std::min(h, h - bottom + pad); ++y)
        for (int x = std::max(0, left - pad); x < std::min(w, w - right + pad); ++x) {
            const uint8_t* src = opening.at(std::clamp(x - left, 0, width - 1), std::clamp(y - top, 0, height - 1));
            unsigned a = *gate.at(x, y);
            uint8_t* o = out.at(x, y);
            for (int k = 0; k < 3; ++k) {
                unsigned t = o[k] * (255 - a) + src[k] * a + 128;
                o[k] = uint8_t(((t >> 8) + t) >> 8);
            }
        }
    if (style == 4) return pil::toImage(finishPaper(out, gate, key, p, s));
    double glow = p.number("Gate glow") * .01;
    if (glow) {
        layer(out, 255, 111, 43, kept([&] { return point(chop(gate, blur(gate, s * .021), [](int a, int b) { return std::abs(a - b); }), [&](double v) { return std::min(255.0, v * glow * 1.6); }); }));
    }
    if (style == 2 || style == 3) perforations(out, style, std::max(left, top), p, f.frame, seed);
    return pil::toImage(out);
}
