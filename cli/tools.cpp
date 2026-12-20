// lumen-cli grain_meter and benchmark: 1.0 grain_meter.py and benchmark.py (benchmark.sh).
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include "cli.h"
#include "film.h"
#include "grain.h"
#include "media.h"
#include "scheduler.h"

namespace fs = std::filesystem;
using nlohmann::ordered_json;

namespace {

struct Patch {
    int width = 0, height = 0, bits = 8;  // source size after EXIF rotation
    std::array<int, 4> box{};             // x0 y0 x1 y1
    bool grey = false;
    Image data;                            // the crop, 0-1 (grey replicated to RGB)
};

std::array<int, 4> region(int w, int h, const std::optional<std::array<int, 4>>& crop) {
    const auto [x, y, cw, ch] = crop ? *crop : std::array<int, 4>{0, 0, w, h};
    if (x < 0 || y < 0 || x + cw > w || y + ch > h) throw std::runtime_error("Crop lies outside the source");
    if (std::min(cw, ch) < 64 || std::max(cw, ch) > 2048)
        throw std::runtime_error("Choose a patch 64 to 2048 pixels on each side using --crop");
    return {x, y, x + cw, y + ch};
}

// grain_meter.load: unsigned 8/16-bit .npy (HxW or HxWx3), or a single lossless PNG/TIFF.
Patch load(const fs::path& path, const std::optional<std::array<int, 4>>& crop) {
    Patch p;
    std::vector<double> px;  // samples of the whole source, row-major, 1 or 3 channels
    int channels = 0;
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    if (ext == ".npy") {
        std::ifstream in(path, std::ios::binary);
        char magic[8];
        if (!in.read(magic, 8) || std::memcmp(magic, "\x93NUMPY", 6)) throw std::runtime_error("Not a NumPy file");
        uint32_t len = 0;
        unsigned char b[4] = {};
        in.read(reinterpret_cast<char*>(b), magic[6] == 1 ? 2 : 4);
        len = b[0] | b[1] << 8 | (magic[6] == 1 ? 0 : b[2] << 16 | uint32_t(b[3]) << 24);
        std::string header(len, ' ');
        in.read(header.data(), len);
        const bool u8 = header.find("'|u1'") != std::string::npos, u16 = header.find("'<u2'") != std::string::npos;
        if (!u8 && !u16) throw std::runtime_error("NumPy samples must be uint8 or uint16");
        if (header.find("'fortran_order': True") != std::string::npos) throw std::runtime_error("Expected HxW or HxWx3 samples");
        const auto open = header.find('('), close = header.find(')', open);
        if (open == std::string::npos || close == std::string::npos) throw std::runtime_error("Expected HxW or HxWx3 samples");
        std::vector<long> shape;
        for (size_t i = open + 1; i < close;) {
            const char* start = header.c_str() + i;
            char* end;
            const long v = std::strtol(start, &end, 10);
            if (end == start || v < 0) throw std::runtime_error("Expected HxW or HxWx3 samples");
            shape.push_back(v);
            i = size_t(end - header.c_str());
            // numpy also reads Python 2 headers, whose sizes end in L: (64L, 64L)
            while (i < close && (header[i] == ',' || header[i] == ' ' || header[i] == 'L')) ++i;
        }
        if ((shape.size() != 2 && shape.size() != 3) || (shape.size() == 3 && shape[2] != 3))
            throw std::runtime_error("Expected HxW or HxWx3 samples");
        p.height = int(shape[0]), p.width = int(shape[1]), channels = shape.size() == 3 ? 3 : 1, p.bits = u8 ? 8 : 16;
        px.resize(size_t(p.width) * p.height * channels);
        for (double& v : px) {
            unsigned char s[2] = {};
            in.read(reinterpret_cast<char*>(s), u8 ? 1 : 2);
            v = u8 ? s[0] : s[0] | s[1] << 8;
        }
        if (!in) throw std::runtime_error("Truncated NumPy file");
    } else {
        auto in = OIIO::ImageInput::open(path.string());
        if (!in) {
            OIIO::geterror();  // clear it: the message below is 1.0's
            throw std::runtime_error("cannot identify image file");
        }
        const OIIO::ImageSpec& s = in->spec();
        checkStillSize(s.width, s.height);  // grain_meter: Image.open's DecompressionBombError
        const std::string format = in->format_name();
        if ((format != "png" && format != "tiff") || in->seek_subimage(1, 0)) throw std::runtime_error("Use a single lossless PNG, TIFF or .npy");
        in->seek_subimage(0, 0);
        if (format == "tiff") {
            const std::string c = s.get_string_attribute("compression", "none");
            if (c != "none" && c != "lzw" && c != "zip" && c != "packbits" && c != "deflate" && c != "adobedeflate")
                throw std::runtime_error("Use an uncompressed or lossless LZW, Deflate or PackBits TIFF");
        }
        p.bits = s.get_int_attribute("oiio:BitsPerSample", int(s.format.size() * 8));
        if (p.bits == 16 && s.nchannels == 3) throw std::runtime_error("Preserve 16-bit RGB precision by supplying a uint16 RGB .npy");
        if ((p.bits != 8 && p.bits != 16) || (s.nchannels != 1 && s.nchannels != 3) || s.format.is_floating_point() ||
            s.format.is_signed())
            throw std::runtime_error("Use unsigned grayscale or RGB without alpha");
        channels = s.nchannels;
        std::vector<uint16_t> raw(size_t(s.width) * s.height * channels);
        if (!in->read_image(0, 0, 0, channels, OIIO::TypeDesc::UINT16, raw.data())) throw std::runtime_error(in->geterror());
        const double k = p.bits == 8 ? 255. / 65535 : 1;  // OIIO widens 8-bit by 257
        int w = s.width, h = s.height;
        const int orient = s.get_int_attribute("Orientation", 1);  // ImageOps.exif_transpose
        p.width = orient >= 5 ? h : w, p.height = orient >= 5 ? w : h;
        px.resize(raw.size());
        for (int y = 0; y < p.height; ++y)
            for (int x = 0; x < p.width; ++x) {
                int sx = x, sy = y;  // output (x, y) reads source (sx, sy)
                switch (orient) {
                case 2: sx = w - 1 - x; break;
                case 3: sx = w - 1 - x, sy = h - 1 - y; break;
                case 4: sy = h - 1 - y; break;
                case 5: sx = y, sy = x; break;
                case 6: sx = y, sy = h - 1 - x; break;
                case 7: sx = w - 1 - y, sy = h - 1 - x; break;
                case 8: sx = w - 1 - y, sy = x; break;
                }
                for (int c = 0; c < channels; ++c)
                    px[(size_t(y) * p.width + x) * channels + c] = std::round(raw[(size_t(sy) * w + sx) * channels + c] * k);
            }
    }
    p.box = region(p.width, p.height, crop);
    p.grey = channels == 1;
    const int cw = p.box[2] - p.box[0], ch = p.box[3] - p.box[1];
    const double top = std::pow(2., p.bits) - 1;
    p.data = Image(cw, ch);
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x)
            for (int c = 0; c < 3; ++c) {
                const double v = px[(size_t(y + p.box[1]) * p.width + x + p.box[0]) * channels + (p.grey ? 0 : c)];
                if (v < 0 || v > top) throw std::runtime_error("Unexpected sample range");
                p.data.data[(size_t(y) * cw + x) * 3 + c] = float(v / top);
            }
    return p;
}

ordered_json number(double v) { return std::isnan(v) ? ordered_json(nullptr) : ordered_json(v); }

ordered_json measure(const Patch& p) {
    GrainStats g;
    try {
        g = measureGrain(p.data);
    } catch (const std::exception& e) {
        std::string m = e.what();
        if (p.grey && !m.empty() && m[0] == 'R' && m[1] == ' ') m[0] = 'Y';
        throw std::runtime_error(m);
    }
    ordered_json channels = ordered_json::object();
    for (int c = 0; c < (p.grey ? 1 : 3); ++c) {
        const GrainChannel& s = g.channels[size_t(c)];
        ordered_json ax = ordered_json::array(), ay = ordered_json::array();
        for (int k = 0; k < 4; ++k) ax.push_back(number(s.acfX[size_t(k)])), ay.push_back(number(s.acfY[size_t(k)]));
        channels[p.grey ? "Y" : std::string(1, "RGB"[c])] = {{"mean", s.mean}, {"rms", s.rms}, {"trend_span", s.trendSpan},
                                                             {"clipped_fraction", s.clippedFraction}, {"acf_x", ax}, {"acf_y", ay}};
    }
    ordered_json pairs = ordered_json::object();
    if (!p.grey) pairs = {{"RG", number(g.rg)}, {"RB", number(g.rb)}, {"GB", number(g.gb)}};
    return {{"channels", channels}, {"correlation", pairs}};
}

std::string shown(const ordered_json& v) {
    if (v.is_null()) return "n/a";
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", v.get<double>());
    return b;
}

[[noreturn]] void usageError(const char* usage, const std::string& m) {
    std::fprintf(stderr, "%s\nlumen-cli: error: %s\n", usage, m.c_str());
    std::exit(2);
}

}  // namespace

int grainMeter(const std::vector<std::string>& args) {
    static const char* usage = "usage: lumen-cli grain_meter [-h] [--crop X Y WIDTH HEIGHT] [--json] reference simulated";
    std::vector<std::string> inputs;
    std::optional<std::array<int, 4>> crop;
    bool json = false;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-h" || args[i] == "--help") {
            std::printf("%s\n\nCompare noise in two corresponding uniform film patches (1.0 grain_meter.py).\n", usage);
            return 0;
        } else if (args[i] == "--json") {
            json = true;
        } else if (args[i] == "--crop") {
            if (i + 4 >= args.size()) usageError(usage, "argument --crop: expected 4 arguments");
            std::array<int, 4> c{};
            for (int k = 0; k < 4; ++k) {
                const std::string& v = args[++i];
                char* end = nullptr;
                c[size_t(k)] = int(std::strtol(v.c_str(), &end, 10));
                if (v.empty() || *end) usageError(usage, "argument --crop: invalid int value: '" + v + "'");
            }
            crop = c;
        } else {
            inputs.push_back(args[i]);
        }
    }
    if (inputs.size() != 2) usageError(usage, "the following arguments are required: reference, simulated");
    std::vector<Patch> patches;
    std::vector<ordered_json> stats;
    for (const std::string& path : inputs) try {
        patches.push_back(load(path, crop));
        stats.push_back(measure(patches.back()));
    } catch (const std::exception& e) {
        usageError(usage, path + " — " + e.what());
    }
    const Patch &r = patches[0], &s = patches[1];
    if (r.width != s.width || r.height != s.height)
        usageError(usage, "Source dimensions differ. Supply aligned images at the same resolution");
    if (r.grey != s.grey) usageError(usage, "Both inputs must use RGB or both grayscale");
    ordered_json warnings = ordered_json::array(), changes = ordered_json::object();
    if (r.bits != s.bits) warnings.push_back("Bit depths differ. Quantization can change apparent grain.");
    for (auto& [ch, rv] : stats[0]["channels"].items()) {
        const auto& sv = stats[1]["channels"][ch];
        const double rr = rv["rms"], sr = sv["rms"];
        if (std::abs(rv["mean"].get<double>() - sv["mean"].get<double>()) > 5)
            warnings.push_back(ch + " mean differs by more than 5 levels. Match tones before fitting grain.");
        if (!rr || !sr) warnings.push_back(ch + " has a zero residual in at least one patch. Some metrics are undefined.");
        changes[ch] = {{"rms_delta", sr - rr}, {"rms_ratio", rr ? ordered_json(sr / rr) : ordered_json(nullptr)}};
    }
    const ordered_json report = {{"unit", "0–255 equivalent code levels"}, {"box_xyxy", r.box}, {"bit_depths", {r.bits, s.bits}},
                                 {"lags_px", {1, 2, 4, 8}}, {"reference", stats[0]}, {"simulated", stats[1]},
                                 {"simulated_vs_reference", changes}, {"warnings", warnings}};
    if (json) {
        std::printf("%s\n", report.dump(2, ' ', false).c_str());
        return 0;
    }
    std::printf("Patch bounds %d %d %d %d  /  %s\n", r.box[0], r.box[1], r.box[2], r.box[3], "0–255 equivalent code levels");
    std::printf("Autocorrelation lags in pixels 1 2 4 8\n");
    for (const char* name : {"reference", "simulated"}) {
        std::printf("%s\n", name[0] == 'r' ? "REFERENCE" : "SIMULATED");
        for (auto& [ch, v] : report[name]["channels"].items()) {
            std::printf("  %s  mean %.2f  RMS %.3f  trend span %.2f\n", ch.c_str(), v["mean"].get<double>(), v["rms"].get<double>(),
                        v["trend_span"].get<double>());
            for (const char* axis : {"x", "y"}) {
                std::string line;
                for (const auto& a : v[std::string("acf_") + axis]) line += " " + shown(a);
                std::printf("     ACF %s %s\n", axis, line.c_str());
            }
        }
        for (auto& [pair, v] : report[name]["correlation"].items()) std::printf("  %s  correlation %s\n", pair.c_str(), shown(v).c_str());
    }
    std::printf("SIMULATED VS REFERENCE\n");
    for (auto& [ch, d] : changes.items())
        std::printf("  %s  RMS delta %+.3f  RMS ratio %s\n", ch.c_str(), d["rms_delta"].get<double>(), shown(d["rms_ratio"]).c_str());
    for (const auto& w : warnings) std::printf("Warning — %s\n", w.get<std::string>().c_str());
    std::printf("Residuals include scanner and processing noise.\n");
    return 0;
}

// benchmark.py: the native film stage (Gold 200 look, physical grain, halation, stock table) per
// backend on a random frame, timed per frame including host transfers and tiling.
int benchmark(const std::vector<std::string>& args) {
    static const char* usage = "usage: lumen-cli benchmark [-h] [--width WIDTH] [--height HEIGHT] [--runs RUNS] [--tile TILE]\n"
                               "                           [--backend {auto,both,cpu,vulkan}] [--require-gpu]";
    int width = 640, height = 360, runs = 3, tile = 512;
    std::string backend = "both";
    bool requireGpu = false;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "-h" || a == "--help") {
            std::printf("%s\n\nMeasure the native Gold 200 stage including host transfers and tiling.\n", usage);
            return 0;
        }
        if (a == "--require-gpu") {
            requireGpu = true;
            continue;
        }
        if (i + 1 >= args.size()) usageError(usage, "argument " + a + ": expected one argument");
        const std::string& v = args[++i];
        if (a == "--backend") {
            if (v != "auto" && v != "both" && v != "cpu" && v != "vulkan")
                usageError(usage, "argument --backend: invalid choice: '" + v + "' (choose from 'auto', 'both', 'cpu', 'vulkan')");
            backend = v;
            continue;
        }
        int* target = a == "--width" ? &width : a == "--height" ? &height : a == "--runs" ? &runs : a == "--tile" ? &tile : nullptr;
        if (!target) usageError(usage, "unrecognized arguments: " + a);
        char* end = nullptr;
        const long n = std::strtol(v.c_str(), &end, 10);
        if (v.empty() || *end || n < 1) usageError(usage, "argument " + a + ": must be positive");
        *target = int(n);
    }
    if (tile < 16 || tile > 1024) usageError(usage, "--tile must be between 16 and 1024");
    if (requireGpu && backend == "cpu") usageError(usage, "--require-gpu requires a Vulkan run");
    try {
        std::vector<std::string> backends = backend == "both" ? std::vector<std::string>{"cpu", "vulkan"} : std::vector{backend};
        if (backend == "auto")  // pin the selected backend so a dispatch failure cannot silently change the timing
            backends = {deviceLabel(BackendChoice::Auto, {}).starts_with("Vulkan") ? "vulkan" : "cpu"};
        std::vector<std::pair<std::string, std::string>> devices;
        for (const std::string& b : backends) {
            std::string name;
            try {
                name = deviceLabel(b == "cpu" ? BackendChoice::Cpu : BackendChoice::Vulkan, {});
            } catch (const std::exception& e) {
                if (!requireGpu) throw;
                name = e.what();
            }
            devices.emplace_back(b, name);
        }
        if (requireGpu) {
            std::string vk;
            for (const auto& [b, n] : devices)
                if (b == "vulkan") vk = n;
            if (!vk.starts_with("Vulkan") || vk.find("software") != std::string::npos)
                throw std::runtime_error("No hardware Vulkan GPU selected. Detected " + vk);
        }
        const auto stocks = loadStocks(shareDir(), profileDir());
        Settings p;
        for (size_t i = 0; i < stocks.size(); ++i)
            if (stocks[i].key == "GOLD_200")
                for (const auto& [name, look] : looks(stocks))
                    if (look.integer("Stock") == int(i) + 1) {
                        p = look;
                        break;
                    }
        p = withStock(p.with("Physical", 1).with("Seed", 123).with("Chroma", 40), stocks);
        std::printf("Gold 200 / physical grain, halation and editor LUT / %d × %d\n", width, height);
        std::printf("Tile %d / %d timed frames / excludes startup, UI, codecs and other filters\n", tile, runs);
        Image x(width, height);
        // ponytail: std::mt19937, not numpy's default_rng(12): timings, not pixels, are compared with 1.0.
        std::mt19937 rng(12);
        std::uniform_real_distribution<float> u(0, 1);
        for (float& v : x.data) v = u(rng);
        std::vector<std::pair<std::string, Image>> results;
        for (const auto& [b, name] : devices) {
            std::printf("%s\n", name.c_str());
            std::fflush(stdout);
            const FilmStage stage(b == "cpu" ? Backend::Cpu : Backend::Vulkan, tile);
            auto run = [&](int i) {
                FrameInfo f;
                f.frame = i;
                return stage.apply(x, p, f);
            };
            const Image warm = run(0);
            for (float v : warm.data)
                if (!std::isfinite(v) || v < 0 || v > 1) throw std::runtime_error("Invalid pixel values");
            std::vector<double> times;
            for (int i = 1; i <= runs; ++i) {
                const auto t0 = std::chrono::steady_clock::now();
                const Image out = run(i);
                times.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
                for (float v : out.data)
                    if (!std::isfinite(v)) throw std::runtime_error("Nonfinite frame");
            }
            if (run(0).data != warm.data) throw std::runtime_error(name + " did not repeat the first frame exactly");
            std::vector<double> sorted = times;
            std::sort(sorted.begin(), sorted.end());
            auto pct = [&](double q) {  // numpy.percentile, linear
                const double k = q * (sorted.size() - 1);
                const size_t lo = size_t(k), hi = std::min(lo + 1, sorted.size() - 1);
                return sorted[lo] + (sorted[hi] - sorted[lo]) * (k - double(lo));
            };
            double sum = 0;
            for (double t : times) sum += t;
            const double fps = times.size() / sum;
            std::printf("  Median %.2f ms / p95 %.2f ms / %.2f frames/s / %.2f MP/s\n", pct(.5) * 1000, pct(.95) * 1000, fps,
                        width * height * fps * 1e-6);
            std::printf("  Frame 0 repeated exactly\n");
            results.emplace_back(b, warm);
        }
        if (results.size() == 2) {
            std::vector<double> d(results[0].second.data.size());
            double mean = 0;
            for (size_t i = 0; i < d.size(); ++i) mean += d[i] = std::abs(results[1].second.data[i] - results[0].second.data[i]) * 255.;
            std::sort(d.begin(), d.end());
            const double k = .999 * (d.size() - 1);
            const size_t lo = size_t(k);
            std::printf("CPU vs Vulkan absolute error for frame 0 in 8-bit levels\n");
            std::printf("  Mean %.6f / p99.9 %.6f / max %.6f\n", mean / d.size(),
                        d[lo] + (d[std::min(lo + 1, d.size() - 1)] - d[lo]) * (k - double(lo)), d.back());
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());  // benchmark.py: SystemExit(str(exc)), exit 1
        return 1;
    }
    return 0;
}
