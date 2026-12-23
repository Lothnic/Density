// Ports of Pillow 12.1.1 libImaging (BoxBlur.c, Resample.c, Draw.c, Paste.c, Geometry.c).
// Float and integer types follow the C source: several results depend on float rounding.
#include "pil.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace pil {

Plane fromImage(const Image& x) {
    Plane p(x.width, x.height, 3);
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < p.v.size(); ++i) p.v[i] = uint8_t(std::clamp(x.data[i] * 255.0f + .5f, 0.0f, 255.0f));
    return p;
}

Image toImage(const Plane& p) {
    Image x(p.w, p.h);
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < x.data.size(); ++i) x.data[i] = p.v[i] / 255.0f;
    return x;
}

// ---- BoxBlur.c --------------------------------------------------------------------------------

static void lineBlur(uint8_t* out, const uint8_t* in, int step, int lastx, int radius, int edgeA, int edgeB,
                     uint32_t ww, uint32_t fw) {
    auto I = [&](int x) -> uint32_t { return in[x * step]; };
    uint32_t acc = I(0) * uint32_t(radius + 1), bulk;
    auto move = [&](int sub, int add) { acc += I(add) - I(sub); };
    auto save = [&](int x, int l, int r) {
        bulk = acc * ww + (I(l) + I(r)) * fw;
        out[x] = uint8_t((bulk + (1u << 23)) >> 24);
    };
    for (int x = 0; x < edgeA - 1; ++x) acc += I(x);
    acc += I(lastx) * uint32_t(radius - edgeA + 1);
    if (edgeA <= edgeB) {
        for (int x = 0; x < edgeA; ++x) { move(0, x + radius); save(x, 0, x + radius + 1); }
        for (int x = edgeA; x < edgeB; ++x) { move(x - radius - 1, x + radius); save(x, x - radius - 1, x + radius + 1); }
        for (int x = edgeB; x <= lastx; ++x) { move(x - radius - 1, lastx); save(x, x - radius - 1, lastx); }
    } else {
        for (int x = 0; x < edgeB; ++x) { move(0, x + radius); save(x, 0, x + radius + 1); }
        for (int x = edgeB; x < edgeA; ++x) { move(0, lastx); save(x, 0, lastx); }
        for (int x = edgeA; x <= lastx; ++x) { move(x - radius - 1, lastx); save(x, x - radius - 1, lastx); }
    }
}

// One box pass along x (horizontal) or y, in place, every channel.
static void boxPass(Plane& p, float floatRadius, bool horizontal) {
    int n = horizontal ? p.w : p.h, lines = horizontal ? p.h : p.w;
    int radius = int(floatRadius);
    uint32_t ww = uint32_t(float(uint32_t(1) << 24) / (floatRadius * 2 + 1));
    uint32_t fw = ((1u << 24) - uint32_t(radius * 2 + 1) * ww) / 2;
    int edgeA = std::min(radius + 1, n), edgeB = std::max(n - radius - 1, 0);
    int step = horizontal ? p.c : p.w * p.c;
    std::vector<uint8_t> in(n), out(n);
    for (int l = 0; l < lines; ++l)
        for (int k = 0; k < p.c; ++k) {
            uint8_t* base = horizontal ? p.at(0, l) + k : p.at(l, 0) + k;
            for (int i = 0; i < n; ++i) in[i] = base[i * step];
            lineBlur(out.data(), in.data(), 1, n - 1, radius, edgeA, edgeB, ww, fw);
            for (int i = 0; i < n; ++i) base[i * step] = out[i];
        }
}

Plane gaussianBlur(const Plane& in, double r) {
    if (r == 0) return in;
    const int passes = 3;
    float radius = float(r);
    float sigma2 = radius * radius / passes;
    float L = float(std::sqrt(12.0 * sigma2 + 1.0));
    float l = float(std::floor((L - 1.0) / 2.0));
    float a = (2 * l + 1) * (l * (l + 1) - 3 * sigma2);
    a /= 6 * (sigma2 - (l + 1) * (l + 1));
    float box = l + a;
    Plane p = in;
    if (box != 0) {
        for (int i = 0; i < passes; ++i) boxPass(p, box, true);
        for (int i = 0; i < passes; ++i) boxPass(p, box, false);
    }
    return p;
}

// ---- Resample.c -------------------------------------------------------------------------------

static double sinc(double x) {
    if (x == 0.0) return 1.0;
    x *= M_PI;
    return std::sin(x) / x;
}

static double kernel(Filter f, double x) {
    if (f == Bilinear) {
        x = std::fabs(x);
        return x < 1.0 ? 1.0 - x : 0.0;
    }
    if (f == Bicubic) {
        const double a = -0.5;
        x = std::fabs(x);
        if (x < 1.0) return ((a + 2.0) * x - (a + 3.0)) * x * x + 1;
        if (x < 2.0) return (((x - 5) * x + 8) * x - 4) * a;
        return 0.0;
    }
    return -3.0 <= x && x < 3.0 ? sinc(x) * sinc(x / 3) : 0.0;
}

struct Coeffs {
    int ksize = 0;
    std::vector<int> bounds;  // xmin, count per output sample
    std::vector<double> k;
};

static Coeffs precompute(int inSize, float in0, float in1, int outSize, Filter f) {
    double support = f == Bilinear ? 1.0 : f == Bicubic ? 2.0 : 3.0;
    double scale = double(in1 - in0) / outSize, filterscale = std::max(scale, 1.0);
    support *= filterscale;
    Coeffs c;
    c.ksize = int(std::ceil(support)) * 2 + 1;
    c.bounds.resize(size_t(outSize) * 2);
    c.k.assign(size_t(outSize) * c.ksize, 0.0);
    for (int xx = 0; xx < outSize; ++xx) {
        double center = in0 + (xx + 0.5) * scale, ww = 0.0, ss = 1.0 / filterscale;
        int xmin = std::max(int(center - support + 0.5), 0);
        int xmax = std::min(int(center + support + 0.5), inSize) - xmin;
        double* k = &c.k[size_t(xx) * c.ksize];
        for (int x = 0; x < xmax; ++x) ww += k[x] = kernel(f, (x + xmin - center + 0.5) * ss);
        for (int x = 0; x < xmax; ++x)
            if (ww != 0.0) k[x] /= ww;
        c.bounds[xx * 2] = xmin;
        c.bounds[xx * 2 + 1] = xmax;
    }
    return c;
}

std::vector<float> bilinearTable(int src, int dst) {
    const Coeffs c = precompute(src, 0, float(src), dst, Bilinear);
    const int stride = 2 + c.ksize;
    std::vector<float> out(size_t(dst) * stride);
    for (int i = 0; i < dst; ++i) {
        float* row = &out[size_t(i) * stride];
        row[0] = float(c.bounds[i * 2]);
        row[1] = float(c.bounds[i * 2 + 1]);
        for (int j = 0; j < c.ksize; ++j)
            row[j + 2] = float(int(.5 + c.k[size_t(i) * c.ksize + j] * (1 << 22)));
    }
    return out;
}

// Generic two-pass driver: T is uint8_t (fixed point, Resample 8bpc) or float (32bpc).
template <class T>
static std::vector<T> resample(const std::vector<T>& src, int iw, int ih, int ch, int w, int h, Filter f,
                               const float box[4]) {
    bool needH = w != iw || box[0] || box[2] != w;
    bool needV = h != ih || box[1] || box[3] != h;
    Coeffs ch_ = precompute(iw, box[0], box[2], w, f), cv = precompute(ih, box[1], box[3], h, f);
    auto run = [&](const std::vector<T>& in, int inw, int offset, Coeffs& c, bool horizontal, int outw, int outh) {
        std::vector<T> out(size_t(outw) * outh * ch);
        std::vector<int32_t> ik;
        if constexpr (std::is_same_v<T, uint8_t>) {
            ik.resize(c.k.size());
            for (size_t i = 0; i < ik.size(); ++i)
                ik[i] = c.k[i] < 0 ? int(-0.5 + c.k[i] * (1 << 22)) : int(0.5 + c.k[i] * (1 << 22));
        }
#pragma omp parallel for schedule(guided)
        for (int yy = 0; yy < outh; ++yy)
            for (int xx = 0; xx < outw; ++xx) {
                int o = horizontal ? xx : yy, mn = c.bounds[o * 2], cnt = c.bounds[o * 2 + 1];
                for (int b = 0; b < ch; ++b) {
                    auto px = [&](int i) {
                        return horizontal ? in[((size_t(yy) + offset) * inw + mn + i) * ch + b]
                                          : in[((size_t(mn) + i) * inw + xx) * ch + b];
                    };
                    T& dst = out[(size_t(yy) * outw + xx) * ch + b];
                    if constexpr (std::is_same_v<T, uint8_t>) {
                        int ss = 1 << 21;
                        for (int i = 0; i < cnt; ++i) ss += int(px(i)) * ik[size_t(o) * c.ksize + i];
                        dst = uint8_t(std::clamp(ss >> 22, 0, 255));
                    } else {
                        double ss = 0.0;
                        for (int i = 0; i < cnt; ++i) ss += px(i) * c.k[size_t(o) * c.ksize + i];
                        dst = float(ss);
                    }
                }
            }
        return out;
    };
    std::vector<T> cur = src;
    int cw = iw;
    if (needH) {
        int first = cv.bounds[0], last = cv.bounds[h * 2 - 2] + cv.bounds[h * 2 - 1];
        for (int i = 0; i < h; ++i) cv.bounds[i * 2] -= first;
        cur = run(src, iw, first, ch_, true, w, last - first);
        cw = w;
    }
    if (needV) cur = run(cur, cw, 0, cv, false, cw, h);
    return cur;
}

Plane resize(const Plane& in, int w, int h, Filter f, std::vector<double> box) {
    if (box.empty()) box = {0, 0, double(in.w), double(in.h)};
    float b[4] = {float(box[0]), float(box[1]), float(box[2]), float(box[3])};
    Plane out(w, h, in.c);
    out.v = resample<uint8_t>(in.v, in.w, in.h, in.c, w, h, f, b);
    return out;
}

std::vector<float> resize(const std::vector<float>& in, int iw, int ih, int w, int h, Filter f) {
    float b[4] = {0, 0, float(iw), float(ih)};
    return resample<float>(in, iw, ih, 1, w, h, f, b);
}

// ---- Draw.c -----------------------------------------------------------------------------------

static void hline(Plane& m, int x0, int y, int x1, const uint8_t* ink) {
    if (y < 0 || y >= m.h) return;
    if (x0 < 0) x0 = 0;
    else if (x0 >= m.w) return;
    if (x1 < 0) return;
    if (x1 >= m.w) x1 = m.w - 1;
    for (int x = x0; x <= x1; ++x) std::copy(ink, ink + m.c, m.at(x, y));
}

static void rectangle(Plane& m, int x0, int y0, int x1, int y1, const uint8_t* ink) {
    if (y0 > y1) std::swap(y0, y1);
    if (y0 < 0) y0 = 0;
    else if (y0 >= m.h) return;
    if (y1 < 0) return;
    if (y1 > m.h) y1 = m.h;
    for (int y = y0; y <= y1; ++y) hline(m, x0, y, x1, ink);
}

struct Quarter {
    int32_t a, b, cx, cy, ex, ey;
    int64_t a2, b2, a2b2;
    bool finished;
    void init(int32_t a_, int32_t b_) {
        if (a_ < 0 || b_ < 0) { finished = true; return; }
        a = a_, b = b_, cx = a, cy = b % 2, ex = a % 2, ey = b;
        a2 = int64_t(a) * a, b2 = int64_t(b) * b, a2b2 = a2 * b2;
        finished = false;
    }
    int64_t delta(int64_t x, int64_t y) const { return std::llabs(a2 * y * y + b2 * x * x - a2b2); }
    bool next(int32_t& x, int32_t& y) {
        if (finished) return false;
        x = cx, y = cy;
        if (cx == ex && cy == ey) finished = true;
        else {
            int32_t nx = cx, ny = cy + 2;
            int64_t nd = delta(nx, ny);
            if (nx > 1) {
                int64_t d = delta(cx - 2, cy + 2);
                if (nd > d) nx = cx - 2, ny = cy + 2, nd = d;
                d = delta(cx - 2, cy);
                if (nd > d) nx = cx - 2, ny = cy;
            }
            cx = nx, cy = ny;
        }
        return true;
    }
};

struct EllipseState {
    Quarter o, i;
    int32_t py, pl, pr, cy[4], cl[4], cr[4];
    int bufcnt = 0;
    bool finished;
    int32_t leftmost;
    EllipseState(int32_t a, int32_t b, int32_t w) {
        leftmost = a % 2;
        o.init(a, b);
        if (w < 1 || !o.next(pr, py)) finished = true;
        else {
            finished = false;
            i.init(a - 2 * (w - 1), b - 2 * (w - 1));
            pl = leftmost;
        }
    }
    bool next(int32_t& x0, int32_t& y_, int32_t& x1) {
        if (bufcnt == 0) {
            if (finished) return false;
            int32_t y = py, l = pl, r = pr, cx = 0, cy_ = 0;
            bool more;
            while ((more = o.next(cx, cy_)) && cy_ <= y) {}
            if (!more) finished = true;
            else pr = cx, py = cy_;
            while ((more = i.next(cx, cy_)) && cy_ <= y) l = cx;
            pl = more ? cx : leftmost;
            auto push = [&](int32_t L, int32_t Y, int32_t R) { cl[bufcnt] = L, cy[bufcnt] = Y, cr[bufcnt] = R, ++bufcnt; };
            if ((l > 0 || l < r) && y > 0) push(l == 0 ? 2 : l, y, r);
            if (y > 0) push(-r, y, -l);
            if (l > 0 || l < r) push(l == 0 ? 2 : l, -y, r);
            push(-r, -y, -l);
        }
        --bufcnt;
        x0 = cl[bufcnt], y_ = cy[bufcnt], x1 = cr[bufcnt];
        return true;
    }
};

static void ellipseNew(Plane& m, int x0, int y0, int x1, int y1, const uint8_t* ink) {
    int a = x1 - x0, b = y1 - y0;
    if (a < 0 || b < 0) return;
    EllipseState st(a, b, a + b);
    int32_t X0, Y, X1;
    while (st.next(X0, Y, X1)) hline(m, x0 + (X0 + a) / 2, y0 + (Y + b) / 2, x0 + (X1 + a) / 2, ink);
}

struct Event { int32_t x; int type; };
struct Clip { double a, b, c; };

static std::vector<Event> clipLeaf(const Clip& n, int32_t x0, int32_t y, int32_t x1) {
    const double eps = 1e-9;
    if (std::fabs(n.a) < eps) {
        if (n.b * y + n.c < -eps) x0 = 1, x1 = 0;
    } else {
        double ix = -(n.b * y + n.c) / n.a;
        if (n.a * x0 + n.b * y + n.c < eps) x0 = int32_t(std::lround(std::fmax(x0, ix)));
        if (n.a * x1 + n.b * y + n.c < eps) x1 = int32_t(std::lround(std::fmin(x1, ix)));
    }
    if (x0 <= x1) return {{x0, 1}, {x1, -1}};
    return {};
}

static std::vector<Event> combine(const std::vector<Event>& l1, const std::vector<Event>& l2, bool isOr) {
    std::vector<Event> out;
    size_t i = 0, j = 0;
    int k1 = 0, k2 = 0;
    while (i < l1.size() || j < l2.size()) {
        Event t;
        if (j == l2.size() || (i < l1.size() && (l1[i].x < l2[j].x || (l1[i].x == l2[j].x && l1[i].type > l2[j].type)))) {
            t = l1[i++];
            k1 += t.type;
        } else {
            t = l2[j++];
            k2 += t.type;
        }
        bool tailOpen = !out.empty() && out.back().type == 1, tailNone = out.empty() || out.back().type == -1;
        if (isOr ? ((t.type == 1 && tailNone) || (t.type == -1 && k1 == 0 && k2 == 0))
                 : ((t.type == 1 && tailNone && k1 > 0 && k2 > 0) || (t.type == -1 && tailOpen && (k1 == 0 || k2 == 0))))
            out.push_back(t);
    }
    return out;
}

static void pieslice(Plane& m, int x0, int y0, int x1, int y1, float start, float end, const uint8_t* ink) {
    float al = start, ar = end;  // normalize_angles
    if (ar - al >= 360) al = 0, ar = 360;
    else {
        al = float(std::fmod(al < 0 ? 360 - std::fmod(-al, 360.f) : al, 360.f));
        ar = al + float(std::fmod(ar < al ? 360 - std::fmod(al - ar, 360.f) : ar - al, 360.f));
    }
    if (al + 360 == ar) return ellipseNew(m, x0, y0, x1, y1, ink);
    if (al == ar) return;
    int a = x1 - x0, b = y1 - y0;
    if (a < 0 || b < 0) return;
    // pie_init: sides through the centre; ponytail: arcs under 90 degrees (spike clipper) never occur here.
    double xl = a * std::cos(al * M_PI / 180.0), xr = a * std::cos(ar * M_PI / 180.0);
    double yl = b * std::sin(al * M_PI / 180.0), yr = b * std::sin(ar * M_PI / 180.0);
    Clip lc{-yl, xl, 0}, rc{yr, -xr, 0};
    bool isOr = !(ar - al < 180);
    EllipseState st(a, b, x1 + y1 - x0 - y0);
    int32_t X0, Y, X1;
    while (st.next(X0, Y, X1)) {
        auto ev = combine(clipLeaf(lc, X0, Y, X1), clipLeaf(rc, X0, Y, X1), isOr);
        for (size_t i = 0; i + 1 < ev.size(); i += 2)
            hline(m, x0 + (ev[i].x + a) / 2, y0 + (Y + b) / 2, x0 + (ev[i + 1].x + a) / 2, ink);
    }
}

void ellipse(Plane& m, double x0, double y0, double x1, double y1, const uint8_t* ink) {
    ellipseNew(m, int(x0), int(y0), int(x1), int(y1), ink);
}

// ImageDraw.rounded_rectangle, fill only, all corners.
void roundedRectangle(Plane& m, double fx0, double fy0, double fx1, double fy1, double radius, const uint8_t* ink) {
    double d = radius * 2;
    int x0 = int(std::nearbyint(fx0)), y0 = int(std::nearbyint(fy0));
    int x1 = int(std::nearbyint(fx1)), y1 = int(std::nearbyint(fy1));
    bool fullX = d >= x1 - x0 - 1;
    if (fullX) d = x1 - x0;
    bool fullY = d >= y1 - y0 - 1;
    if (fullY) d = y1 - y0;
    if (fullX && fullY) return ellipse(m, fx0, fy0, fx1, fy1, ink);
    if (d == 0) return rectangle(m, int(fx0), int(fy0), int(fx1), int(fy1), ink);
    int r = int(std::floor(d / 2));
    auto pie = [&](double a0, double b0, double a1, double b1, float s, float e) {
        pieslice(m, int(a0), int(b0), int(a1), int(b1), s, e, ink);
    };
    if (fullX) {
        pie(x0, y0, x0 + d, y0 + d, 180, 360);
        pie(x0, y1 - d, x0 + d, y1, 0, 180);
    } else if (fullY) {
        pie(x0, y0, x0 + d, y0 + d, 90, 270);
        pie(x1 - d, y0, x1, y0 + d, 270, 90);
    } else {
        pie(x0, y0, x0 + d, y0 + d, 180, 270);
        pie(x1 - d, y0, x1, y0 + d, 270, 360);
        pie(x1 - d, y1 - d, x1, y1, 0, 90);
        pie(x0, y1 - d, x0 + d, y1, 90, 180);
    }
    if (fullX) rectangle(m, x0, y0 + r + 1, x1, y1 - r - 1, ink);
    else if (x1 - r - 1 > x0 + r + 1) rectangle(m, x0 + r + 1, y0, x1 - r - 1, y1, ink);
    if (!fullX && !fullY) {
        rectangle(m, x0, y0 + r + 1, x0 + r, y1 - r - 1, ink);
        rectangle(m, x1 - r, y0 + r + 1, x1, y1 - r - 1, ink);
    }
}

static void point(Plane& m, int x, int y, const uint8_t* ink) {
    if (x >= 0 && x < m.w && y >= 0 && y < m.h) std::copy(ink, ink + m.c, m.at(x, y));
}

// line32 (Bresenham) plus the end point, as _draw_lines draws it for width 1.
static void line1(Plane& m, int x0, int y0, int x1, int y1, const uint8_t* ink) {
    int dx = x1 - x0, dy = y1 - y0, xs = 1, ys = 1;
    if (dx < 0) dx = -dx, xs = -1;
    if (dy < 0) dy = -dy, ys = -1;
    if (dx == 0) for (int i = 0; i < dy; ++i, y0 += ys) point(m, x0, y0, ink);
    else if (dy == 0) for (int i = 0; i < dx; ++i, x0 += xs) point(m, x0, y0, ink);
    else if (dx > dy) {
        int n = dx, e;
        dy += dy, e = dy - dx, dx += dx;
        for (int i = 0; i < n; ++i, x0 += xs) {
            point(m, x0, y0, ink);
            if (e >= 0) y0 += ys, e -= dx;
            e += dy;
        }
    } else {
        int n = dy, e;
        dx += dx, e = dx - dy, dy += dy;
        for (int i = 0; i < n; ++i, y0 += ys) {
            point(m, x0, y0, ink);
            if (e >= 0) x0 += xs, e -= dy;
            e += dx;
        }
    }
}

void line(Plane& m, double x0, double y0, double x1, double y1, const uint8_t* ink, int width) {
    // ponytail: width > 1 (prints over 2400 px) stacks 1-px lines instead of Pillow's wide polygon.
    for (int k = 0; k < width; ++k) {
        line1(m, int(x0) + k, int(y0), int(x1) + k, int(y1), ink);
        point(m, int(x1) + k, int(y1), ink);
    }
}

// ---- Paste.c, Geometry.c ----------------------------------------------------------------------

void fill(Plane& out, const uint8_t* ink, const Plane& mask) {
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            unsigned a = *mask.at(x, y);
            uint8_t* o = out.at(x, y);
            for (int k = 0; k < out.c; ++k) {
                unsigned t = o[k] * (255 - a) + ink[k] * a + 128;
                o[k] = uint8_t(((t >> 8) + t) >> 8);
            }
        }
}

Plane affine(const Plane& in, const double* a) {
    Plane out(in.w, in.h, in.c);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            double xin = a[0] * (x + 0.5) + a[1] * (y + 0.5) + a[2];
            double yin = a[3] * (x + 0.5) + a[4] * (y + 0.5) + a[5];
            if (xin < 0.0 || xin >= in.w || yin < 0.0 || yin >= in.h) continue;
            xin -= 0.5, yin -= 0.5;
            int xi = int(std::floor(xin)), yi = int(std::floor(yin));
            double dx = xin - xi, dy = yin - yi;
            int ys = std::clamp(yi, 0, in.h - 1), x0 = std::clamp(xi, 0, in.w - 1), x1 = std::clamp(xi + 1, 0, in.w - 1);
            for (int k = 0; k < in.c; ++k) {
                double v1 = in.at(x0, ys)[k] + (in.at(x1, ys)[k] - in.at(x0, ys)[k]) * dx, v2 = v1;
                if (yi + 1 >= 0 && yi + 1 < in.h) v2 = in.at(x0, yi + 1)[k] + (in.at(x1, yi + 1)[k] - in.at(x0, yi + 1)[k]) * dx;
                out.at(x, y)[k] = uint8_t(v1 + (v2 - v1) * dy);
            }
        }
    return out;
}

}  // namespace pil
