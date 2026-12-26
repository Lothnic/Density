// Round trips, levels, regions, and every way a file can be broken: always an error, never a wrong picture or a crash.
#include "check.h"
#include "negativefile.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <limits>
#include <random>
#include <thread>
#include <zlib.h>
#ifdef __linux__
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
using namespace latent;
namespace fs = std::filesystem;
using Bytes = std::vector<char>;

static Image film(int w, int h, unsigned seed = 1) {  // tones, edges, blank film, and grain as strong as 35 mm's
    Image d(w, h);
    std::minstd_rand r(seed);
    std::normal_distribution<float> grain(0, .05f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                float v = 1.2f * x / w + .3f * c * y / h + ((x / 37 + y / 23) % 5 == 0 ? 1.4f : 0) + grain(r);
                if (x > w * 3 / 4 && y > h * 3 / 4) v = 0;
                d.data[(size_t(y) * w + x) * 3 + c] = std::max(v, 0.f);
            }
    return d;
}
static NegativeInfo about(const Image& d) {
    NegativeInfo n;
    n.width = d.width, n.height = d.height;
    n.shot = {{Film::Silver, -1.3, Format::Medium, 2}, .123456789, 3187.5, 4000000007u};
    n.emulsion = 5, n.crystals = 72000000001ull, n.developed = 41000000003ull;
    return n;
}
static Bytes load(const fs::path& f) {
    std::ifstream in(f, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), {});
}
static void save(const fs::path& f, const Bytes& b) { std::ofstream(f, std::ios::binary | std::ios::trunc).write(b.data(), std::streamsize(b.size())); }
template <class F>
static std::string error(F f) {  // the message; "" when nothing was thrown
    try { f(); } catch (const std::runtime_error& e) { return e.what(); } catch (const std::invalid_argument& e) { return e.what(); }
    return "";
}
static uint32_t read32(const Bytes& b, size_t at) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= uint32_t(uint8_t(b[at + i])) << (8 * i);
    return v;
}
static void put32(Bytes& b, size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = char(v >> (8 * i)); }
static size_t files(const fs::path& d) { return size_t(std::distance(fs::directory_iterator(d), fs::directory_iterator())); }

int main(int argc, char** argv) {
    setupRendering();
    if (argc == 3) {  // the child that gets killed, below
        const Image d = film(2000, 1500);
        save(fs::path(argv[2]) += ".go", {});
        writeNegative(argv[2], d, about(d));
        return 0;
    }
    const fs::path base = fs::temp_directory_path() / ("latent-negativefile-" + std::to_string(std::random_device{}()));
    const fs::path dir = base / fs::path(u8"négatif 写真 ネガ");
    fs::create_directories(dir);

    // Every size, down to one pixel and a panorama.
    for (auto [w, h] : {std::pair{1, 1}, {7, 3}, {256, 256}, {257, 511}, {1301, 777}, {5000, 3}, {2, 1500}}) {
        const Image d = film(w, h);
        const NegativeInfo n = about(d);
        const fs::path f = dir / (std::to_string(w) + "x" + std::to_string(h) + ".negative");
        writeNegative(f, d, n);
        const NegativeInfo r = readInfo(f);
        CHECK(r.width == w && r.height == h && r.emulsion == 5 && r.crystals == n.crystals && r.developed == n.developed);
        CHECK(r.shot.recipe == n.shot.recipe && r.shot.meter == n.shot.meter && r.shot.kelvin == 3187.5 && r.shot.seed == n.shot.seed);
        CHECK(compare(readNegative(f), d, "negative").max <= .5 / 256 + 1e-6);
        for (const int rows : {1, 64, 100, 256, 300, 1500}) {  // in pieces, from the bottom up: the same file
            if (h / rows > 800) continue;
            NegativeWriter pieces(n);
            for (int y = h; y > 0;) {
                const int from = std::max(0, y - rows);
                Image part(w, y - from);
                std::copy_n(&d.data[size_t(from) * w * 3], part.data.size(), part.data.begin());
                pieces.rows(from, part), y = from;
            }
            const Image small = pieces.finish(dir / "pieces", 640);
            CHECK(load(dir / "pieces") == load(f));
            int level = levels(r) - 1;
            while (level > 0 && std::max(levelSide(w, level), levelSide(h, level)) < 640) --level;
            CHECK(level ? compare(small, readNegative(f, level), "small").max <= .5 / 256 + 1e-6 : small.data.empty());
            fs::remove(dir / "pieces");
        }
        writeNegative(dir / "loose", d, n, false);
        CHECK(load(dir / "loose") == load(f) && error([&] { verifyNegative(f); }).empty());
        fs::remove(dir / "loose");
        const int last = levels(r) - 1;
        CHECK(std::max(levelSide(w, last), levelSide(h, last)) <= 512);
        CHECK(last == 0 || std::max(levelSide(w, last - 1), levelSide(h, last - 1)) > 512);
        for (int l = 1; l <= last; ++l) {  // the mean light of the pixels each one covers
            const Image s = readNegative(f, l);
            CHECK(s.width == levelSide(w, l) && s.height == levelSide(h, l));
            double worst = 0;
            for (int y = 0; y < s.height; ++y)
                for (int x = 0; x < s.width; ++x)
                    for (int c = 0; c < 3; ++c) {
                        double light = 0;
                        int k = 0;
                        for (int j = y << l; j < std::min(h, (y + 1) << l); ++j)
                            for (int i = x << l; i < std::min(w, (x + 1) << l); ++i, ++k) light += std::pow(10., -d.data[(size_t(j) * w + i) * 3 + c]);
                        worst = std::max(worst, std::abs(-std::log10(light / k) - s.data[(size_t(y) * s.width + x) * 3 + c]));
                    }
            CHECK(worst <= .5 / 256 + 1e-4);
        }
    }

    const Image d = film(1301, 777);
    const NegativeInfo n = about(d);
    const fs::path f = dir / "1301x777.negative";
    // Regions are cut from the same picture, at any place and level.
    std::minstd_rand r(3);
    for (int level = 0; level < levels(n); ++level) {
        const Image all = readNegative(f, level);
        for (int k = 0; k < 40; ++k) {
            const int x = int(r() % all.width), y = int(r() % all.height), w = 1 + int(r() % (all.width - x)), h = 1 + int(r() % (all.height - y));
            const Image part = readNegative(f, level, x, y, w, h);
            CHECK(part.width == w && part.height == h);
            for (int j = 0; j < h; ++j)
                CHECK(std::equal(&part.data[size_t(j) * w * 3], &part.data[size_t(j) * w * 3] + w * 3, &all.data[(size_t(y + j) * all.width + x) * 3]));
        }
        CHECK(!error([&] { readNegative(f, level, 0, 0, all.width + 1, 1); }).empty());
        CHECK(!error([&] { readNegative(f, level, -1, 0, 2, 2); }).empty());
        CHECK(!error([&] { readNegative(f, level, all.width - 1, 0, INT32_MAX, 1); }).empty());
        CHECK(!error([&] { readNegative(f, level, 0, 0, 0, 5); }).empty());
    }
    CHECK(!error([&] { readNegative(f, levels(n)); }).empty() && !error([&] { readNegative(f, -1); }).empty());

    // An unknown temperature stays unknown; out-of-range density is held, not wrapped.
    {
        Image odd(4, 1);
        odd.data = {-.5f, 0, .001f, 3.5f, 9, 1e9f, 1, 2, 3, 0, 0, 0};
        NegativeInfo i = about(odd);
        i.shot.kelvin = 0;
        writeNegative(dir / "odd", odd, i);
        const Image b = readNegative(dir / "odd");
        CHECK(readInfo(dir / "odd").shot.kelvin == 0);
        CHECK(b.data[0] == 0 && b.data[3] == 3.5f && b.data[4] == 9 && b.data[5] > 200 && b.data[8] == 3);
    }

    const Image little = film(601, 397);
    const NegativeInfo m = about(little);
    writeNegative(dir / "little", little, m);
    {  // rows that don't follow, and a picture that isn't complete
        NegativeWriter w(m);
        CHECK(!error([&] { w.rows(0, Image(601, 10)); }).empty() && !error([&] { w.rows(387, Image(600, 10)); }).empty() && !error([&] { w.rows(390, Image(601, 10)); }).empty());
        w.rows(387, Image(601, 10));
        CHECK(!error([&] { w.finish(dir / "half"); }).empty() && !fs::exists(dir / "half"));
    }
    // Never replaces, never leaves anything behind when it refuses.
    const size_t before = files(dir);
    Bytes good = load(f);
    CHECK(error([&] { writeNegative(f, d, n); }).find("already exists") != std::string::npos);
    CHECK(load(f) == good);
    Image bad = d;
    bad.data[100] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!error([&] { writeNegative(dir / "nan", bad, n); }).empty());
    NegativeInfo wrong = n;
    ++wrong.width;
    CHECK(!error([&] { writeNegative(dir / "wrong", d, wrong); }).empty());
    CHECK(!error([&] { writeNegative(dir / "none" / "x", d, n); }).empty());
    CHECK(files(dir) == before);
    // Two at once: one wins, whole.
    {
        std::atomic<int> won{0};
        std::vector<std::thread> t;
        for (int i = 0; i < 4; ++i) t.emplace_back([&] { won += error([&] { writeNegative(dir / "race", d, n); }).empty(); });
        for (auto& x : t) x.join();
        CHECK(won == 1 && load(dir / "race") == good && files(dir) == before + 1);
    }

    good = load(dir / "little");
    // Damage. Cut anywhere, longer, or any byte changed: an error that says so.
    CHECK(error([&] { readInfo(dir / "nowhere"); }).find("missing") != std::string::npos);
    const fs::path b = dir / "broken";
    for (int k = 0; k < 120; ++k) {
        const size_t cut = k < 60 ? k * 9 : r() % good.size();
        save(b, Bytes(good.begin(), good.begin() + std::ptrdiff_t(cut)));
        CHECK(!error([&] { readInfo(b); }).empty() && !error([&] { readNegative(b); }).empty());
    }
    Bytes x = good;
    x.push_back(0);
    save(b, x);
    CHECK(!error([&] { readInfo(b); }).empty());
    for (int k = 0; k < 700; ++k) {
        const size_t at = k < 400 ? size_t(k) : r() % good.size();
        x = good;
        x[at] = char(x[at] ^ (1 << (r() % 8)));
        save(b, x);
        // Every level together covers every byte of the file.
        std::string e = error([&] { readInfo(b); });
        for (int l = 0; e.empty() && l < levels(m); ++l) e = error([&] { readNegative(b, l); });
        CHECK(!e.empty() && !error([&] { verifyNegative(b); }).empty());
    }
    // Damage in one corner leaves the rest of the negative readable.
    x = good;
    x[x.size() - 1] ^= 1;
    save(b, x);
    CHECK(error([&] { readNegative(b, 0); }).empty() && error([&] { readNegative(b, levels(m) - 1); }).find("damaged") != std::string::npos);
    // Garbage, and headers whose checksum fits but whose sizes are lies: refused before anything large is allocated.
    for (int k = 0; k < 200; ++k) {
        x.assign(r() % 5000, 0);
        for (char& c : x) c = char(r());
        if (k & 1) std::copy_n(good.begin(), std::min<size_t>(12, x.size()), x.begin());
        save(b, x);
        CHECK(!error([&] { readInfo(b); }).empty());
    }
    const auto number = [&](size_t at) { return read32(x, at); };
    for (size_t field : {12, 16, 20, 24, 28, 40, 44, 96}) for (unsigned value : {0u, 1u, 512u, 65535u, 65536u, 0x7fffffffu, 0xffffffffu}) {
            x = good;
            put32(x, field, value);
            size_t tiles = 0;
            const int64_t w = number(12), h = number(16), side = number(44);
            if (side && w <= 65536 && h <= 65536)
                for (int l = 0;; ++l) {
                    const int64_t lw = levelSide(int(w), l), lh = levelSide(int(h), l);
                    tiles += size_t(((lw + side - 1) / side) * ((lh + side - 1) / side));
                    if (std::max(lw, lh) <= 512) break;
                }
            if (const size_t end = 96 + tiles * 8; end + 4 <= x.size())
                put32(x, end, uint32_t(crc32(0, reinterpret_cast<const Bytef*>(x.data()), uInt(end))));
            save(b, x);
            const std::string e = error([&] { readInfo(b), readNegative(b); });
            CHECK(!e.empty() || number(field) == read32(good, field) || field == 20 || field == 24 || field == 28 || field == 40);
        }
    x = good;
    x[8] = 2;
    save(b, x);
    CHECK(error([&] { readInfo(b); }).find("newer") != std::string::npos);
#ifdef __linux__
    // Killed while writing: no file under the real name, or all of it.
    const Image large = film(2000, 1500);
    int during = 0, whole = 0;
    for (int k = 0; k < 12; ++k) {
        const fs::path to = dir / ("killed" + std::to_string(k));
        const pid_t p = fork();
        if (!p) {
            execl("/proc/self/exe", "test", "--write", to.c_str(), nullptr);
            _exit(9);
        }
        while (!fs::exists(fs::path(to) += ".go")) usleep(500);
        usleep(useconds_t(9000 * k));
        kill(p, SIGKILL);
        waitpid(p, nullptr, 0);
        if (fs::exists(to)) {
            CHECK(readNegative(to).width == 2000);
            ++whole;
        }
        for (const auto& e : fs::directory_iterator(dir)) during += e.path().extension() == ".part" && fs::remove(e.path());
    }
    std::printf("  killed: %d while writing, %d after\n", during, whole);
    // A disk that fills up (here: a limit on file size) is an error and leaves nothing.
    const size_t now = files(dir);
    signal(SIGXFSZ, SIG_IGN);
    rlimit old{}, small{};
    getrlimit(RLIMIT_FSIZE, &old);
    small = old, small.rlim_cur = 1 << 20;
    setrlimit(RLIMIT_FSIZE, &small);
    const std::string full = error([&] { writeNegative(dir / "full", large, about(large)); });
    setrlimit(RLIMIT_FSIZE, &old);
    CHECK(!full.empty() && files(dir) == now);
#endif
    fs::remove_all(base);
    std::puts("negativefile ok");
}
