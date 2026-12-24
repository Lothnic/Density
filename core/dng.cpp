#include "dng.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <vector>
#include "resample.h"

namespace {
using M3 = std::array<double, 9>;
using V3 = std::array<double, 3>;

[[noreturn]] void bad(const char* why) { throw std::runtime_error(std::string("Cannot read the RAW photo: ") + why); }

M3 operator*(const M3& a, const M3& b) {
    M3 o{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k) o[r * 3 + c] += a[r * 3 + k] * b[k * 3 + c];
    return o;
}
V3 operator*(const M3& a, const V3& v) {
    V3 o{};
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) o[r] += a[r * 3 + k] * v[k];
    return o;
}
M3 diagonal(const V3& v) { return {v[0], 0, 0, 0, v[1], 0, 0, 0, v[2]}; }
M3 inverse(const M3& m) {
    const auto cof = [&](int r, int c) {
        const int r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (c + 1) % 3, c2 = (c + 2) % 3;
        return m[r1 * 3 + c1] * m[r2 * 3 + c2] - m[r1 * 3 + c2] * m[r2 * 3 + c1];
    };
    const double det = m[0] * cof(0, 0) + m[1] * cof(0, 1) + m[2] * cof(0, 2);
    if (!(std::abs(det) > 1e-9)) bad("its colour matrix has no inverse");
    M3 o;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) o[c * 3 + r] = cof(r, c) / det;
    return o;
}

// The first image of a TIFF file. Offsets come from the file, so every read is checked.
struct Tiff {
    std::vector<uint8_t> bytes;
    bool big = false;
    struct Entry { int type; uint32_t count, at; };
    std::map<int, Entry> tags;

    explicit Tiff(const std::string& path) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        const std::streamoff size = in ? std::streamoff(in.tellg()) : 0;
        if (size < 8 || size > 400'000'000) bad("no such photo");
        bytes.resize(size_t(size));
        in.seekg(0);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) bad("the file is cut short");
        big = bytes[0] == 'M';
        if (bytes[0] != bytes[1] || (bytes[0] != 'I' && bytes[0] != 'M') || u16(2) != 42) bad("not a DNG");
        const uint32_t dir = u32(4);
        for (int i = 0, n = int(u16(dir)); i < n; ++i) {
            const size_t e = size_t(dir) + 2 + 12 * size_t(i);
            Entry x{int(u16(e + 2)), u32(e + 4), 0};
            x.at = uint64_t(x.count) * width(x.type) <= 4 ? uint32_t(e + 8) : u32(e + 8);
            tags[int(u16(e))] = x;
        }
    }
    static uint32_t width(int type) {
        static const uint8_t w[] = {1, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8};
        return type >= 0 && type < 13 ? w[type] : 1;
    }
    const uint8_t* at(size_t o, size_t n) const {
        if (o > bytes.size() || n > bytes.size() - o) bad("the file is cut short");
        return &bytes[0] + o;
    }
    uint64_t number(size_t o, int n, bool msb) const {
        const uint8_t* p = at(o, size_t(n));
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v = v << 8 | p[msb ? i : n - 1 - i];
        return v;
    }
    uint32_t u16(size_t o) const { return uint32_t(number(o, 2, big)); }
    uint32_t u32(size_t o) const { return uint32_t(number(o, 4, big)); }

    std::vector<double> list(int tag) const {
        const auto it = tags.find(tag);
        if (it == tags.end()) return {};
        const Entry e = it->second;
        at(e.at, size_t(e.count) * width(e.type));
        std::vector<double> out(e.count);
        for (size_t i = 0; i < out.size(); ++i) {
            const size_t o = e.at + i * width(e.type);
            switch (e.type) {
                case 1: case 7: out[i] = bytes[o]; break;
                case 3: out[i] = u16(o); break;
                case 4: out[i] = u32(o); break;
                case 5: out[i] = double(u32(o)) / std::max(1u, u32(o + 4)); break;
                case 10: { const int32_t d = int32_t(u32(o + 4)); out[i] = double(int32_t(u32(o))) / (d ? d : 1); break; }
                default: bad("a value of an unknown type");
            }
        }
        return out;
    }
    double one(int tag, double otherwise) const {
        const auto v = list(tag);
        return v.empty() ? otherwise : v[0];
    }
    bool matrix(int tag, M3& m) const {
        const auto v = list(tag);
        if (v.size() != 9) return false;
        std::copy(v.begin(), v.end(), m.begin());
        return true;
    }
};

// Lens shading: how much light each part of the frame lost, per colour of the 2 x 2 Bayer cell.
struct Gains {
    int rows = 0, cols = 0;
    double top = 0, left = 0, stepY = 1, stepX = 1;
    std::vector<float> v;  // empty: no correction
};

// OpcodeList2's GainMap entries, always big-endian. Others are skipped: DngCreator writes only these there.
std::array<Gains, 4> shading(const Tiff& t) {
    std::array<Gains, 4> out;
    const auto it = t.tags.find(51009);
    if (it == t.tags.end()) return out;
    const size_t end = size_t(it->second.at) + it->second.count;
    const auto u = [&](size_t o) { return uint32_t(t.number(o, 4, true)); };
    const auto real = [&](size_t o) { double d; const uint64_t b = t.number(o, 8, true); std::memcpy(&d, &b, 8); return d; };
    size_t o = it->second.at;
    const uint32_t n = u(o);
    o += 4;
    for (uint32_t i = 0; i < n && o + 16 <= end; ++i) {
        const uint32_t id = u(o), size = u(o + 12);
        const size_t p = o + 16;
        o = p + size;
        if (id != 9 || size < 76) continue;
        const uint32_t top = u(p), left = u(p + 4), rowPitch = u(p + 24), colPitch = u(p + 28);
        Gains g;
        g.rows = int(u(p + 32)), g.cols = int(u(p + 36));
        g.stepY = real(p + 40), g.stepX = real(p + 48), g.top = real(p + 56), g.left = real(p + 64);
        const uint32_t planes = u(p + 72);
        if (g.rows < 1 || g.cols < 1 || g.rows > 1024 || g.cols > 1024 || planes != 1 || !(g.stepY > 0 || g.rows == 1) || !(g.stepX > 0 || g.cols == 1) ||
            size < 76 + 4 * uint64_t(g.rows) * uint64_t(g.cols)) bad("its lens shading map is damaged");
        g.v.resize(size_t(g.rows) * size_t(g.cols));
        for (size_t k = 0; k < g.v.size(); ++k) { const uint32_t b = u(p + 76 + 4 * k); std::memcpy(&g.v[k], &b, 4); }
        for (uint32_t y = 0; y < 2; ++y)  // a map covers the cells its corner and pitch reach
            for (uint32_t x = 0; x < 2; ++x)
                if ((rowPitch < 2 || top % 2 == y) && (colPitch < 2 || left % 2 == x)) out[y * 2 + x] = g;
    }
    return out;
}

// CIE 1960-based colour temperature of a white (McCamy).
double kelvin(const V3& xyz) {
    const double s = xyz[0] + xyz[1] + xyz[2], x = xyz[0] / s, y = xyz[1] / s, n = (x - .3320) / (.1858 - y);
    return std::clamp(((449 * n + 3525) * n + 6823.3) * n + 5520.33, 1500., 25000.);
}
double illuminant(int code) {  // EXIF LightSource
    switch (code) {
        case 3: case 17: return 2856;
        case 2: case 14: return 4230;
        case 4: case 20: return 5503;
        case 1: case 9: case 18: return 4874;
        case 22: return 7504;
        case 10: case 19: return 6774;
        case 23: return 5003;
        case 24: return 3200;
        default: return 6504;
    }
}

const V3 D50{.9642, 1, .8249};
const M3 XYZ_TO_SRGB{3.1338561, -1.6168667, -.4906146, -.9787684, 1.9161415, .0334540, .0719453, -.2289914, 1.4052427};  // from D50

// White-balanced camera values to linear sRGB, by the DNG specification's model.
M3 colour(const Tiff& t, const V3& neutral) {
    M3 cm[2], fm[2], cc[2];
    const bool two = t.matrix(50722, cm[1]);
    if (!t.matrix(50721, cm[0])) {
        if (!two) bad("it has no colour matrix");
        cm[0] = cm[1];
    }
    if (!two) cm[1] = cm[0];
    for (int i = 0; i < 2; ++i)
        if (!t.matrix(50723 + i, cc[i])) cc[i] = diagonal({1, 1, 1});
    bool forward = t.matrix(50964, fm[0]);
    if (!t.matrix(50965, fm[1])) fm[1] = fm[0];
    const double t1 = illuminant(int(t.one(50778, 21))), t2 = illuminant(int(t.one(50779, 21)));
    double w = .5;  // of the first set; mired between the two lights
    const auto mix = [&](const M3 (&m)[2]) { M3 o; for (int i = 0; i < 9; ++i) o[i] = w * m[0][i] + (1 - w) * m[1][i]; return o; };
    V3 white{};
    M3 toCamera{};
    for (int i = 0; i < 12; ++i) {
        toCamera = mix(cc) * mix(cm);
        white = inverse(toCamera) * neutral;
        w = !two || t1 == t2 ? 1 : std::clamp((1 / kelvin(white) - 1 / t2) / (1 / t1 - 1 / t2), 0., 1.);
    }
    M3 out;
    if (forward) {
        // The forward matrix takes values balanced for the reference camera.
        const M3 back = inverse(mix(cc));
        const V3 ref = back * neutral;
        out = mix(fm) * diagonal({1 / ref[0], 1 / ref[1], 1 / ref[2]}) * back * diagonal(neutral);
    } else {
        const M3 bradford{.8951, .2664, -.1614, -.7502, 1.7135, .0367, .0389, -.0685, 1.0296};
        const V3 from = bradford * white, to = bradford * D50;
        out = inverse(bradford) * diagonal({to[0] / from[0], to[1] / from[1], to[2] / from[2]}) * bradford * inverse(toCamera) * diagonal(neutral);
    }
    out = XYZ_TO_SRGB * out;
    for (int r = 0; r < 3; ++r) {  // white stays exactly neutral
        const double s = out[r * 3] + out[r * 3 + 1] + out[r * 3 + 2];
        if (!(s > .05)) bad("its colours make no sense");
        for (int c = 0; c < 3; ++c) out[r * 3 + c] /= s;
    }
    return out;
}
}  // namespace

Image readDng(const std::string& path, double zoom, int width, int height) {
    if (!(zoom >= 1 && zoom <= 100) || width < 1 || height < 1) throw std::invalid_argument("Bad photo size");
    Tiff t(path);
    const int stride = int(t.one(256, 0)), rows = int(t.one(257, 0));
    if (t.one(262, 0) != 32803 || t.one(259, 1) != 1 || t.one(258, 0) != 16 || t.one(277, 1) != 1) bad("this kind of DNG is not supported");
    if (stride < 16 || rows < 16 || stride > 20000 || rows > 20000) bad("its size makes no sense");
    const auto cfa = t.list(33422), strips = t.list(273);
    if (cfa.size() != 4 || strips.empty()) bad("its colour filter is not supported");
    int channel[4], seen[3] = {};
    for (int i = 0; i < 4; ++i) {
        channel[i] = int(cfa[size_t(i)]);
        if (channel[i] < 0 || channel[i] > 2) bad("its colour filter is not supported");
        ++seen[channel[i]];
    }
    if (seen[0] != 1 || seen[1] != 2 || seen[2] != 1 || (channel[0] == 1) != (channel[3] == 1)) bad("its colour filter is not supported");
    const int perStrip = int(std::clamp(t.one(278, rows), 1., double(rows)));
    if (strips.size() < size_t((rows + perStrip - 1) / perStrip)) bad("the file is cut short");
    for (int y = 0; y < rows; y += perStrip)
        t.at(size_t(strips[size_t(y / perStrip)]), size_t(std::min(perStrip, rows - y)) * size_t(stride) * 2);

    auto level = t.list(50714);
    if (level.size() != 4) level.assign(4, level.empty() ? 0. : level[0]);
    const double full = t.one(50717, 65535);
    const auto shot = t.list(50728);
    if (shot.size() != 3 || !(std::min({shot[0], shot[1], shot[2]}) > 0)) bad("it has no white balance");
    const double most = std::max({shot[0], shot[1], shot[2]});
    const V3 neutral{shot[0] / most, shot[1] / most, shot[2] / most};
    const M3 m = colour(t, neutral);
    const auto gains = shading(t);
    float black[4], scale[4], balance[3];
    for (int c = 0; c < 3; ++c) balance[c] = float(1 / neutral[size_t(c)]);
    for (int i = 0; i < 4; ++i) {
        if (!(full > level[size_t(i)])) bad("its black level makes no sense");
        black[i] = float(level[size_t(i)]), scale[i] = float(1 / (full - level[size_t(i)]));
    }

    // The part that sees light; some sensors deliver masked rows around it. The filter pattern, the black levels
    // and the shading maps count from its corner.
    const auto area = t.list(50829);
    int top = 0, left = 0, tall = rows, wide = stride;
    if (area.size() == 4) {
        if (!(area[0] >= 0 && area[1] >= 0 && area[2] <= rows && area[3] <= stride && area[2] - area[0] >= 16 && area[3] - area[1] >= 16))
            bad("its size makes no sense");
        top = int(area[0]), left = int(area[1]), tall = int(area[2]) - top, wide = int(area[3]) - left;
    }

    // The part to keep, on whole Bayer cells, with the shape of the result.
    double cw = wide / zoom, ch = tall / zoom;
    if (cw * height > ch * width) cw = ch * width / height; else ch = cw * height / width;
    const int w = std::clamp(int(std::lround(cw / 2)) * 2, 8, wide / 2 * 2), h = std::clamp(int(std::lround(ch / 2)) * 2, 8, tall / 2 * 2);
    const int x0 = (wide - w) / 4 * 2, y0 = (tall - h) / 4 * 2;

    // Balanced sensor values, with a two-pixel border mirrored so that its colours stay in step.
    const int b = 2, pw = w + 2 * b;
    std::vector<float> flat(size_t(pw) * size_t(h + 2 * b));
    std::vector<uint8_t> hot(size_t(w) * size_t(h));  // how near full scale the sensor was, before any gain
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < h; ++y) {
        const int sy = y + y0;
        const size_t line = size_t(strips[size_t((sy + top) / perStrip)]) + (size_t((sy + top) % perStrip) * size_t(stride) + size_t(left)) * 2;
        const uint8_t* p = &t.bytes[0] + line;
        float* out = &flat[size_t(y + b) * size_t(pw) + b];
        for (int x = 0; x < w; ++x) {
            const int sx = x + x0, cell = (sy & 1) * 2 + (sx & 1);
            const uint8_t* q = p + 2 * size_t(sx);
            const float raw = float(t.big ? q[0] << 8 | q[1] : q[1] << 8 | q[0]);
            float v = (raw - black[cell]) * scale[cell];  // may be below 0: noise around black must average to black
            hot[size_t(y) * size_t(w) + size_t(x)] = uint8_t(std::clamp(v, 0.f, 1.f) * 255 + .5f);
            const Gains& g = gains[size_t(cell)];
            if (!g.v.empty()) {
                const double gy = std::clamp(((sy + .5) / tall - g.top) / (g.rows > 1 ? g.stepY : 1), 0., double(g.rows - 1));
                const double gx = std::clamp(((sx + .5) / wide - g.left) / (g.cols > 1 ? g.stepX : 1), 0., double(g.cols - 1));
                const int iy = std::min(int(gy), std::max(0, g.rows - 2)), ix = std::min(int(gx), std::max(0, g.cols - 2));
                const float fy = float(gy - iy), fx = float(gx - ix);
                const float* a = &g.v[size_t(iy) * size_t(g.cols) + size_t(ix)];
                const float* c = g.rows > 1 ? a + g.cols : a;
                const int r = g.cols > 1;
                v *= (a[0] * (1 - fx) + a[r] * fx) * (1 - fy) + (c[0] * (1 - fx) + c[r] * fx) * fy;
            }
            out[x] = std::min(v, 1e3f) * balance[channel[cell]];
        }
        for (int x = 1; x <= b; ++x) out[-x] = out[x], out[w - 1 + x] = out[w - 1 - x];
    }
    for (int y = 1; y <= b; ++y) {
        std::copy_n(&flat[size_t(b + y) * size_t(pw)], pw, &flat[size_t(b - y) * size_t(pw)]);
        std::copy_n(&flat[size_t(b + h - 1 - y) * size_t(pw)], pw, &flat[size_t(b + h - 1 + y) * size_t(pw)]);
    }

    t.bytes = {};

    // Malvar, He and Cutler's demosaic: bilinear, corrected by the detail of the colour measured at each pixel.
    // Each row is brought to the result's width at once: 12 MP in full colour would take 150 MB.
    const std::vector<float> across = resizeTable(w, width, false), down = resizeTable(h, height, false);
    const auto taps = [](const std::vector<float>& table, int out, int i) {  // first source pixel, how many, their weights
        struct { int from, count; const float* k; } o{int(table[size_t(1 + 2 * i)]), int(table[size_t(2 + 2 * i)]),
                                                       &table[1 + 2 * size_t(out) + size_t(i) * size_t(table[0])]};
        return o;
    };
    std::vector<float> narrow(size_t(width) * size_t(h) * 3);
    float k[9];
    for (int i = 0; i < 9; ++i) k[i] = float(m[size_t(i)]);
#pragma omp parallel
    {
    std::vector<float> row(size_t(w) * 3);
#pragma omp for schedule(guided)
    for (int y = 0; y < h; ++y) {
        const float* p = &flat[size_t(y + b) * size_t(pw) + b];
        const int s = pw;
        for (int x = 0; x < w; ++x, ++p) {
            const int cell = ((y + y0) & 1) * 2 + ((x + x0) & 1), here = channel[cell];
            const float c = p[0], n1 = p[-s] + p[s], e1 = p[-1] + p[1], n2 = p[-2 * s] + p[2 * s], e2 = p[-2] + p[2];
            const float d = p[-s - 1] + p[-s + 1] + p[s - 1] + p[s + 1];
            float v[3];
            v[here] = c;
            if (here == 1) {
                const int across = channel[cell ^ 1];  // the colour beside this green; the other is above and below
                v[across] = (5 * c + 4 * e1 - e2 - d + .5f * n2) / 8;
                v[2 - across] = (5 * c + 4 * n1 - n2 - d + .5f * e2) / 8;
            } else {
                v[1] = (4 * c + 2 * (n1 + e1) - n2 - e2) / 8;
                v[2 - here] = (6 * c + 2 * d - 1.5f * (n2 + e2)) / 8;
            }
            // Where the sensor was full its colour is unknown: fade to neutral, or white skies turn pink.
            int most8 = 0;
            for (int yy = std::max(0, y - 1); yy <= std::min(h - 1, y + 1); ++yy)
                for (int xx = std::max(0, x - 1); xx <= std::min(w - 1, x + 1); ++xx) most8 = std::max(most8, int(hot[size_t(yy) * size_t(w) + size_t(xx)]));
            if (most8 > 235) {
                const float a = float(most8 - 235) / 20, grey = (v[0] + v[1] + v[2]) / 3;
                for (float& q : v) q += (grey - q) * a;
            }
            float* o = &row[3 * size_t(x)];
            for (int r = 0; r < 3; ++r) o[r] = k[r * 3] * v[0] + k[r * 3 + 1] * v[1] + k[r * 3 + 2] * v[2];
        }
        float* o = &narrow[3 * size_t(y) * size_t(width)];
        for (int x = 0; x < width; ++x, o += 3) {
            const auto a = taps(across, width, x);
            for (int i = 0; i < a.count; ++i)
                for (int c = 0; c < 3; ++c) o[c] += row[3 * size_t(a.from + i) + size_t(c)] * a.k[i];
        }
    }
    }
    flat = {}, hot = {};
    Image rgb(width, height);
    const size_t line = 3 * size_t(width);
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < height; ++y) {
        const auto a = taps(down, height, y);
        float* o = &rgb.data[size_t(y) * line];
        for (int i = 0; i < a.count; ++i) {
            const float* from = &narrow[size_t(a.from + i) * line];
            for (size_t x = 0; x < line; ++x) o[x] += from[x] * a.k[i];
        }
    }
    return rgb;
}

Image orient(Image in, int orientation) {
    if (orientation < 2 || orientation > 8) return in;
    const int w = in.width, h = in.height;
    const bool turned = orientation >= 5;
    Image out(turned ? h : w, turned ? w : h);
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            int sx = turned ? y : x, sy = turned ? x : y;
            if (orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8) sx = w - 1 - sx;
            if (orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7) sy = h - 1 - sy;
            std::copy_n(&in.data[3 * (size_t(sy) * size_t(w) + size_t(sx))], 3, &out.data[3 * (size_t(y) * size_t(out.width) + size_t(x))]);
        }
    return out;
}

namespace {
constexpr float KNEE = .5f;  // linear; above it highlights roll off
// Straight up to the knee, then bends so that `white` arrives exactly at 1 (extended Reinhard).
float roll(float v, float white) {
    if (white <= 1 || v <= KNEE) return std::min(v, 1.f);
    const float s = (std::min(v, white) - KNEE) / (1 - KNEE), top = (white - KNEE) / (1 - KNEE);
    return KNEE + (1 - KNEE) * s * (1 + s / (top * top)) / (1 + s);
}
float luma(const float* p) { return .2126f * p[0] + .7152f * p[1] + .0722f * p[2]; }
}  // namespace

void toneLike(Image& linear, const uint8_t* like, size_t stride, double stops) {
    // Average brightness as the eye sees it, on every fourth pixel each way.
    double want = 0;
    std::vector<float> y;
    for (int j = 0; j < linear.height; j += 4)
        for (int i = 0; i < linear.width; i += 4) {
            const uint8_t* q = like + size_t(j) * stride + 4 * size_t(i);
            const float rgb[3] = {::linear(q[0] / 255.f), ::linear(q[1] / 255.f), ::linear(q[2] / 255.f)};
            want += display(luma(rgb));
            y.push_back(luma(&linear.data[3 * (size_t(j) * size_t(linear.width) + size_t(i))]));
        }
    want /= double(y.size());
    // The brightest light in the picture, but for a few sparks, becomes white. It is above 1 where green was full
    // and red and blue were not.
    auto peak = y.begin() + std::ptrdiff_t(double(y.size() - 1) * .999);
    std::nth_element(y.begin(), peak, y.end());
    const float white = *peak;
    double lo = -1, hi = 6;  // stops
    for (int step = 0; step < 14; ++step) {
        const double mid = (lo + hi) / 2;
        const float gain = float(std::exp2(mid));
        double got = 0;
        for (float v : y) got += display(roll(v * gain, white * gain));
        (got / double(y.size()) < want ? lo : hi) = mid;
    }
    const float gain = float(std::exp2((lo + hi) / 2 + stops));
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < linear.data.size(); ++i) linear.data[i] = display(roll(linear.data[i] * gain, white * gain));
}
