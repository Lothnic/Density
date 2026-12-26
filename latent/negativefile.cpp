// File: header, one entry per tile (every level, largest first; rows of 256 x 256 tiles), CRC-32 of all that, then the
// tiles in the same order without gaps. Little-endian throughout.
//   header  "LATNEG\r\n", version, width, height, film, format, push, seed, emulsion, steps, tile side : uint32 each,
//           exposure, meter, kelvin : float64, crystals, developed, file size : uint64
//   entry   bytes, CRC-32 of those bytes : uint32
//   tile    zstd of cyan, magenta, yellow low bytes then the same high bytes. Each value is density * steps minus the
//           mean of its left and upper neighbours, zigzag. Grain is noise: longer searches and other predictors gain
//           nothing (measured, zstd 1 to 9 and zlib are within 1 %).
#include "negativefile.h"
#include "guest.h"
#include "disk.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <zlib.h>
#include <zstd.h>
#ifdef _OPENMP
#include <omp.h>
#endif

namespace fs = std::filesystem;

namespace latent {
namespace {
using Bytes = std::vector<uint8_t>;
constexpr char magic[] = "LATNEG\r\n";
constexpr uint32_t version = 1, steps = 256, side = 256;
constexpr int maxSide = 1 << 16;
constexpr size_t headerBytes = 8 + 10 * 4 + 6 * 8;

struct Entry { uint32_t bytes = 0, crc = 0; uint64_t at = 0; };
struct Header {
    NegativeInfo info;
    uint32_t steps = latent::steps, side = latent::side;
    uint64_t fileSize = 0;
    std::vector<Entry> tiles;
};

template <class T>
void put(Bytes& b, T v) {
    for (size_t i = 0; i < sizeof v; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
struct Reader {
    const uint8_t* p;
    template <class T>
    T get() {
        T v = 0;
        for (size_t i = 0; i < sizeof v; ++i) v |= T(*p++) << (8 * i);
        return v;
    }
    double real() { return std::bit_cast<double>(get<uint64_t>()); }
};
int team(size_t jobs) {  // idle threads would only spin, and hold up whoever needs the processor
#ifdef _OPENMP
    return int(std::min(jobs, size_t(omp_get_max_threads())));
#else
    return jobs ? 1 : 0;
#endif
}
uint32_t crc(const uint8_t* p, size_t n) { return uint32_t(crc32(0, p, uInt(n))); }

int across(int width, int level, uint32_t side) { return (levelSide(width, level) + int(side) - 1) / int(side); }
size_t tileCount(const NegativeInfo& n, uint32_t side) {
    size_t t = 0;
    for (int l = 0; l < levels(n); ++l) t += size_t(across(n.width, l, side)) * across(n.height, l, side);
    return t;
}

Bytes serialise(const Header& h) {
    Bytes b(magic, magic + 8);
    const Shot& s = h.info.shot;
    for (uint32_t v : {version, uint32_t(h.info.width), uint32_t(h.info.height), uint32_t(s.recipe.film), uint32_t(s.recipe.format),
                       uint32_t(s.recipe.push), s.seed, uint32_t(h.info.emulsion), h.steps, h.side}) put(b, v);
    for (uint64_t v : {std::bit_cast<uint64_t>(s.recipe.exposure), std::bit_cast<uint64_t>(s.meter),
                       std::bit_cast<uint64_t>(s.kelvin), h.info.crystals, h.info.developed, h.fileSize}) put(b, v);
    for (const Entry& e : h.tiles) put(b, e.bytes), put(b, e.crc);
    put(b, crc(b.data(), b.size()));
    return b;
}

[[noreturn]] void damaged(const fs::path& file, const char* how) {
    throw std::runtime_error("The negative " + disk::name(file) + " is damaged: " + how);
}

void read(std::ifstream& in, const fs::path& file, uint64_t at, uint8_t* to, size_t n) {
    in.seekg(std::streamoff(at));
    if (!in.read(reinterpret_cast<char*>(to), std::streamsize(n))) damaged(file, "it could not be read");
}

// Nothing here is believed before its checksum fits, and nothing is allocated that the file is not long enough for.
Header open(std::ifstream& in, const fs::path& file) {
    in.open(file, std::ios::binary | std::ios::ate);
    if (!in) {
        std::error_code ec;
        throw std::runtime_error("The negative " + disk::name(file) + (fs::exists(file, ec) ? " cannot be opened." : " is missing."));
    }
    const std::streamoff end = in.tellg();
    if (end < std::streamoff(headerBytes)) damaged(file, "it is cut short");
    const uint64_t size = uint64_t(end);
    Bytes b(headerBytes);
    read(in, file, 0, b.data(), b.size());
    if (!std::equal(magic, magic + 8, b.begin())) damaged(file, "it is not a negative");
    Reader r{b.data() + 8};
    const auto v = r.get<uint32_t>();
    if (v > version) throw std::runtime_error("The negative " + disk::name(file) + " was made by a newer version of Density.");
    Header h;
    const auto width = r.get<uint32_t>(), height = r.get<uint32_t>(), film = r.get<uint32_t>(), format = r.get<uint32_t>(),
               push = r.get<uint32_t>();
    Shot& s = h.info.shot;
    s.seed = r.get<uint32_t>();
    h.info.emulsion = int(r.get<uint32_t>());
    h.steps = r.get<uint32_t>(), h.side = r.get<uint32_t>();
    s.recipe.exposure = r.real(), s.meter = r.real(), s.kelvin = r.real();
    h.info.crystals = r.get<uint64_t>(), h.info.developed = r.get<uint64_t>(), h.fileSize = r.get<uint64_t>();
    if (!v || !width || !height || width > uint32_t(maxSide) || height > uint32_t(maxSide) || h.side < 16 || h.side > 1024 ||
        !h.steps || film >= uint32_t(filmCount) || format > uint32_t(Format::Medium) || push > 2)
        damaged(file, "its header makes no sense");
    h.info.width = int(width), h.info.height = int(height);
    s.recipe.film = Film(film), s.recipe.format = Format(format), s.recipe.push = int(push);
    const size_t count = tileCount(h.info, h.side), all = headerBytes + count * 8 + 4;
    if (size < all) damaged(file, "it is cut short");
    b.resize(all);
    read(in, file, headerBytes, b.data() + headerBytes, all - headerBytes);
    if (Reader{b.data() + all - 4}.get<uint32_t>() != crc(b.data(), all - 4)) damaged(file, "its header has changed");
    if (size != h.fileSize) damaged(file, size < h.fileSize ? "it is cut short" : "it is longer than it was");
    r.p = b.data() + headerBytes;
    uint64_t at = all;
    const size_t most = ZSTD_compressBound(size_t(h.side) * h.side * 6);
    h.tiles.resize(count);
    for (Entry& e : h.tiles) {
        e.bytes = r.get<uint32_t>(), e.crc = r.get<uint32_t>(), e.at = at;
        at += e.bytes;
        if (e.bytes > most) damaged(file, "its header makes no sense");
    }
    if (at != size) damaged(file, "its header makes no sense");
    return h;
}

// A tile of w x h pixels at `v`, rows `stride` pixels apart.
struct Coder {
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> c{ZSTD_createCCtx(), ZSTD_freeCCtx};
    Bytes raw;
    void pack(const float* v, size_t stride, int w, int h, Bytes& out) {
        const size_t n = size_t(w) * h;
        raw.resize(n * 6);
        std::vector<uint16_t> up(w), row(w);
        for (int k = 0; k < 3; ++k) {
            uint8_t *low = &raw[n * k], *high = low + n * 3;
            for (int y = 0; y < h; ++y, up.swap(row))
                for (int x = 0; x < w; ++x) {
                    const float d = std::clamp(v[(y * stride + x) * 3 + k], 0.f, 65535.f / steps);
                    row[x] = uint16_t(d * steps + .5f);
                    const int left = x ? row[x - 1] : y ? up[0] : 0, above = y ? up[x] : left;
                    const int16_t r = int16_t(row[x] - ((left + above) >> 1));
                    const uint16_t z = uint16_t((r << 1) ^ (r >> 15));
                    *low++ = uint8_t(z), *high++ = uint8_t(z >> 8);
                }
        }
        out.resize(ZSTD_compressBound(raw.size()));
        const size_t got = c ? ZSTD_compressCCtx(c.get(), out.data(), out.size(), raw.data(), raw.size(), 1) : 0;
        if (!got || ZSTD_isError(got)) throw std::bad_alloc();
        out.resize(got);
    }
};
struct Decoder {
    std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> d{ZSTD_createDCtx(), ZSTD_freeDCtx};
    Bytes raw;
    std::vector<uint16_t> value;
    bool unpack(const uint8_t* in, const Entry& e, int w, int h) {
        const size_t n = size_t(w) * h;
        raw.resize(n * 6), value.resize(n * 3);
        if (!d || crc(in, e.bytes) != e.crc || ZSTD_decompressDCtx(d.get(), raw.data(), raw.size(), in, e.bytes) != raw.size()) return false;
        for (int k = 0; k < 3; ++k) {
            const uint8_t *low = &raw[n * k], *high = low + n * 3;
            uint16_t* v = &value[n * k];
            for (int y = 0; y < h; ++y, v += w, low += w, high += w) {
                int left = y ? v[-w] : 0;
                for (int x = 0; x < w; ++x) {
                    const int z = low[x] | high[x] << 8, above = y ? v[x - w] : left;
                    left = v[x] = uint16_t(((left + above) >> 1) + ((z >> 1) ^ -(z & 1)));
                }
            }
        }
        return true;
    }
};

// The light that gets through, added up over the pixels of the level below. Edge pixels may cover fewer than the others.
// `from`: `rows` rows of that level, of which the first goes into row `at` of `out`.
void addSmaller(const float* from, int width, int rows, bool density, Film film, Image& out, int at) {
#pragma omp parallel for schedule(static)
    for (int y = 0; y < (rows + 1) / 2; ++y)
        for (int j = 2 * y; j < std::min(2 * y + 2, rows); ++j) {
            const float* a = from + size_t(j) * width * 3;
            float* b = &out.data[size_t(at + y) * out.width * 3];
            for (int x = 0; x < width; ++x)
                for (int k = 0; k < 3; ++k) {
                    const float v = a[x * 3 + k];
                    b[x / 2 * 3 + k] += !density ? v : guest(film) ? through(film, v) : std::exp(-2.30258509f * std::max(v, 0.f));
                }
        }
}
Image toDensity(const Image& light, int width, int height, int level, Film film) {
    Image out(light.width, light.height);
    auto covered = [level](int i, int full) { return std::min(full - (i << level), 1 << level); };
#pragma omp parallel for schedule(static)
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            const size_t p = (size_t(y) * out.width + x) * 3;
            const float n = float(covered(x, width)) * float(covered(y, height));
            for (int k = 0; k < 3; ++k) out.data[p + k] = guest(film) ? stored(film, light.data[p + k] / n) : -std::log10(std::max(light.data[p + k] / n, 1e-37f));
        }
    return out;
}
}  // namespace

int levels(const NegativeInfo& info) {
    int n = 1;
    for (int longest = std::max(info.width, info.height); levelSide(longest, n - 1) > 512;) ++n;
    return n;
}

struct NegativeWriter::Inside {
    NegativeInfo info;
    int top;                                // rows from here down have been given
    std::vector<Bytes> tiles;               // of the largest level, packed
    Image light;                            // what gets through, for the level below that
    std::vector<float> band;                // a row of tiles that isn't complete yet
};

NegativeWriter::NegativeWriter(const NegativeInfo& info) : in_(new Inside{info, info.height, {}, {}, {}}) {
    if (info.width < 1 || info.height < 1 || info.width > maxSide || info.height > maxSide)
        throw std::invalid_argument("The negative has no size, or not the size it says");
    check(info.shot.recipe);
    in_->tiles.resize(size_t(across(info.width, 0, side)) * across(info.height, 0, side));
    if (levels(info) > 1) in_->light = Image(levelSide(info.width, 1), levelSide(info.height, 1));
}
NegativeWriter::~NegativeWriter() = default;

namespace {
// Rows of tiles `first`..`last` - 1 of a level; `v` is the first pixel of the first.
void packTiles(const float* v, int width, int height, int first, int last, Bytes* out) {
    const int nx = across(width, 0, side), n = nx * (last - first);
    bool ok = true;
#pragma omp parallel num_threads(team(size_t(n)))
    {
        Coder coder;
#pragma omp for schedule(dynamic)
        for (int i = 0; i < n; ++i) try {
                const int x = i % nx * int(side), y = i / nx * int(side);
                coder.pack(v + (size_t(y) * width + x) * 3, width, std::min(int(side), width - x), std::min(int(side), height - first * int(side) - y), out[i]);
            } catch (...) {
#pragma omp atomic write
                ok = false;
            }
    }
    if (!ok) throw std::bad_alloc();
}
}  // namespace

void NegativeWriter::rows(int y, const Image& part) {
    Inside& s = *in_;
    const int width = s.info.width, height = s.info.height, nx = across(width, 0, side);
    if (part.width != width || part.height < 1 || y < 0 || y + part.height != s.top || part.data.size() != size_t(width) * part.height * 3)
        throw std::invalid_argument("The negative has no size, or not the size it says");
    bool fine = true;
#pragma omp parallel for reduction(&& : fine)
    for (size_t i = 0; i < part.data.size(); ++i) fine = fine && std::isfinite(part.data[i]);
    if (!fine) throw std::invalid_argument("The negative has pixels without a density");
    const auto done = [&](const float* v, int first, int last) {  // whole rows of tiles
        const int from = first * int(side), to = std::min(last * int(side), height);
        packTiles(v, width, height, first, last, &s.tiles[size_t(first) * nx]);
        if (!s.light.data.empty()) addSmaller(v, width, to - from, true, s.info.shot.recipe.film, s.light, from / 2);
    };
    while (s.top > y) {
        const int row = (s.top - 1) / int(side), from = row * int(side), to = std::min(from + int(side), height);
        if (s.top == to && from >= y) {  // nothing to wait for: all that is complete in one go
            const int first = (y + int(side) - 1) / int(side);
            done(&part.data[size_t(first * int(side) - y) * width * 3], first, row + 1);
            s.top = first * int(side);
            continue;
        }
        if (s.top == to) s.band.resize(size_t(width) * (to - from) * 3);
        const int start = std::max(from, y);
        std::copy_n(&part.data[size_t(start - y) * width * 3], size_t(s.top - start) * width * 3, &s.band[size_t(start - from) * width * 3]);
        s.top = start;
        if (start == from) done(s.band.data(), row, row + 1);
    }
}

Image NegativeWriter::finish(const fs::path& file, int small, bool settled) {
    Inside& s = *in_;
    if (s.top) throw std::invalid_argument("The negative has no size, or not the size it says");
    const NegativeInfo& info = s.info;
    std::error_code ec;
    if (fs::exists(file, ec)) throw std::runtime_error(disk::name(file) + " already exists.");

    Header h;
    h.info = info;
    h.tiles.resize(tileCount(info, side));
    fs::path part = file;
    part += "." + std::to_string(std::random_device{}()) + ".part";
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    Image look;
    try {
        Bytes head = serialise(h);  // its place; the real one follows when the tiles are known
        auto put = [&](const Bytes& b) {
            if (!out.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()))) disk::failed(file, "This negative could not be kept in Density's own folder.");
            h.fileSize += b.size();
        };
        size_t t = 0;
        const auto keep = [&](std::vector<Bytes>& tiles) {
            for (Bytes& b : tiles) {
                h.tiles[t].bytes = uint32_t(b.size()), h.tiles[t++].crc = crc(b.data(), b.size());
                put(b);
                b = {};
            }
        };
        put(head);
        keep(s.tiles);
        Image light = std::move(s.light);
        for (int l = 1; l < levels(info); ++l) {
            if (l > 1) {
                Image next(levelSide(light.width, 1), levelSide(light.height, 1));
                addSmaller(light.data.data(), light.width, light.height, false, info.shot.recipe.film, next, 0);
                light = std::move(next);
            }
            Image level = toDensity(light, info.width, info.height, l, info.shot.recipe.film);
            std::vector<Bytes> tiles(size_t(across(level.width, 0, side)) * across(level.height, 0, side));
            packTiles(level.data.data(), level.width, level.height, 0, across(level.height, 0, side), tiles.data());
            keep(tiles);
            if (std::max(level.width, level.height) >= small) look = std::move(level);
        }
        head = serialise(h);
        out.seekp(0);
        out.write(reinterpret_cast<const char*>(head.data()), std::streamsize(head.size()));
        out.close();
        if (!out) disk::failed(file, "This negative could not be kept in Density's own folder.");
        if (settled) disk::flush(part);
        disk::moveNew(part, file);
        part = file;
        if (settled) disk::flushFolder(file.parent_path());
    } catch (...) {
        out.close();
        fs::remove(part, ec);
        throw;
    }
    return look;
}

void writeNegative(const fs::path& file, const Image& density, const NegativeInfo& info, bool settled) {
    if (info.height != density.height) throw std::invalid_argument("The negative has no size, or not the size it says");
    std::error_code ec;
    if (fs::exists(file, ec)) throw std::runtime_error(disk::name(file) + " already exists.");
    NegativeWriter w(info);
    w.rows(0, density);
    w.finish(file, 1 << 30, settled);
}

void verifyNegative(const fs::path& file) {
    std::ifstream in;
    const Header h = open(in, file);
    Bytes b;
    for (const Entry& e : h.tiles) {
        b.resize(e.bytes);
        read(in, file, e.at, b.data(), b.size());
        if (crc(b.data(), b.size()) != e.crc) damaged(file, "part of the picture has changed");
    }
}

NegativeInfo readInfo(const fs::path& file) {
    std::ifstream in;
    return open(in, file).info;
}

Image readNegative(const fs::path& file, int level, int x, int y, int w, int h) {
    std::ifstream in;
    const Header head = open(in, file);
    const NegativeInfo& info = head.info;
    if (level < 0 || level >= levels(info)) throw std::invalid_argument("The negative has no such level");
    const int width = levelSide(info.width, level), height = levelSide(info.height, level), s = int(head.side);
    if (x < 0 || y < 0 || w < 1 || h < 1 || w > width - x || h > height - y) throw std::invalid_argument("Outside the negative");
    size_t first = 0;
    for (int l = 0; l < level; ++l) first += size_t(across(info.width, l, head.side)) * across(info.height, l, head.side);
    const int nx = across(info.width, level, head.side), x0 = x / s, x1 = (x + w - 1) / s, y0 = y / s, y1 = (y + h - 1) / s;

    Image out(w, h);
    // One run of tiles after the other: neighbours in a row lie together in the file, and whole rows do too.
    struct Tile { int x, y; const Entry* e; const uint8_t* in; };
    const int rows = 4;
    Bytes run;
    std::vector<Tile> tiles;
    std::vector<float> scale(65536);
    for (size_t i = 0; i < scale.size(); ++i) scale[i] = float(i) / float(head.steps);
    for (int top = y0; top <= y1; top += rows) {
        const int bottom = std::min(top + rows - 1, y1);
        uint64_t total = 0;
        for (int ty = top; ty <= bottom; ++ty)
            for (int tx = x0; tx <= x1; ++tx) total += head.tiles[first + size_t(ty) * nx + tx].bytes;
        run.resize(total);
        tiles.clear();
        uint8_t* to = run.data();
        for (int ty = top; ty <= bottom; ++ty) {
            const Entry *a = &head.tiles[first + size_t(ty) * nx + x0], *b = a + (x1 - x0);
            const size_t n = size_t(b->at + b->bytes - a->at);
            read(in, file, a->at, to, n);
            const uint64_t start = a->at;
            for (int tx = x0; tx <= x1; ++tx, ++a) tiles.push_back({tx, ty, a, to + (a->at - start)});
            to += n;
        }
        bool good = true, memory = true;
#pragma omp parallel num_threads(team(tiles.size()))
        {
            Decoder d;
#pragma omp for schedule(dynamic)
            for (int i = 0; i < int(tiles.size()); ++i) {
                const Tile& t = tiles[i];
                const int left = t.x * s, above = t.y * s, tw = std::min(s, width - left), th = std::min(s, height - above);
                try {
                    if (!d.unpack(t.in, *t.e, tw, th)) {
#pragma omp atomic write
                        good = false;
                        continue;
                    }
                } catch (const std::bad_alloc&) {
#pragma omp atomic write
                    memory = false;
                    continue;
                }
                const size_t n = size_t(tw) * th;
                for (int j = std::max(y, above); j < std::min(y + h, above + th); ++j) {
                    const int from = std::max(x, left), to = std::min(x + w, left + tw);
                    float* o = &out.data[(size_t(j - y) * w + from - x) * 3];
                    const uint16_t* v = &d.value[size_t(j - above) * tw + from - left];
                    for (int k = from; k < to; ++k, ++v, o += 3) o[0] = scale[v[0]], o[1] = scale[v[n]], o[2] = scale[v[2 * n]];
                }
            }
        }
        if (!memory) throw std::bad_alloc();
        if (!good) damaged(file, "part of the picture has changed");
    }
    return out;
}

Image readNegative(const fs::path& file, int level) {
    const NegativeInfo info = readInfo(file);
    if (level < 0 || level >= levels(info)) throw std::invalid_argument("The negative has no such level");
    return readNegative(file, level, 0, 0, levelSide(info.width, level), levelSide(info.height, level));
}

}  // namespace latent
