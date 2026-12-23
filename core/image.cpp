#include "image.h"
#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifdef _OPENMP
#include <omp.h>
#endif
#include <algorithm>
#include <cstdlib>
#include <thread>
#include <bit>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

static_assert(std::endian::native == std::endian::little, "reference .raw files are little-endian float32");

namespace {
std::string slurp(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + path);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

std::string quote(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (static_cast<unsigned char>(c) < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        } else out += c;
    }
    return out + '"';
}

std::string number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}
}  // namespace

Image toImage(const Rgb8& in) {
    Image out;
    out.width = in.width, out.height = in.height, out.redevelop = in.redevelop;
    out.data.resize(in.data.size());
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < in.data.size(); ++i) out.data[i] = in.data[i] / 255.f;
    return out;
}

Rgb8 toRgb8(const Image& in) {
    Rgb8 out(in.width, in.height);
    out.redevelop = in.redevelop;
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < in.data.size(); ++i) {
        const float v = in.data[i];
        out.data[i] = uint8_t((v > 0 ? std::min(v, 1.f) : 0.f) * 255.f + .5f);
    }
    return out;
}

Reference loadReference(const std::string& base) {
    Json side = Json::parse(slurp(base + ".json"));
    auto field = [&](const char* key) -> const Json& {
        const Json* v = side.get(key);
        if (!v) throw std::runtime_error(base + ".json: missing " + key);
        return *v;
    };
    Reference ref;
    int w = int(field("width").number), h = int(field("height").number);
    if (w <= 0 || h <= 0 || w > 65536 || h > 65536) throw std::runtime_error(base + ".json: bad size");
    ref.image = Image(w, h);
    ref.stage = field("stage").text;
    ref.seed = uint32_t(field("seed").number);
    ref.frame = int(field("frame").number);
    ref.settings = Settings(field("settings"));
    std::string raw = slurp(base + ".raw");
    if (raw.size() != ref.image.data.size() * sizeof(float))
        throw std::runtime_error(base + ".raw: size does not match the sidecar");
    std::copy(raw.begin(), raw.end(), reinterpret_cast<char*>(ref.image.data.data()));
    return ref;
}

void saveReference(const std::string& base, const Reference& ref) {
    std::ofstream raw(base + ".raw", std::ios::binary);
    raw.write(reinterpret_cast<const char*>(ref.image.data.data()), std::streamsize(ref.image.data.size() * sizeof(float)));
    std::string s = "{\"width\": " + std::to_string(ref.image.width) + ", \"height\": " + std::to_string(ref.image.height) +
                    ", \"stage\": " + quote(ref.stage) + ", \"seed\": " + std::to_string(ref.seed) +
                    ", \"frame\": " + std::to_string(ref.frame) + ", \"settings\": {";
    const char* sep = "";
    for (const auto& [k, v] : ref.settings.numbers()) { s += sep + quote(k) + ": " + number(v); sep = ", "; }
    for (const auto& [k, v] : ref.settings.texts()) { s += sep + quote(k) + ": " + quote(v); sep = ", "; }
    std::ofstream(base + ".json") << s << "}}\n";
    if (!raw) throw std::runtime_error("Cannot write " + base + ".raw");
}

void setupRendering() {
#ifdef __GLIBC__
    mallopt(M_MMAP_THRESHOLD, 128 << 20);
    mallopt(M_TRIM_THRESHOLD, 256 << 20);
#endif
#ifdef _OPENMP
#ifdef __ANDROID__
    // Every core is a real one, two or so of them three times as fast as the rest: loops hand out work as cores
    // come free (schedule(guided)), and waiting threads sleep, not to heat the phone for nothing.
    omp_set_num_threads(int(std::thread::hardware_concurrency()));
    kmp_set_blocktime(0);
#else
    // ponytail: SMT 2 assumed; read the core topology if a machine without SMT shows a regression.
    if (!std::getenv("OMP_NUM_THREADS")) omp_set_num_threads(std::max(1, int(std::thread::hardware_concurrency() / 2)));
#endif
#endif
}
