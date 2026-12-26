// From a DNG's sensor numbers to the light that fell on it: upright linear sRGB with RAW white = 1.
// LibRaw opens and unpacks the file. Everything after that is written out here, because the last bit depends on the order of
// operations and on where a multiplication and an addition are rounded once (std::fma).
#include "film.h"
#include "memory.h"
#include "rows.h"
#include <array>
#include <bit>
#include <climits>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <libraw/libraw.h>
#include <memory>
#include <optional>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace film {
namespace {
const char *const oddPattern = "Unsupported sensor color pattern. Choose an original with a Bayer pattern of red, green and blue.";
const char *const notBayer = "Choose a sensor RAW original in Bayer DNG format.", *const damaged = "Incomplete or damaged DNG. Download the original and try again.";

// ---- the file's own directories

struct Contents {
    const uint8_t *p = nullptr; size_t n = 0; bool big = false;
    uint32_t get(uint64_t o, int size) const {
        if (o > n || n - o < (size_t)size) throw Error(damaged);
        uint32_t v = 0; for (int k = 0; k < size; k++) v |= uint32_t(p[o + k]) << 8 * (big ? size - 1 - k : k);
        return v;
    }
};

struct Directory {
    Contents file; int seen = 0; uint32_t width = 0, height = 0; bool pixels = false;      // pixels: the main picture is already RGB
    uint64_t lens = 0;                                                                  // OpcodeList3 of the main picture's directory; the first directory's does not count
    bool planes = false;                                                                // CFAPlaneColor gives the numbers in CFAPattern another meaning than red, green, blue or blue, green, red
    uint32_t picture = 0;                                                               // where the main picture's directory begins

    Directory(const uint8_t *p, size_t n) : file{p, n} {
        if (n < 8 || !((p[0] == 'I' && p[1] == 'I') || (p[0] == 'M' && p[1] == 'M'))) throw Error(notBayer);
        file.big = p[0] == 'M'; if (file.get(2, 2) != 42) throw Error(notBayer);
    }
    void read() {
        visit(file.get(4, 4));
        if (pixels) throw Error("Choose the original Bayer DNG. This file already contains RGB pixels.");
        if (!width) throw Error(notBayer);
    }
    uint32_t count(uint64_t entry) const { return file.get(entry + 4, 4); }
    uint32_t value(uint64_t entry, uint32_t k) const {
        const uint32_t type = file.get(entry + 2, 2), n = count(entry); const int size = type == 1 ? 1 : type == 3 ? 2 : type == 4 || type == 13 ? 4 : 0;
        if (!size || k >= n) throw Error(damaged);
        return file.get((uint64_t(n) * size > 4 ? file.get(entry + 8, 4) : entry + 8) + uint64_t(k) * size, size);
    }
    void visit(uint32_t at) {
        while (at) {
            if (++seen > 32) throw Error(damaged);
            const uint32_t n = file.get(at, 2); if (uint64_t(at) + 2 + 12ull * n + 4 > file.n) throw Error(damaged);
            uint32_t subfile = 0, w = 0, h = 0, bits = 0, packing = 1, kind = 0, samples = 1, format = 1; uint64_t offsets = 0, lengths = 0, inner = 0, cells = 0, pattern = 0, plane = 0, opcodes = 0;
            for (uint32_t k = 0; k < n; k++) {
                const uint64_t e = uint64_t(at) + 2 + 12ull * k;
                switch (file.get(e, 2)) {
                    case 254: subfile = value(e, 0); break;
                    case 256: w = value(e, 0); break;
                    case 257: h = value(e, 0); break;
                    case 258: bits = value(e, 0); break;
                    case 259: packing = value(e, 0); break;
                    case 262: kind = value(e, 0); break;
                    case 277: samples = value(e, 0); break;
                    case 339: format = value(e, 0); break;
                    case 273: case 324: offsets = e; break;
                    case 279: case 325: lengths = e; break;
                    case 330: inner = e; break;
                    case 33421: cells = e; break;
                    case 33422: pattern = e; break;
                    case 50710: plane = e; break;
                    case 51022: opcodes = e; break;
                }
            }
            if (!subfile && kind == 34892) pixels = true;
            if (!subfile && kind == 32803) {
                if (width) throw Error("Multiple RAW images in one file are unsupported.");
                picture = at; if (plane) { const uint32_t c = file.get(plane + 8, 1) << 16 | file.get(plane + 9, 1) << 8 | file.get(plane + 10, 1); planes = count(plane) != 3 || (c != 0x000102 && c != 0x020100); }
                sensor(w, h, bits, packing, samples, format, offsets, lengths, cells, pattern); width = w; height = h; lens = opcodes;
            }
            if (inner) { const uint32_t m = count(inner); if (m > 32) throw Error(damaged); for (uint32_t k = 0; k < m; k++) visit(value(inner, k)); }
            at = file.get(uint64_t(at) + 2 + 12ull * n, 4);
        }
    }
    void sensor(uint32_t w, uint32_t h, uint32_t bits, uint32_t packing, uint32_t samples, uint32_t format, uint64_t offsets, uint64_t lengths, uint64_t cells, uint64_t pattern) const {
        if (samples != 1 || format != 1 || bits < 8 || bits > 16 || !cells || count(cells) != 2 || value(cells, 0) != 2 || value(cells, 1) != 2 || !pattern || count(pattern) != 4) throw Error(notBayer);
        uint32_t order = 0; for (int k = 0; k < 4; k++) { const uint32_t c = value(pattern, k); if (c > 2) throw Error(notBayer); order = order << 4 | c; }
        if (order != 0x0112 && order != 0x1021 && order != 0x1201 && order != 0x2110) throw Error(notBayer);
        if (packing != 1 && packing != 7) throw Error("Unsupported RAW compression. Choose a lossless Bayer DNG.");
        if (!offsets || !lengths) throw Error(damaged);
        const uint32_t parts = count(offsets); if (!parts || parts != count(lengths) || parts > 1000000) throw Error(damaged);
        uint64_t total = 0;
        for (uint32_t k = 0; k < parts; k++) { const uint64_t from = value(offsets, k), n = value(lengths, k); if (!from || !n || from + n > file.n) throw Error(damaged); total += n; }
        if (w < 32 || h < 32 || w > 32768 || h > 32768 || (packing == 1 && total < (uint64_t(w) * bits + 7) / 8 * h)) throw Error(damaged);
    }
};

// The black levels a DNG states: BlackLevel, its repeating cells and the means of BlackLevelDeltaH and BlackLevelDeltaV. Versions of LibRaw disagree
// on deltas (0.21 wraps around below zero, 0.22 on ARM stops at zero), so a file with deltas is read here. Without deltas LibRaw's numbers stay.
struct Levels {
    struct Own { uint32_t at = 0, black = 0, rows = 0, columns = 0; bool given = false, deltas = false; std::vector<uint32_t> cell; };
    Contents file; std::vector<Own> each; uint32_t rows = 0, columns = 0;      // one per directory, in the order LibRaw meets them; the size of the cells carries over to the next directory

    explicit Levels(const Contents &b) : file(b) { for (uint32_t at = file.get(4, 4); at;) { visit(at); at = file.get(uint64_t(at) + 2 + 12ull * file.get(at, 2), 4); } }

    static uint32_t level(double v) { return !(v > 0) ? 0 : v >= 4294967295. ? 4294967295u : (uint32_t)v; }        // never below zero
    // One number of a tag, whatever its type. Behind the end of the file every bit is one, and a single byte is -1.
    double number(uint64_t o, int type) const {
        const auto get = [&](uint64_t at, int size) { uint32_t v = 0; for (int k = 0; k < size; k++) v |= uint32_t(at + k < file.n ? file.p[at + k] : 255) << 8 * (file.big ? size - 1 - k : k); return v; };
        const uint32_t a = get(o, type == 3 || type == 8 ? 2 : type == 4 || type == 5 || (type >= 9 && type <= 12) ? 4 : 1), b = type == 5 || type == 10 || type == 12 ? get(o + 4, 4) : 0;
        switch (type) {
            case 5: return a / (b ? (double)b : 1.);
            case 8: return (int16_t)a;
            case 9: return (int32_t)a;
            case 10: return (int32_t)a / (b ? (double)(int32_t)b : 1.);
            case 11: return std::bit_cast<float>(a);
            case 12: return std::bit_cast<double>(file.big ? uint64_t(a) << 32 | b : uint64_t(b) << 32 | a);
            case 3: case 4: return a;
            default: return o < file.n ? (double)a : -1;
        }
    }
    void visit(uint32_t at) {
        if (each.size() >= 32) throw Error(damaged);
        const size_t own = each.size(); each.emplace_back().at = at; const uint32_t n = file.get(at, 2);
        for (uint32_t k = 0; k < n; k++) {
            const uint64_t e = uint64_t(at) + 2 + 12ull * k; const int tag = file.get(e, 2), type = file.get(e + 2, 2); const uint32_t count = file.get(e + 4, 4);
            if (tag != 330 && (tag < 50713 || tag > 50716)) continue;
            static constexpr int sizes[] = {1, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4}; const int size = type < 14 ? sizes[type] : 1;
            const uint64_t from = uint64_t(count) * size > 4 ? file.get(e + 8, 4) : e + 8; if (count > 8 && from + count > 2 * file.n) continue;
            const auto v = [&](uint32_t i) { return number(from + uint64_t(i) * (type == 13 ? 1 : size), type); };     // a type it does not know is read byte by byte
            if (tag == 330) { for (uint32_t i = 0; i < std::min(count, 32u); i++) visit(file.get(from + 4 * i, 4)); continue; }
            Own &o = each[own];
            if (tag == 50713) { rows = (uint32_t)number(from, 3); columns = (uint32_t)number(from + 2, 3); if (rows * columns > 4096) rows = columns = 1; o.rows = rows; o.columns = columns; o.given = true; }
            else if (tag == 50714) {
                const uint32_t cells = rows * columns;
                if (cells <= 1 && count == 1) { o.black = level((float)v(0)); o.given = true; }
                else if (cells <= count) { o.cell.resize(cells); for (uint32_t i = 0; i < cells; i++) o.cell[i] = level((float)v(i)); o.black = 0; o.given = true; }
            } else if (count) { double sum = 0; for (uint32_t i = 0; i < std::min(count, 65536u); i++) sum += v(i); o.black += level(sum / count + .5); o.given = o.deltas = true; }
        }
    }
    // The directory of the picture speaks if it says anything about black, otherwise the first one.
    void apply(uint32_t picture, libraw_colordata_t &c) const {
        const Own *o = nullptr; for (const Own &d : each) if (d.at == picture && d.given) o = &d;
        if (!o && each.size() && each[0].given) o = &each[0];
        if (!o || !o->deltas) return;
        c.black = o->black; std::fill(std::begin(c.cblack), std::end(c.cblack), 0); c.cblack[4] = o->rows; c.cblack[5] = o->columns; std::copy(o->cell.begin(), o->cell.end(), c.cblack + 6);
    }
};

struct Mapped {
    const uint8_t *p = nullptr; size_t n = 0;
    Mapped(int fd, size_t size) : n(size) { void *m = mmap(nullptr, n, PROT_READ, MAP_PRIVATE, fd, 0); if (m != MAP_FAILED) p = (const uint8_t *)m; }
    ~Mapped() { if (p) munmap((void *)p, n); }
    Mapped(const Mapped &) = delete;
};

// LibRaw takes the numbers of an uncompressed DNG one by one. If they lie there as 16 bits each, several threads copy them instead.
class Reader : public LibRaw {
    Contents file;
    void copy() { const size_t row = 2 * size_t(imgdata.sizes.raw_width); eachRow(imgdata.sizes.raw_height, [&](int y, int) { memcpy((uint8_t *)imgdata.rawdata.raw_image + y * row, file.p + libraw_internal_data.unpacker_data.data_offset + y * row, row); }); }
public:
    int open(const Contents &f) { file = f; return open_buffer(f.p, f.n); }
    int unpack() {
        libraw_decoder_info_t how{}; const auto &u = libraw_internal_data.unpacker_data; const uint64_t size = 2 * uint64_t(imgdata.sizes.raw_width) * imgdata.sizes.raw_height; bool plain = true;
        if (std::endian::native == std::endian::little && !get_decoder_info(&how) && how.decoder_name && !strcmp(how.decoder_name, "packed_dng_load_raw()") && u.tile_length >= INT_MAX && u.tiff_bps == 16 && u.tiff_samples == 1 && u.order == 0x4949
            && imgdata.sizes.raw_width >= imgdata.sizes.width + imgdata.sizes.left_margin && imgdata.idata.filters && u.data_offset > 0 && (uint64_t)u.data_offset <= file.n && size <= file.n - (uint64_t)u.data_offset) {
            for (int i = 0; i < 65536; i++) plain &= imgdata.color.curve[i] == i;
            if (plain) load_raw = static_cast<void (LibRaw::*)()>(&Reader::copy);
        }
        return LibRaw::unpack();
    }
    bool wrong() const { return libraw_internal_data.unpacker_data.data_error; }
    bool rawColour() const { return libraw_internal_data.internal_output_params.raw_color; }
};
}

// A DNG that is open and unpacked. The test and the light share it: both steps take longer than what they do with the numbers.
struct Opened { std::optional<Mapped> map; Contents file; std::unique_ptr<Reader> raw; std::optional<Directory> list; };

namespace {
// The file's bytes, wherever they are.
void find(const Raw &from, Opened &o) {
    if (!from.made.empty()) { o.file = {from.made.data(), from.made.size()}; return; }
    const int fd = open(from.path.c_str(), O_RDONLY); if (fd < 0) return;
    struct stat about{}; if (!fstat(fd, &about) && about.st_size > 0) { o.map.emplace(fd, about.st_size); if (o.map->p) o.file = {o.map->p, o.map->n}; }
    close(fd);
}

// ---- colour

struct V3 { float x, y, z; float operator[](int k) const { return k == 0 ? x : k == 1 ? y : z; } };
struct M3 { V3 row[3]; float at(int i, int j) const { return row[i][j]; } };
V3 operator/(V3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
float dot(V3 a, V3 b) { return a.z * b.z + (a.x * b.x + a.y * b.y); }
V3 cross(V3 a, V3 b) { return {std::fma(-a.z, b.y, a.y * b.z), std::fma(-a.x, b.z, a.z * b.x), std::fma(-a.y, b.x, a.x * b.y)}; }
V3 operator*(const M3 &m, V3 v) { return {dot(m.row[0], v), dot(m.row[1], v), dot(m.row[2], v)}; }
M3 operator*(const M3 &a, const M3 &b) {
    M3 o; for (int i = 0; i < 3; i++) { float r[3]; for (int j = 0; j < 3; j++) r[j] = dot(a.row[i], {b.at(0, j), b.at(1, j), b.at(2, j)}); o.row[i] = {r[0], r[1], r[2]}; } return o;
}
M3 diagonal(V3 d) { return {{{d.x, 0, 0}, {0, d.y, 0}, {0, 0, d.z}}}; }
float determinant(const M3 &m) { return dot(m.row[0], cross(m.row[1], m.row[2])); }
bool solid(float det) { return std::isfinite(det) && !(std::fabs(det) < 1e-6f); }
constexpr V3 LUMA = {.2126f, .7152f, .0722f};

// Camera numbers to linear sRGB for the light the film expects: `gain` puts its white at equal numbers, `out` turns them into sRGB.
struct Colour { V3 gain; M3 out; };

std::optional<Colour> colourOf(const libraw_colordata_t &c, bool tungsten) {
    auto kelvin = [](int illuminant) -> float {
        switch (illuminant) { case 3: case 17: return 2856; case 18: return 4874; case 19: return 6774; case 20: return 5503; case 9: case 21: return 6504; case 22: return 7504; case 23: return 5003; default: return 0; } };
    const auto &one = c.dng_color[0], &two = c.dng_color[1]; const float warm = kelvin(one.illuminant), cool = kelvin(two.illuminant);
    auto blend = [](float a, float b, float t) { return t == 0 ? a : std::fma(b - a, t, a); };
    auto matrix = [&](float t) { M3 m; for (int i = 0; i < 3; i++) { float r[3]; for (int j = 0; j < 3; j++) r[j] = blend(one.colormatrix[i][j], two.colormatrix[i][j], t); m.row[i] = {r[0], r[1], r[2]}; } return m; };
    float t = 0;
    if (warm != 0 && cool != 0 && warm != cool && solid(determinant(matrix(1)))) {
        const float target = 1 / (tungsten ? 3200.f : 5500.f), from = 1 / warm; t = std::fmin((target - from) / (1 / cool - from), 1.f); if (t < 0) t = 0; }

    float balance[3]; bool none = true; for (int k = 0; k < 3; k++) { balance[k] = c.dng_levels.analogbalance[k]; none &= balance[k] == 0; }
    if (none) balance[0] = balance[1] = balance[2] = 1;
    for (float b : balance) if (!(b > .01f && b < 16)) return {};
    auto calibration = [](const libraw_dng_color_t &d) {
        const auto &m = d.calibration; if (m[0][0] == 0 && m[1][1] == 0 && m[2][2] == 0) return diagonal({1, 1, 1});
        return M3{{{m[0][0], m[0][1], m[0][2]}, {m[1][0], m[1][1], m[1][2]}, {m[2][0], m[2][1], m[2][2]}}}; };
    M3 own = calibration(one); { const M3 b = calibration(two); for (int i = 0; i < 3; i++) own.row[i] = {blend(own.at(i, 0), b.at(i, 0), t), blend(own.at(i, 1), b.at(i, 1), t), blend(own.at(i, 2), b.at(i, 2), t)}; }
    const M3 camera = diagonal({balance[0], balance[1], balance[2]}) * own * matrix(t);
    const float det = determinant(camera); if (!solid(det)) return {};

    const V3 white = tungsten ? V3{1.0582f, 1, .4341f} : V3{.9706f, 1, .9522f}, neutral = camera * white; float most = 0;
    for (int k = 0; k < 3; k++) { if (!(neutral[k] > .01f && neutral[k] < 16)) return {}; most = std::max(most, neutral[k]); }
    Colour o; o.gain = {most / neutral.x, most / neutral.y, most / neutral.z};
    for (int k = 0; k < 3; k++) if (!(o.gain[k] > .01f && o.gain[k] < 16)) return {};

    // Bradford adaptation from that white to the one of sRGB, and from cones to sRGB
    constexpr M3 cones = {{{.8951f, .2664f, -.1614f}, {-.7502f, 1.7135f, .0367f}, {.0389f, -.0685f, 1.0296f}}};
    constexpr M3 display = {{{2.5380435f, -1.29327691f, -.0402364731f}, {-.146003619f, 1.11664832f, -.022329051f}, {-.0422989875f, -.071607247f, 1.0227524f}}};
    const V3 seen = cones * white, adapt = {.941428542f / seen.x * most, 1.04041755f / seen.y * most, 1.08953273f / seen.z * most};
    const V3 a = cross(camera.row[1], camera.row[2]) / det, b = cross(camera.row[2], camera.row[0]) / det, d = cross(camera.row[0], camera.row[1]) / det;
    o.out = display * diagonal(adapt) * cones * M3{{{a.x, b.x, d.x}, {a.y, b.y, d.y}, {a.z, b.z, d.z}}};
    for (auto &r : o.out.row) for (int k = 0; k < 3; k++) if (!(std::fabs(r[k]) < 32)) return {};
    return o;
}

// ---- lens: DNG opcode 3 (FixVignetteRadial) of OpcodeList3, always big-endian

struct Vignette { float k[5] = {}, cx = 0, cy = 0, scale = 0; };        // scale = 1 / (distance to the farthest corner)^2; 0: no correction

Vignette vignetteOf(const uint8_t *p, size_t n, int w, int h, int flip) {
    if (w < 1 || h < 1 || !p || n < 4) return {};
    auto word = [&](size_t o) { return uint32_t(p[o]) << 24 | p[o + 1] << 16 | p[o + 2] << 8 | p[o + 3]; };
    auto number = [&](size_t o) { return std::bit_cast<double>(uint64_t(word(o)) << 32 | word(o + 4)); };
    const uint32_t count = word(0); if (count > (n - 4) >> 4) return {};
    Vignette v; size_t o = 4;
    for (uint32_t i = 0; i < count; i++) {
        if (n - o < 16) return {};
        const uint32_t kind = word(o), version = word(o + 4), size = word(o + 12); o += 16; if (size > n - o) return {};
        if (kind == 3) {
            if (size != 56 || v.scale != 0 || version != 0x01030000) return {};
            for (int k = 0; k < 5; k++) { const double d = number(o + 8 * k); if (!(std::fabs(d) <= 1024)) return {}; v.k[k] = (float)d; }
            double x = number(o + 40), y = number(o + 48); if (!(x >= 0 && x <= 1 && y >= 0 && y <= 1)) return {};
            if (flip & 1) x = 1 - x;
            if (flip & 2) y = 1 - y;
            if (flip & 4) std::swap(x, y);
            v.cx = (float)(x * w); v.cy = (float)(y * h);
            const float a = std::max((float)w - v.cx, v.cx), b = std::max((float)h - v.cy, v.cy); v.scale = 1 / std::fma(a, a, b * b);
        }
        o += size;
    }
    return o == n ? v : Vignette{};
}

// ---- sensor numbers

uint16_t clip(int v) { return (uint16_t)std::clamp(v, 0, 65535); }

using Numbers = std::vector<uint16_t, Uncleared<uint16_t>>;

struct Sensor {
    int w = 0, h = 0; uint32_t filters = 0; Numbers px;   // one number per pixel, 0 = black, 65535 = white
    int colour(int y, int x) const { return filters >> (((y << 1 & 14) | (x & 1)) << 1) & 3; }      // 0 red, 1 green, 2 blue, 3 the green of the blue rows
};

// Green on every other pixel, red and blue in rows of their own: the only patterns the demosaic step below is written for.
bool bayer(uint32_t filters) {
    const auto at = [&](int y, int x) { const int c = filters >> ((y << 1 | x) << 1) & 3; return c == 3 ? 1 : c; }; const int g = at(0, 0) == 1 ? 0 : 1;
    for (int y = 0; y < 8; y++) if (at(y, y + g & 1) != 1 || at(y, y + g + 1 & 1) != at(y & 1, y + g + 1 & 1) || at(y, y + g + 1 & 1) == 1) return false;
    return at(0, g ^ 1) != at(1, g);
}

struct Black {
    int channel[4]; int rows = 0, columns = 0; std::vector<int> cell; int common = 0;               // channel holds the common part too

    Black(const libraw_colordata_t &c, uint32_t filters) {
        int base = (int)c.black; for (int k = 0; k < 4; k++) channel[k] = (int)c.cblack[k];
        const int r = (int)c.cblack[4], q = (int)c.cblack[5];
        if (r > 0 && q > 0) {
            if (r <= 2 && q <= 2) for (int k = 0; k < 4; k++) channel[filters >> 2 * k & 3] += (int)c.cblack[6 + k / 2 % r * q + k % 2 % q];
            else { rows = r; columns = q; cell.assign(c.cblack + 6, c.cblack + 6 + r * q); }
        }
        int least = *std::min_element(channel, channel + 4); for (int &v : channel) v -= least;
        base += least;
        if (rows) { least = *std::min_element(cell.begin(), cell.end()); bool flat = true; for (int &v : cell) flat &= (v -= least) == 0; base += least; if (flat) rows = columns = 0; }
        for (int &v : channel) v += base;
        common = base;
    }
};

// The grey world: how much each colour must grow for the squares of 8 pixels without a full one to be grey on average.
void greyWorld(const Sensor &s, uint32_t white, std::array<float, 4> &weight) {
    double light[4] = {}, count[4] = {};
    for (int top = 0; top < s.h; top += 8) for (int left = 0; left < s.w; left += 8) {
        unsigned sum[4] = {}, n[4] = {}; bool full = false;
        for (int y = top; y < std::min(top + 8, s.h) && !full; y++) for (int x = left; x < std::min(left + 8, s.w) && !full; x++) { const int v = s.px[size_t(y) * s.w + x], c = s.colour(y, x); full = v > (int)white - 25; sum[c] += v; n[c]++; }
        if (!full) for (int c = 0; c < 4; c++) { light[c] += sum[c]; count[c] += n[c]; }
    }
    for (int c = 0; c < 4; c++) if (light[c] != 0) weight[c] = (float)(count[c] / light[c]);
}

// The largest weight becomes 1.
void levelled(std::array<float, 4> &weight) {
    if (weight[1] == 0) weight[1] = 1;
    if (weight[3] == 0) weight[3] = weight[1];
    const float most = *std::max_element(weight.begin(), weight.end()); if (most > .00001f) for (float &v : weight) v /= most;
}

// `weight`: white balance, changed to the one used; `grey` asks for the grey world's. `trim`: take the picture's own largest number for white if it is not below this part of white.
Sensor sensorOf(const libraw_data_t &d, std::array<float, 4> &weight, bool grey, float trim) {
    const auto &z = d.sizes; Sensor s{z.width, z.height, d.idata.filters, Numbers(size_t(z.width) * z.height)};
    const Black black(d.color, s.filters); const uint16_t *raw = d.rawdata.raw_image; const size_t pitch = z.raw_pitch / 2;
    const int rows = std::min<int>(z.raw_height - z.top_margin, s.h), columns = std::min<int>(z.raw_width - z.left_margin, s.w);
    std::vector<uint16_t> largest(std::max(s.h, 1));
    eachRow(s.h, [&](int y, int) {
        uint16_t *__restrict out = &s.px[size_t(y) * s.w], most = 0; if (y >= rows) { std::fill(out, out + s.w, 0); return; }
        const uint16_t *in = raw + pitch * (y + z.top_margin) + z.left_margin, even = (uint16_t)black.channel[s.colour(y, 0)], odd = (uint16_t)black.channel[s.colour(y, 1)];
        for (int x = 0; x < columns; x++) { const uint16_t b = x & 1 ? odd : even; out[x] = in[x] > b ? in[x] - b : 0; most = std::max(most, out[x]); }
        for (int x = columns; x < s.w; x++) out[x] = 0;
        largest[y] = most; });
    uint32_t white = d.color.maximum - (uint32_t)black.common; const uint16_t most = *std::max_element(largest.begin(), largest.end());
    if (trim > 0 && most && most < white && !(trim * (float)white >= (float)most)) white = most;
    if (grey) greyWorld(s, white, weight);
    levelled(weight);

    float scale[4] = {1, 1, 1, 1};
    if (white) for (int k = 0; k < 4; k++) scale[k] = weight[k] * 65535.f / (float)white;
    eachRow(s.h, [&](int y, int) {
        uint16_t *p = &s.px[size_t(y) * s.w]; const float f[2] = {scale[s.colour(y, 0)], scale[s.colour(y, 1)]};
        if (!black.rows) { for (int x = 0; x < s.w; x++) p[x] = clip((int)((float)p[x] * (x & 1 ? f[1] : f[0]))); return; }
        for (int x = 0; x < s.w; x++) if (p[x]) p[x] = clip((int)((float)(p[x] - black.cell[y % black.rows * black.columns + x % black.columns]) * f[x & 1])); });
    s.filters &= ~((s.filters & 0x55555555) << 1);                      // from here on both greens are 1
    return s;
}

// ---- the missing two colours of each pixel: Adaptive Homogeneity-Directed demosaicing (Hirakawa and Parks), as LibRaw does it.
// Green is guessed along the row and along the column, red and blue follow, and the guess whose neighbourhood looks more alike in CIELab wins.

struct Lab {
    float xyz[3][3]; std::vector<float> root = std::vector<float>(65536);
    explicit Lab(const float (&camera)[3][4]) {
        constexpr double toXyz[3][3] = {{.4124564, .3575761, .1804375}, {.2126729, .7151522, .072175}, {.0193339, .119192, .9503041}}; constexpr float white[3] = {.95047f, 1, 1.08883f};
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { xyz[i][j] = 0; for (int k = 0; k < 3; k++) xyz[i][j] += (float)(toXyz[i][k] * camera[k][j] / (double)white[i]); }
        for (int i = 0; i < 65536; i++) { const float r = (float)i / 65535.f; root[i] = r > .008856f ? std::pow(r, 1 / 3.f) : std::fma(r, 7.787f, 16 / 116.f); }
    }
    // Pixels from..to of one row, plane by plane. `work` has room for a row.
    void of(const uint16_t *const (&rgb)[3], int16_t *const (&lab)[3], int from, int to, std::vector<float> (&work)[3]) const {
        for (int i = 0; i < 3; i++) {
            const uint16_t *r = rgb[0], *g = rgb[1], *b = rgb[2]; float *__restrict f = work[i].data(); const float *m = xyz[i], x = m[0], y = m[1], z = m[2]; int at[64];
            for (int s = from; s < to; s += 64) {
                const int n = std::min(64, to - s);
                for (int k = 0; k < n; k++) at[k] = std::clamp((int)std::fma(z, (float)b[s + k], std::fma(y, (float)g[s + k], std::fma(x, (float)r[s + k], .5f))), 0, 65535);
                for (int k = 0; k < n; k++) f[s + k] = root[at[k]];
            }
        }
        const float *x = work[0].data(), *y = work[1].data(), *z = work[2].data(); int16_t *__restrict l = lab[0], *__restrict a = lab[1], *__restrict b = lab[2];
        for (int k = from; k < to; k++) { l[k] = (int16_t)(int)(64 * std::fma(116.f, y[k], -16.f)); a[k] = (int16_t)(int)((x[k] - y[k]) * 32000.f); b[k] = (int16_t)(int)((y[k] - z[k]) * 12800.f); }
    }
};

constexpr int EDGE = 5, BAND = 64;      // the outer 5 pixels take the mean of their neighbours

struct Picture16 { int w, h; Numbers px[3]; };     // red, green and blue apart, so that a row of one of them is worked on many pixels at a time

void border(const Sensor &s, int y, int x, Picture16 &o) {
    unsigned sum[3] = {}, n[3] = {}; const size_t at = size_t(y) * s.w + x;
    for (int j = std::max(y - 1, 0); j <= std::min(y + 1, s.h - 1); j++) for (int i = std::max(x - 1, 0); i <= std::min(x + 1, s.w - 1); i++) { const int c = s.colour(j, i); sum[c] += s.px[size_t(j) * s.w + i]; n[c]++; }
    for (int c = 0; c < 3; c++) o.px[c][at] = n[c] ? sum[c] / n[c] : 0;
    o.px[s.colour(y, x)][at] = s.px[at];
}

// The last rows of both guesses, 0 along the row and 1 along the column: no more than the steps below look back, so that they stay in the cache.
struct Guess {
    static constexpr int kept = 8; int w = 0; std::vector<uint16_t> rgb[2][3]; std::vector<int16_t> lab[2][3]; std::vector<uint8_t> alike[2]; std::vector<float> work[3];
    void make(int width) {
        if (w == width) return;
        w = width; const size_t n = size_t(kept) * w; for (auto &v : work) v.resize(w);
        for (int d = 0; d < 2; d++) { alike[d].resize(n); for (int c = 0; c < 3; c++) rgb[d][c].resize(n), lab[d][c].resize(n); }
    }
    size_t at(int y) const { return size_t(y & kept - 1) * w; }
};

// The guesses of green in a row of the sensor; its own green stands at `green`, 0 or 1, and every second pixel from there.
void greenRow(const uint16_t *p, int w, int green, uint16_t *__restrict across, uint16_t *__restrict down) {
    const uint16_t *up = p - w, *up2 = up - w, *below = p + w, *below2 = below + w;
    const auto guess = [](int a, int own, int b, int far) { return (uint16_t)std::clamp(((a + own + b) * 2 - far) >> 2, std::min(a, b), std::max(a, b)); };
    #pragma clang loop vectorize(enable)
    for (int x = 2; x < w - 2; x++) {
        const int own = p[x]; const bool is = (x & 1) == green; const uint16_t a = guess(p[x - 1], own, p[x + 1], p[x - 2] + p[x + 2]), d = guess(up[x], own, below[x], up2[x] + below2[x]);
        across[x] = is ? p[x] : a; down[x] = is ? p[x] : d;
    }
}

// The two other colours: `mine` is the one that shares the row with green. up, q and below are the guessed greens of three rows.
void colourRow(const uint16_t *p, int w, int green, const uint16_t *up, const uint16_t *q, const uint16_t *below, uint16_t *__restrict mine, uint16_t *__restrict other) {
    const uint16_t *a = p - w, *b = p + w;
    for (int x = 3; x < w - 3; x++) {
        const bool is = (x & 1) == green; const int own = p[x];
        const uint16_t side = clip(own + ((p[x - 1] + p[x + 1] - q[x - 1] - q[x + 1]) >> 1)), tall = clip(own + ((a[x] + b[x] - up[x] - below[x]) >> 1));
        const uint16_t corners = clip(q[x] + ((a[x - 1] + a[x + 1] + b[x - 1] + b[x + 1] - up[x - 1] - up[x + 1] - below[x - 1] - below[x + 1] + 1) >> 2));
        mine[x] = is ? side : p[x]; other[x] = is ? tall : corners;
    }
}

// How many of the four neighbours look like the pixel, for both guesses.
void alikeRow(Guess &g, int y) {
    const int w = g.w; const int16_t *l[2][3], *a[2][3], *b[2][3]; for (int d = 0; d < 2; d++) for (int k = 0; k < 3; k++) { const size_t at = g.at(y - 1 + k); l[d][k] = &g.lab[d][0][at]; a[d][k] = &g.lab[d][1][at]; b[d][k] = &g.lab[d][2][at]; }
    uint8_t *__restrict across = &g.alike[0][g.at(y)], *__restrict down = &g.alike[1][g.at(y)];
    for (int x = 4; x < w - 4; x++) {
        unsigned light[2][4], hue[2][4];
        for (int d = 0; d < 2; d++) {
            const auto differ = [&](int k, int row, int at) { const unsigned u = unsigned(a[d][1][x] - a[d][row][at]), v = unsigned(b[d][1][x] - b[d][row][at]); light[d][k] = std::abs(l[d][1][x] - l[d][row][at]); hue[d][k] = u * u + v * v; };
            differ(0, 1, x - 1); differ(1, 1, x + 1); differ(2, 0, x); differ(3, 2, x);
        }
        const unsigned mostLight = std::min(std::max(light[0][0], light[0][1]), std::max(light[1][2], light[1][3])), mostHue = std::min(std::max(hue[0][0], hue[0][1]), std::max(hue[1][2], hue[1][3]));
        const auto count = [&](int d) { int n = 0; for (int k = 0; k < 4; k++) n += (light[d][k] <= mostLight) & (hue[d][k] <= mostHue); return (uint8_t)n; };
        across[x] = count(0); down[x] = count(1);
    }
}

void chooseRow(const Guess &g, int y, Picture16 &out) {
    const uint8_t *v[2][3]; for (int d = 0; d < 2; d++) for (int k = 0; k < 3; k++) v[d][k] = &g.alike[d][g.at(y - 1 + k)];
    const auto votes = [&](int d, int x) { int n = 0; for (int k = 0; k < 3; k++) n += v[d][k][x - 1] + v[d][k][x] + v[d][k][x + 1]; return n; };
    for (int c = 0; c < 3; c++) {
        const uint16_t *a = &g.rgb[0][c][g.at(y)], *b = &g.rgb[1][c][g.at(y)]; uint16_t *__restrict o = &out.px[c][size_t(y) * g.w];
        for (int x = EDGE; x < g.w - EDGE; x++) { const int across = votes(0, x), down = votes(1, x); const uint16_t mean = (a[x] + b[x]) >> 1; o[x] = across > down ? a[x] : down > across ? b[x] : mean; }
    }
}

Picture16 demosaic(const Sensor &s, const Lab &toLab) {
    const int w = s.w, h = s.h; Picture16 out{w, h, {}}; for (auto &c : out.px) c.resize(size_t(w) * h);
    std::vector<Guess> guesses(threadsFor((h + BAND - 1) / BAND));
    eachRow((h + BAND - 1) / BAND, [&](int band, int thread) {
        const int first = band * BAND, last = std::min(first + BAND, h);
        for (int y = first; y < last; y++) for (int x = 0; x < w; x++) { if (x == EDGE && y >= EDGE && y < h - EDGE && w > 2 * EDGE) x = w - EDGE; border(s, y, x, out); }
        const int from = std::max(first, EDGE), to = std::min(last, h - EDGE); if (from >= to || w <= 2 * EDGE) return;
        Guess &g = guesses[thread]; g.make(w);
        const auto green = [&](int y) { return s.colour(y, 0) == 1 ? 0 : 1; };
        for (int y = from - 3; y < to + 3; y++) {               // each step follows the one before as closely as it can: it needs that one's next row
            greenRow(&s.px[size_t(y) * w], w, green(y), &g.rgb[0][1][g.at(y)], &g.rgb[1][1][g.at(y)]);
            if (const int r = y - 1; r >= from - 2) for (int d = 0; d < 2; d++) {
                const size_t at = g.at(r); const int mine = s.colour(r, 1 - green(r)); auto &c = g.rgb[d];
                colourRow(&s.px[size_t(r) * w], w, green(r), &c[1][g.at(r - 1)], &c[1][at], &c[1][g.at(r + 1)], &c[mine][at], &c[2 - mine][at]);
                toLab.of({&c[0][at], &c[1][at], &c[2][at]}, {&g.lab[d][0][at], &g.lab[d][1][at], &g.lab[d][2][at]}, 3, w - 3, g.work);
            }
            if (y - 2 >= from - 1) alikeRow(g, y - 2);
            if (y - 3 >= from) chooseRow(g, y - 3, out);
        }
    });
    return out;
}

// DNG DefaultScale: rows or columns are repeated, not blended.
void widen(Picture16 &p, double aspect) {
    if (aspect == 1 || !(aspect > 0)) return;
    const bool tall = aspect < 1; const int w = tall ? p.w : (int)std::fma((double)p.w, aspect, .5), h = tall ? (int)((double)p.h / aspect + .5) : p.h; const double step = tall ? aspect : 1 / aspect;
    std::vector<int> from(tall ? h : w); double at = 0; for (int &f : from) { f = (int)at; at += step; }
    for (auto &c : p.px) {
        Numbers o(size_t(w) * h);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) o[size_t(y) * w + x] = c[tall ? size_t(from[y]) * p.w + x : size_t(y) * p.w + from[x]];
        c = std::move(o);
    }
    p.w = w; p.h = h;
}

// Where the upright pixel (x, y) stands in the sensor's own rows.
struct Upright {
    int w, h, flip, inW, inH;
    Upright(int inW, int inH, int flip) : w(flip & 4 ? inH : inW), h(flip & 4 ? inW : inH), flip(flip), inW(inW), inH(inH) {}
    size_t from(int x, int y) const { if (flip & 4) std::swap(x, y); if (flip & 2) y = inH - 1 - y; if (flip & 1) x = inW - 1 - x; return size_t(y) * inW + x; }
};

// ---- light

struct Look { Colour colour; Vignette lens; float noise, exposure; float whitest; };

// The light of one row. These loops do the same for every pixel and keep the colours apart, so that the compiler can take eight at a time;
// that changes no bit, since every number is still rounded by itself.
void lightRow(const uint16_t *const (&p)[3], const Look &look, int w, int y, float *const (&o)[3]) {
    const V3 g = look.colour.gain; const M3 m = look.colour.out; const Vignette v = look.lens; const bool shaded = v.scale != 0; const float whitest = look.whitest;
    const uint16_t *red = p[0], *green = p[1], *blue = p[2]; float *__restrict o0 = o[0], *__restrict o1 = o[1], *__restrict o2 = o[2];
    for (int x = 0; x < w; x++) {
        const float s0 = red[x] / 65535.f, s1 = green[x] / 65535.f, s2 = blue[x] / 65535.f, b0 = s0 * g.x, b1 = s1 * g.y, b2 = s2 * g.z;
        const float least = std::min(std::min(b0, b1), b2), most = std::max(std::max(b0, b1), b2), middle = b2 + (b0 + b1) - least - most;
        const auto follow = [&](float s, float b) { return std::fma(std::clamp((s + -.9f) * 12.5f, 0.f, 1.f), std::max(middle - b, 0.f), b); };       // a clipped channel follows the others
        const V3 c = {follow(s0, b0) / g.x, follow(s1, b1) / g.y, follow(s2, b2) / g.z}; V3 l; l.x = dot(m.row[0], c); l.y = dot(m.row[1], c); l.z = dot(m.row[2], c); float lens = 1;
        if (shaded) {
            const float dx = (float)x + .5f - v.cx, dy = (float)y + .5f - v.cy, r = v.scale * std::fma(dx, dx, dy * dy);
            const float k = std::fma(r, std::fma(r, std::fma(r, std::fma(r, v.k[4], v.k[3]), v.k[2]), v.k[1]), v.k[0]);
            lens = std::max(std::min(std::fma(r, k, 1.f), 8.f), .25f); l.x *= lens; l.y *= lens; l.z *= lens;
        }
        const float neutral = std::min(lens * most, whitest), burnt = std::clamp((std::min(std::min(s0, s1), s2) + -.75f) * 5, 0.f, 1.f);      // and where all are clipped the light is white
        o0[x] = std::fma(neutral - l.x, burnt, l.x); o1[x] = std::fma(neutral - l.y, burnt, l.y); o2[x] = std::fma(neutral - l.z, burnt, l.z);
    }
}

// One direction of the noise filter: neighbours count by how close their colour is, measured against the noise expected at this brightness.
// n: the five pixels of a row's first one, the pixel itself in the middle.
void smoothRow(const float *const (&n)[5][3], int w, float noise, float *const (&o)[3]) {
    float *__restrict o0 = o[0], *__restrict o1 = o[1], *__restrict o2 = o[2];
    for (int x = 0; x < w; x++) {
        const V3 c = {n[2][0][x], n[2][1][x], n[2][2][x]}; const float s2 = noise * (std::max(dot(c, LUMA), 0.f) + .006f); float weight[5]; V3 sum = c;
        const auto add = [&](int k) {
            const V3 v = {n[k][0][x], n[k][1][x], n[k][2][x]}, d = {v.x - c.x, v.y - c.y, v.z - c.z}; const float t = weight[k] = s2 / (s2 + dot({d.x * d.x, d.y * d.y, d.z * d.z}, LUMA));
            sum = {std::fma(t, v.x, sum.x), std::fma(t, v.y, sum.y), std::fma(t, v.z, sum.z)};
        };
        add(0); add(1); add(3); add(4);
        const V3 f = sum / (weight[0] + 1.f + weight[1] + weight[3] + weight[4]), d = {f.x - c.x, f.y - c.y, f.z - c.z}; const float keep = dot(d, LUMA) * .45f;
        o0[x] = c.x + d.x - keep; o1[x] = c.y + d.y - keep; o2[x] = c.z + d.z - keep;
    }
}

void liftRow(const float *const (&p)[3], int w, float exposure, Rgb *__restrict o) {
    const float *r = p[0], *g = p[1], *b = p[2]; const auto lift = [&](float v) { return std::max(v + -.005f, 0.f) * exposure; };
    for (int x = 0; x < w; x++) { o[x].r = lift(r[x]); o[x].g = lift(g[x]); o[x].b = lift(b[x]); o[x].a = 0; }
}

Field lightField(const Picture16 &p, const Upright &u, const Look &k) {
    const int w = u.w, h = u.h, bands = (h + BAND - 1) / BAND; Field out{w, h, cleared<Rgb>(size_t(w) * h)};
    constexpr int kept = 8; const size_t wide = w + 4;          // rows that are smoothed along; two pixels to spare at both ends
    struct Store { std::vector<float> rows, one; Numbers turned; }; std::vector<Store> stores(threadsFor(bands));
    eachRow(bands, [&](int band, int thread) {
        const int first = band * BAND, last = std::min(first + BAND, h), from = std::max(first - 2, 0), to = std::min(last + 2, h); auto &[rows, one, turned] = stores[thread]; rows.resize(3 * kept * wide); one.resize(6 * wide);
        if (u.flip) {                                           // upright rows; across the sensor's rows a few columns at a time, or each number would come from another line of memory
            turned.resize(3 * size_t(BAND + 4) * w); constexpr int step = 64;
            for (int c = 0; c < 3; c++) for (int left = 0; left < w; left += step) for (int y = from; y < to; y++) { uint16_t *o = &turned[(size_t(c) * (BAND + 4) + y - from) * w]; for (int x = left; x < std::min(left + step, w); x++) o[x] = p.px[c][u.from(x, y)]; }
        }
        const auto row = [&](int y, int c) { return &rows[(size_t(y & kept - 1) * 3 + c) * wide]; };
        for (int y = first, ready = from; y < last; y++) {
            for (; ready < std::min(y + 3, h); ready++) {
                const uint16_t *in[3]; for (int c = 0; c < 3; c++) in[c] = u.flip ? &turned[(size_t(c) * (BAND + 4) + ready - from) * w] : &p.px[c][size_t(ready) * w];
                float *const smoothed[3] = {row(ready, 0), row(ready, 1), row(ready, 2)}, *const plain[3] = {&one[2], &one[wide + 2], &one[2 * wide + 2]};
                if (k.noise == 0) { lightRow(in, k, w, ready, smoothed); continue; }
                lightRow(in, k, w, ready, plain); const float *near[5][3];
                for (int c = 0; c < 3; c++) { float *q = plain[c]; q[-2] = q[-1] = q[0]; q[w] = q[w + 1] = q[w - 1]; for (int i = 0; i < 5; i++) near[i][c] = q + i - 2; }
                smoothRow(near, w, k.noise, smoothed);
            }
            const float *near[5][3]; for (int i = 0; i < 5; i++) for (int c = 0; c < 3; c++) near[i][c] = row(std::clamp(y + i - 2, 0, h - 1), c);
            float *const line[3] = {&one[3 * wide], &one[4 * wide], &one[5 * wide]}; Rgb *o = &out.px[size_t(y) * w];
            if (k.noise != 0) smoothRow(near, w, k.noise, line), liftRow({line[0], line[1], line[2]}, w, k.exposure, o);
            else liftRow(near[2], w, k.exposure, o);
        }
    });
    return out;
}
}

Field loadScene(const Raw &from, bool tungsten, int cap, std::shared_ptr<Opened> ready) {
    auto o = ready ? std::move(ready) : std::make_shared<Opened>(); auto &list = o->list;      // the list: what the file itself says, where that decides
    if (!o->raw) {
        find(from, *o); o->raw = std::make_unique<Reader>(); auto &z = o->raw->imgdata.sizes; o->raw->imgdata.rawparams.max_raw_memory_mb = 512;
        if (from.made.empty()) o->raw->set_dataerror_handler([](void *name, const char *, auto at) {       // LibRaw's own words, which can't name the file here
            if (at < 0) fprintf(stderr, "%s: Unexpected end of file\n", (const char *)name); else fprintf(stderr, "%s: data corrupted at %lld\n", (const char *)name, (long long)at); }, (void *)from.path.c_str());
        if (!o->file.p || o->raw->open(o->file)) throw Error("Unsupported RAW file");
        if (size_t(z.raw_width) * z.raw_height > std::min<uint64_t>(2ull * (uint32_t)cap, 64000000)) throw Error("RAW original exceeds the memory limit");
        if (o->raw->unpack()) throw Error("Cannot unpack this RAW negative");
        if (!o->raw->imgdata.rawdata.raw_image || o->raw->imgdata.idata.colors != 3 || o->raw->imgdata.idata.filters < 1000) throw Error("Unsupported RAW color format");
        try { list.emplace(o->file.p, o->file.n); list->read(); Levels(list->file).apply(list->picture, o->raw->imgdata.color); } catch (const Error &) { list.reset(); }
    }
    auto &raw = o->raw; auto &d = raw->imgdata; auto &c = d.color;
    if (!bayer(d.idata.filters) || (list && list->planes)) throw Error(oddPattern);

    const auto colour = d.idata.dng_version ? colourOf(c, tungsten) : std::nullopt; std::array<float, 4> weight = {1, 1, 1, 1}; bool grey = false;
    if (!colour) {                                                      // a colour matrix nobody can use: LibRaw's own idea of the camera
        const V3 white = tungsten ? V3{1.061f, 1, .445f} : V3{.974f, 1, .957f}; float n[3]; bool sane = true;
        for (int i = 0; i < 3; i++) { n[i] = dot({c.cam_xyz[i][0], c.cam_xyz[i][1], c.cam_xyz[i][2]}, white); sane &= n[i] > .01f && n[i] < 10; }
        if (sane) weight = {1 / n[0], 1 / n[1], 1 / n[2], 1 / n[1]};
        else { grey = !(c.cam_mul[0] > .00001f); const float *own = !grey && c.cam_mul[2] > .00001f ? c.cam_mul : c.pre_mul; std::copy(own, own + 4, weight.begin()); }
    }
    const int flip = d.sizes.flip; const double aspect = d.sizes.pixel_aspect; const float iso = d.other.iso_speed, baseline = c.dng_levels.baseline_exposure;
    const float exposure = std::exp2(std::isfinite(baseline) && std::fabs(baseline) <= 10 ? baseline : 0.f);
    float camera[3][4]; memcpy(camera, c.rgb_cam, sizeof camera); const bool mix = !colour && !raw->rawColour();
    Picture16 p{d.sizes.width, d.sizes.height, {}};
    { Sensor s = sensorOf(d, weight, grey, colour ? 0 : .75f); raw.reset(); p = demosaic(s, Lab(camera)); }
    if (mix) eachRow(p.h, [&](int y, int) { for (size_t at = size_t(y) * p.w, end = at + p.w; at < end; at++) { const float r = p.px[0][at], g = p.px[1][at], b = p.px[2][at]; for (int i = 0; i < 3; i++) p.px[i][at] = clip((int)std::fma(camera[i][2], b, std::fma(camera[i][0], r, camera[i][1] * g))); } });
    widen(p, aspect);

    const Upright u(p.w, p.h, flip);
    if (std::min(u.w, u.h) < 32 || std::max(u.w, u.h) > 32768 || int64_t(u.w) * u.h > cap) throw Error("Frame exceeds the development limit. Select a smaller resolution or enable large frames.");
    if (!colour) {
        const float least = std::min({weight[0], weight[1], weight[2]}), scale = (least >= .0625f && least <= 1 ? 1 / least : 1) * exposure / 65535.f; Field out{u.w, u.h, cleared<Rgb>(size_t(u.w) * u.h)};
        eachRow(u.h, [&](int y, int) { for (int x = 0; x < u.w; x++) { const size_t i = u.from(x, y); out.px[size_t(y) * u.w + x] = {p.px[0][i] * scale, p.px[1][i] * scale, p.px[2][i] * scale, 0}; } });
        return out;
    }
    Look look{*colour, {}, std::isfinite(iso) && iso > 0 ? std::min(iso, 3200.f) * 2.5e-6f : 0, exposure, std::max({colour->gain.x, colour->gain.y, colour->gain.z})};
    if (list && list->lens) try { const uint64_t e = list->lens; const uint32_t n = list->count(e), at = n > 4 ? list->file.get(e + 8, 4) : uint32_t(e + 8); if (uint64_t(at) + n <= o->file.n) look.lens = vignetteOf(o->file.p + at, n, u.w, u.h, flip); } catch (const Error &) {}
    return lightField(p, u, look);
}

std::string checkRaw(const Raw &from, int cap, std::shared_ptr<Opened> &keep) {
    if (from.made.empty() && access(from.path.c_str(), R_OK)) return "cannot open the file";
    try {
        auto o = std::make_shared<Opened>(); struct stat about{}; const uint64_t size = from.made.empty() ? stat(from.path.c_str(), &about) ? 0 : about.st_size : from.made.size();
        if (size < 1 || size > 536870912) throw Error("Empty or oversized RAW file.");
        find(from, *o); if (!o->file.p) throw Error("Unable to read this original.");
        Directory &list = o->list.emplace(o->file.p, o->file.n); list.read(); const uint64_t pixels = uint64_t(list.width) * list.height;
        if (pixels > 52000000) throw Error("This RAW exceeds the 52 MP limit.");
        if ((int64_t)pixels > cap) throw Error(cap < 17000000 ? "Low memory. Close other apps and retry this RAW." : "Large RAW. Check Allow large frames and available memory.");
        o->raw = std::make_unique<Reader>(); auto &raw = o->raw; auto &d = raw->imgdata; auto &z = d.sizes; d.rawparams.max_raw_memory_mb = 512;
        if (raw->open(o->file) || !d.idata.dng_version) throw Error(notBayer);
        if (d.idata.raw_count != 1 || d.idata.colors != 3 || !d.idata.filters || d.idata.filters == 9 || z.raw_width != list.width || z.raw_height != list.height || z.width < 32 || z.height < 32
            || z.left_margin + z.width > z.raw_width || z.top_margin + z.height > z.raw_height || (unsigned)z.flip > 7) throw Error("Unsupported RAW layout or active area.");
        for (int i = 0; i < 3; i++) { const auto &r = d.color.dng_color[0].colormatrix[i]; const float sum = std::fabs(r[0]) + std::fabs(r[1]) + std::fabs(r[2]); if (!std::isfinite(sum) || !(sum >= .001f)) throw Error("Missing RAW color calibration."); }
        if (raw->unpack() || raw->wrong() || !d.rawdata.raw_image) throw Error(damaged);
        Levels(list.file).apply(list.picture, d.color);
        if (!d.color.maximum || d.color.black >= d.color.maximum) throw Error("Invalid sensor black or white level.");
        if (!bayer(d.idata.filters) || list.planes) throw Error(oddPattern);
        if (d.idata.filters >= 1000) keep = std::move(o);           // otherwise it is opened again, and refused in the words of that step
        return std::to_string(pixels);
    } catch (const Error &e) { return e.what(); } catch (...) { return "Unable to validate the RAW data."; }
}

// A smaller picture, Lanczos with three lobes: across, then down. The second pass counts from the bottom edge.
Field shrink(const Field &in, int longSide) {
    const int side = std::max(in.w, in.h); if (side <= longSide) return in;
    const float scale = (float)longSide / (float)side; const auto smaller = [&](int n) { return int((int64_t(n) * longSide + side - 1) / side); }; const int w = smaller(in.w), h = smaller(in.h);
    struct Reach { int first; std::vector<float> weight; };
    const auto reach = [&](float at, int n) {
        const float middle = (at + .5f) / scale - .5f, r = 3 / scale; const int lo = std::max((int)std::ceil(middle - r), 0), hi = std::min((int)std::floor(middle + r), n - 1); Reach o{lo, {}}; float sum = 0;
        const auto wave = [](float x) { return x == 0 ? 1.f : std::sin(x) / x; };
        for (int k = lo; k <= hi; k++) { const float x = ((float)k - middle) * scale * 3.14159274f; o.weight.push_back(wave(x) * wave(x / 3)); sum += o.weight.back(); }
        for (float &v : o.weight) v /= sum;
        return o; };
    std::vector<Reach> across(w), down(h); for (int x = 0; x < w; x++) across[x] = reach((float)x, in.w);
    for (int y = 0; y < h; y++) down[y] = reach(std::fma(scale, (float)in.h, -(float)h) + (float)y, in.h);
    std::vector<V3> middle(size_t(w) * in.h); Field out{w, h, {}}; out.px.resize(size_t(w) * h);
    const auto add = [](V3 s, float t, float r, float g, float b) { return V3{std::fma(t, r, s.x), std::fma(t, g, s.y), std::fma(t, b, s.z)}; };
    eachRow(in.h, [&](int y, int) { for (int x = 0; x < w; x++) { V3 s{}; const Rgb *p = &in.px[size_t(y) * in.w + across[x].first]; for (float t : across[x].weight) { s = add(s, t, p->r, p->g, p->b); p++; } middle[size_t(y) * w + x] = s; } });
    eachRow(h, [&](int y, int) { for (int x = 0; x < w; x++) { V3 s{}; const V3 *p = &middle[size_t(down[y].first) * w + x]; for (float t : down[y].weight) { s = add(s, t, p->x, p->y, p->z); p += w; } out.px[size_t(y) * w + x] = {std::max(s.x, 0.f), std::max(s.y, 0.f), std::max(s.z, 0.f), 0}; } });
    return out;
}
}
