#include "dng.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <libraw/libraw.h>
#include <memory>
#include <sys/mman.h>
#include <sys/stat.h>
#include <vector>

namespace {
using film::Bytes, film::eachRow;

// By the name in Windows' own letters there: LibRaw doesn't find any others by a plain one.
int openRaw(LibRaw &raw, const std::string &path) { return raw.open_file(std::filesystem::path(path).c_str()); }

bool save(const std::string &path, const std::vector<const Bytes *> &parts) {
    FILE *f = fopen(path.c_str(), "wb"); if (!f) return false;
    bool ok = true; for (auto *p : parts) ok &= fwrite(p->data(), 1, p->size(), f) == p->size();
    return (fclose(f) == 0) && ok;
}

// ---- writing

// One piece after the other, and room for the picture behind them.
void join(Bytes &out, const std::vector<const Bytes *> &parts, size_t picture) {
    size_t n = picture, at = 0; for (auto *p : parts) n += p->size();
    out.resize(n); for (auto *p : parts) memcpy(&out[at], p->data(), p->size()), at += p->size();
}

struct Tags {
    struct Tag { uint16_t id, type; uint32_t count; Bytes data; };
    std::vector<Tag> all;
    template <class T> void put(uint16_t id, uint16_t type, uint32_t count, const std::vector<T> &v) {
        Tag t{id, type, count, Bytes(v.size() * sizeof(T))}; memcpy(t.data.data(), v.data(), t.data.size()); all.push_back(t);
    }
    void bytes(uint16_t id, std::vector<uint8_t> v) { put(id, 1, v.size(), v); }
    void text(uint16_t id, std::string s) { s.push_back(0); put(id, 2, s.size(), std::vector<char>(s.begin(), s.end())); }
    void shorts(uint16_t id, std::vector<uint16_t> v) { put(id, 3, v.size(), v); }
    void longs(uint16_t id, std::vector<uint32_t> v) { put(id, 4, v.size(), v); }
    void fractions(uint16_t id, std::vector<double> v, bool sign = false) {
        std::vector<int32_t> r; for (double x : v) { r.push_back((int32_t)std::lround(x * 1e6)); r.push_back(1000000); }
        put(id, sign ? 10 : 5, v.size(), r);
    }
    Bytes at(uint32_t start) {                                     // the directory followed by its longer values
        std::stable_sort(all.begin(), all.end(), [](auto &a, auto &b) { return a.id < b.id; });
        Bytes d, more; uint32_t far = start + 2 + 12 * all.size() + 4;
        auto add = [](Bytes &b, const void *p, size_t n) { b.insert(b.end(), (const uint8_t *)p, (const uint8_t *)p + n); };
        uint16_t n = all.size(); add(d, &n, 2);
        for (auto &t : all) {
            add(d, &t.id, 2); add(d, &t.type, 2); add(d, &t.count, 4);
            if (t.data.size() <= 4) { Bytes v = t.data; v.resize(4, 0); add(d, v.data(), 4); }
            else { uint32_t o = far + more.size(); add(d, &o, 4); add(more, t.data.data(), t.data.size()); if (more.size() & 1) more.push_back(0); }
        }
        uint32_t none = 0; add(d, &none, 4); add(d, more.data(), more.size()); return d;
    }
};

// ---- the few tags of a DNG that say what its colours mean

struct Dng {
    Bytes b; bool big = false;
    uint32_t get(size_t o, int n) const { uint32_t v = 0; for (int k = 0; k < n; k++) v |= (uint32_t)b[o + k] << 8 * (big ? n - 1 - k : k); return v; }
    void set(size_t o, uint32_t v) { for (int k = 0; k < 4; k++) b[o + k] = v >> 8 * (big ? 3 - k : k); }
    bool load(const std::string &path, size_t most = 0) {
        std::ifstream f(path, std::ios::binary); if (!f) return false;
        if (most) { b.resize(most); f.read((char *)b.data(), most); b.resize(f.gcount()); } else { f.seekg(0, std::ios::end); b.resize(std::max<std::streamoff>(f.tellg(), 0)); f.seekg(0); f.read((char *)b.data(), b.size()); b.resize(f.gcount()); }
        if (b.size() < 8 || (memcmp(b.data(), "II*\0", 4) && memcmp(b.data(), "MM\0*", 4))) return false;
        big = b[0] == 'M'; return true;
    }
    size_t find(int id, int *type = nullptr) const {               // where the first directory keeps this tag's value
        size_t d = get(4, 4); if (d + 2 > b.size()) return 0;
        static const int size[14] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4};
        for (int k = 0, n = get(d, 2); k < n; k++) {
            size_t e = d + 2 + 12 * k; if (e + 12 > b.size()) return 0;
            if ((int)get(e, 2) != id) continue;
            int t = get(e + 2, 2); if (t < 1 || t > 13) return 0;
            size_t bytes = (size_t)size[t] * get(e + 4, 4), at = bytes <= 4 ? e + 8 : get(e + 8, 4);
            if (type) *type = t;
            return at + bytes <= b.size() ? at : 0;
        }
        return 0;
    }
    bool fractions(int id, int n, double *v) const {
        int t = 0; size_t o = find(id, &t); if (!o || (t != 5 && t != 10)) return false;
        for (int k = 0; k < n; k++) { uint32_t p = get(o + 8 * k, 4), q = get(o + 8 * k + 4, 4); if (!q) return false; v[k] = t == 10 ? (double)(int32_t)p / (int32_t)q : (double)p / q; }
        return true;
    }
    // Matrices made for numbers that are already white-balanced give 1,1,1 for white. With unbalanced numbers, everything turns green.
    bool wrong(double (&m)[9], double (&white)[3]) const {
        if (!fractions(50721, 9, m) || !fractions(50728, 3, white) || !(white[1] > 0)) return false;
        size_t o = find(50778); int light = o ? get(o, 2) : 0;
        const double w[3] = {light == 17 ? 1.0985 : light == 23 ? .9642 : .9505, 1, light == 17 ? .3558 : light == 23 ? .8251 : 1.089};
        for (int i = 0; i < 3; i++) if (std::abs(m[3 * i] * w[0] + m[3 * i + 1] * w[1] + m[3 * i + 2] * w[2] - 1) > .05) return false;
        for (double &x : white) if (!(x > 0)) return false;
        const double g = white[1]; for (double &x : white) x /= g;
        return std::abs(white[0] - 1) > .15 || std::abs(white[2] - 1) > .15;
    }
};
}

Original lookAt(const std::string &path) {
    auto raw = std::make_unique<LibRaw>(); if (openRaw(*raw, path)) return Original::unreadable;
    if (!raw->imgdata.idata.dng_version) return Original::otherRaw;
    Dng d; double m[9], w[3]; return d.load(path, 4 << 20) && d.wrong(m, w) ? Original::wrongColour : Original::dng;
}

std::string repairColour(const std::string &dng, Bytes &out) {
    Dng d; double m[9], w[3]; if (!d.load(dng) || !d.wrong(m, w)) return "This DNG's colour tags need no repair.";
    for (int id : {50721, 50722}) if (size_t o = d.find(id))      // both the same: the as-shot white belongs to one light only
        for (int k = 0; k < 9; k++) { d.set(o + 8 * k, (uint32_t)(int32_t)std::lround(m[k] * w[k / 3] * 1e5)); d.set(o + 8 * k + 4, 100000); }
    out = std::move(d.b); return "";
}

std::string wrapAsDng(const std::string &path, Bytes &out) {
    auto raw = std::make_unique<LibRaw>(); int e = openRaw(*raw, path); if (!e) e = raw->unpack();
    if (e) return std::string("Cannot read this RAW file: ") + libraw_strerror(e);
    auto &d = raw->imgdata; auto &c = d.color; auto &s = d.sizes;
    if (!d.rawdata.raw_image || d.idata.colors != 3 || d.idata.filters < 1000) return "Choose a sensor RAW original with a Bayer sensor.";
    if (!(std::abs(c.cam_xyz[0][0]) + std::abs(c.cam_xyz[0][1]) > 0)) return "No colour matrix is known for this camera.";
    const uint32_t w = s.width, h = s.height; Tags t, x;
    std::vector<uint8_t> cfa; std::vector<uint32_t> black;
    for (int r = 0; r < 2; r++) for (int q = 0; q < 2; q++) {
        int k = raw->COLOR(r, q); cfa.push_back(k == 3 ? 1 : k); uint32_t v = c.black + c.cblack[k];
        if (c.cblack[4] && c.cblack[5]) v += c.cblack[6 + r % c.cblack[4] * c.cblack[5] + q % c.cblack[5]];
        black.push_back(v);
    }
    std::vector<double> m; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) m.push_back(c.cam_xyz[i][j]);
    const float *a = c.cam_mul; const bool known = a[0] > 0 && a[1] > 0 && a[2] > 0;
    t.longs(254, {0}); t.longs(256, {w}); t.longs(257, {h}); t.shorts(258, {16}); t.shorts(259, {1}); t.shorts(262, {32803});
    t.text(271, d.idata.make); t.text(272, d.idata.model); t.longs(273, {0});
    t.shorts(274, {(uint16_t)(s.flip == 3 ? 3 : s.flip == 5 ? 8 : s.flip == 6 ? 6 : 1)}); t.shorts(277, {1}); t.longs(278, {h}); t.longs(279, {w * h * 2}); t.shorts(284, {1});
    t.shorts(33421, {2, 2}); t.bytes(33422, cfa); t.longs(34665, {0});
    t.bytes(50706, {1, 4, 0, 0}); t.bytes(50707, {1, 1, 0, 0}); t.text(50708, std::string(d.idata.make) + " " + d.idata.model);
    t.bytes(50710, {0, 1, 2}); t.shorts(50711, {1}); t.shorts(50713, {2, 2}); t.longs(50714, black); t.longs(50717, {c.maximum});
    t.fractions(50721, m, true); if (known) t.fractions(50728, {a[1] / a[0], 1, a[1] / a[2]}); t.shorts(50778, {21});
    x.shorts(34855, {(uint16_t)std::clamp(d.other.iso_speed, 0.f, 65535.f)});
    // header, directory, Exif directory, picture; the sizes don't depend on the offsets, so a first pass finds those
    Bytes head = {'I', 'I', 42, 0, 8, 0, 0, 0}, dir = t.at(8); const uint32_t exif = 8 + dir.size(); Bytes ex = x.at(exif); const uint32_t data = (exif + ex.size() + 15) / 16 * 16;
    for (auto &g : t.all) { if (g.id == 273) memcpy(g.data.data(), &data, 4); if (g.id == 34665) memcpy(g.data.data(), &exif, 4); }
    dir = t.at(8); ex.resize(data - exif, 0);
    join(out, {&head, &dir, &ex}, (size_t)w * h * 2);
    eachRow(h, [&](int y, int) { memcpy(&out[data + (size_t)y * w * 2], (const char *)d.rawdata.raw_image + (size_t)(y + s.top_margin) * s.raw_pitch + s.left_margin * 2, w * 2); });
    return "";
}

// A picture without a sensor: linear sRGB as the camera's colours, each pixel keeping the one a Bayer sensor would. `kelvin`
// is the light that reads as white in it, `most` the value where the sensor is full. A "LIGHT2" has those numbers already.
std::string lightAsDng(const std::string &light, Bytes &out, double unknown) {
    FILE *f = fopen(light.c_str(), "rb"); if (!f) return "Cannot open " + light;
    int kind = 0, w = 0, h = 0; double kelvin = 0, most = 0; char line[128] = {}; struct stat about{};
    bool ok = fgets(line, sizeof line, f) && sscanf(line, "LIGHT%d %d %d %lf %lf", &kind, &w, &h, &kelvin, &most) == 5 && (kind == 1 || kind == 2) && w > 0 && h > 0 && (int64_t)w * h <= 400000000 && most > 0 && !fstat(fileno(f), &about);
    const size_t start = ok ? ftello(f) : 0, size = start + (size_t)w * h * (kind == 1 ? 12 : 2); ok = ok && (uint64_t)about.st_size >= size;
    void *const file = ok ? mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fileno(f), 0) : MAP_FAILED; fclose(f);
    if (file == MAP_FAILED) return "This is not a picture of light.";
    const auto close = [size](void *p) { munmap(p, size); }; const std::unique_ptr<void, decltype(close)> open(file, close); const char *const v = (const char *)file + start;
    if (!(kelvin >= 1667 && kelvin <= 25000)) kelvin = unknown;
    // white of that light on the Planckian locus (Kim et al. 2002), then Bradford from there to D65 and to linear sRGB
    const double t = 1000 / kelvin, x = kelvin <= 4000 ? ((-.2661239 * t - .2343589) * t + .8776956) * t + .179910 : ((-3.0258469 * t + 2.1070379) * t + .2226347) * t + .240390;
    const double y = kelvin <= 2222 ? ((-1.1063814 * x - 1.34811020) * x + 2.18555832) * x - .20219683 : kelvin <= 4000 ? ((-.9549476 * x - 1.37418593) * x + 2.09137015) * x - .16748867 : ((3.0817580 * x - 5.87338670) * x + 3.75112997) * x - .37001483;
    const double from[3] = {x / y, 1, (1 - x - y) / y}, to[3] = {.95047, 1, 1.08883};
    const double B[3][3] = {{.8951, .2664, -.1614}, {-.7502, 1.7135, .0367}, {.0389, -.0685, 1.0296}}, I[3][3] = {{.9869929, -.1470543, .1599627}, {.4323053, .5183603, .0492912}, {-.0085287, .0400428, .9684867}};
    const double R[3][3] = {{3.2404542, -1.5371385, -.4985314}, {-.9692660, 1.8760108, .0415560}, {.0556434, -.2040259, 1.0572252}};
    std::vector<double> m(9);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) for (int l = 0; l < 3; l++) {
        double a = 0, b = 0; for (int q = 0; q < 3; q++) a += B[l][q] * from[q], b += B[l][q] * to[q];
        m[3 * i + j] += R[i][k] * I[k][l] * (b / a) * B[l][j];
    }
    Tags d; const uint32_t W = w, H = h;
    d.longs(254, {0}); d.longs(256, {W}); d.longs(257, {H}); d.shorts(258, {16}); d.shorts(259, {1}); d.shorts(262, {32803}); d.text(271, "Light"); d.text(272, "Light"); d.longs(273, {0});
    d.shorts(274, {1}); d.shorts(277, {1}); d.longs(278, {H}); d.longs(279, {W * H * 2}); d.shorts(284, {1}); d.shorts(33421, {2, 2}); d.bytes(33422, {0, 1, 1, 2});
    d.bytes(50706, {1, 4, 0, 0}); d.bytes(50707, {1, 1, 0, 0}); d.text(50708, "Light"); d.bytes(50710, {0, 1, 2}); d.shorts(50711, {1}); d.shorts(50713, {2, 2}); d.longs(50714, {0, 0, 0, 0}); d.longs(50717, {65535});
    d.fractions(50721, m, true); d.fractions(50728, {1, 1, 1}); d.shorts(50778, {21});
    Bytes head = {'I', 'I', 42, 0, 8, 0, 0, 0}, dir = d.at(8); const uint32_t data = (8 + dir.size() + 15) / 16 * 16;
    for (auto &g : d.all) if (g.id == 273) memcpy(g.data.data(), &data, 4);
    dir = d.at(8); dir.resize(data - 8, 0); join(out, {&head, &dir}, (size_t)w * h * 2);
    eachRow(h, [&](int j, int) {
        if (kind == 2) { memcpy(&out[data + (size_t)j * w * 2], v + (size_t)j * w * 2, (size_t)w * 2); return; }
        for (int i = 0; i < w; i++) {
            float x; memcpy(&x, v + (((size_t)j * w + i) * 3 + (j & 1) + (i & 1)) * 4, 4);
            const uint16_t q = lightNumber(x, most); memcpy(&out[data + ((size_t)j * w + i) * 2], &q, 2);
        }
    });
    return "";
}

std::string smallDng(const Raw &from, const std::string &out) {
    auto raw = std::make_unique<LibRaw>(); int e = from.made.empty() ? openRaw(*raw, from.path) : raw->open_buffer(from.made.data(), from.made.size()); if (!e) e = raw->unpack();
    if (e) return std::string("Cannot read this RAW file: ") + libraw_strerror(e);
    auto &d = raw->imgdata; auto &c = d.color; auto &s = d.sizes;
    if (!d.rawdata.raw_image || d.idata.colors != 3 || d.idata.filters < 1000) return "Choose a sensor RAW original with a Bayer sensor.";
    const int k = std::max(1, (int)std::lround(std::max(s.width, s.height) / 1300.)), w = s.width / (2 * k) * 2, h = s.height / (2 * k) * 2; if (w < 2 || h < 2) return "This photo is too small.";
    Tags t, x; std::vector<uint8_t> cfa; double black[4];
    for (int r = 0; r < 2; r++) for (int q = 0; q < 2; q++) {
        int j = raw->COLOR(r, q); cfa.push_back(j == 3 ? 1 : j); black[2 * r + q] = c.black + c.cblack[j];
        if (c.cblack[4] && c.cblack[5]) black[2 * r + q] += c.cblack[6 + r % c.cblack[4] * c.cblack[5] + q % c.cblack[5]];
    }
    const double most = c.dng_levels.dng_whitelevel[0] > 0 && d.idata.dng_version ? c.dng_levels.dng_whitelevel[0] : c.maximum;
    // pixel (2a+q, 2b+r) is the mean of the k x k pixels of its colour in its square of 2k x 2k; black taken off, 0..60000
    std::vector<uint16_t> px((size_t)w * h);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        const int q = i & 1, r = j & 1; uint64_t sum = 0;
        for (int v = 0; v < k; v++) for (int u = 0; u < k; u++) sum += *(const uint16_t *)((const char *)d.rawdata.raw_image + (size_t)(s.top_margin + j / 2 * 2 * k + 2 * v + r) * s.raw_pitch + (s.left_margin + i / 2 * 2 * k + 2 * u + q) * 2);
        px[(size_t)j * w + i] = (uint16_t)(std::clamp(((double)sum / (k * k) - black[2 * r + q]) / (most - black[2 * r + q]), 0., 1.) * 60000 + .5);
    }
    const uint32_t W = w, H = h; const float *a = c.cam_mul;
    t.longs(254, {0}); t.longs(256, {W}); t.longs(257, {H}); t.shorts(258, {16}); t.shorts(259, {1}); t.shorts(262, {32803}); t.text(271, d.idata.make); t.text(272, d.idata.model); t.longs(273, {0});
    t.shorts(274, {(uint16_t)(s.flip == 3 ? 3 : s.flip == 5 ? 8 : s.flip == 6 ? 6 : 1)}); t.shorts(277, {1}); t.longs(278, {H}); t.longs(279, {W * H * 2}); t.shorts(284, {1}); t.shorts(33421, {2, 2}); t.bytes(33422, cfa); t.longs(34665, {0});
    t.bytes(50706, {1, 4, 0, 0}); t.bytes(50707, {1, 1, 0, 0}); t.text(50708, std::string(d.idata.make) + " " + d.idata.model); t.bytes(50710, {0, 1, 2}); t.shorts(50711, {1}); t.shorts(50713, {2, 2}); t.longs(50714, {0, 0, 0, 0}); t.longs(50717, {60000});
    if (a[0] > 0 && a[1] > 0 && a[2] > 0) t.fractions(50728, {a[1] / a[0], 1, a[1] / a[2]});
    auto nine = [](auto &m, double *v) { double all = 0; for (int i = 0; i < 9; i++) all += std::abs(v[i] = m[i / 3][i % 3]); return all > 0; };
    double m[9]; bool any = false;
    if (d.idata.dng_version) for (int i = 0; i < 2; i++) {
        auto &g = c.dng_color[i]; if (!nine(g.colormatrix, m)) continue;
        any = true; t.fractions(50721 + i, std::vector<double>(m, m + 9), true); t.shorts(50778 + i, {(uint16_t)g.illuminant});
        if (nine(g.calibration, m)) t.fractions(50723 + i, std::vector<double>(m, m + 9), true);
    }
    if (any) { std::vector<double> b; for (int i = 0; i < 3; i++) b.push_back(c.dng_levels.analogbalance[i]); if (b[0] > 0 && b[1] > 0 && b[2] > 0) t.fractions(50727, b); }
    else { if (!nine(c.cam_xyz, m)) return "No colour matrix is known for this camera."; t.fractions(50721, std::vector<double>(m, m + 9), true); t.shorts(50778, {21}); }
    if (std::abs(c.dng_levels.baseline_exposure) <= 10 && d.idata.dng_version) t.fractions(50730, {c.dng_levels.baseline_exposure}, true);
    x.shorts(34855, {(uint16_t)std::clamp(d.other.iso_speed, 0.f, 65535.f)});
    Bytes head = {'I', 'I', 42, 0, 8, 0, 0, 0}, dir = t.at(8); const uint32_t exif = 8 + dir.size(); Bytes ex = x.at(exif); const uint32_t data = (exif + ex.size() + 15) / 16 * 16;
    for (auto &g : t.all) { if (g.id == 273) memcpy(g.data.data(), &data, 4); if (g.id == 34665) memcpy(g.data.data(), &exif, 4); }
    dir = t.at(8); ex.resize(data - exif, 0); Bytes all(px.size() * 2); memcpy(all.data(), px.data(), all.size());
    return save(out, {&head, &dir, &ex, &all}) ? "" : "Cannot write " + out;
}
