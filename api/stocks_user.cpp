// 1.0 userstocks.py: meta, digest, describe, install (.cube and Hald). Reading is core/lut.cpp.
#include "stocks_user.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

namespace fs = std::filesystem;

static void bad(const char* message) { throw std::invalid_argument(message); }

// Code points of UTF-8 text; false on a malformed sequence.
static bool decode(const std::string& s, std::u32string& out) {
    out.clear();
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = s[i];
        const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        char32_t v = n == 1 ? c : c & (0x7f >> n);
        for (int k = 1; k < n; ++k) {
            if ((s[i + k] & 0xc0) != 0x80) return false;
            v = v << 6 | (s[i + k] & 0x3f);
        }
        out += v;
        i += n;
    }
    return true;
}

// str.isprintable: control, format, separator (except ' '), surrogate and private-use code points fail.
// ponytail: ranges of the common non-printable blocks, not the full Unicode table; readUserStock rechecks.
static bool printable(const std::u32string& s) {
    for (char32_t c : s)
        if (c < 0x20 || (c >= 0x7f && c <= 0xa0) || c == 0xad || (c >= 0x2000 && c <= 0x200f) ||
            (c >= 0x2028 && c <= 0x202f) || (c >= 0x205f && c <= 0x206f) || c == 0x3000 || c == 0xfeff ||
            (c >= 0xd800 && c <= 0xf8ff) || (c >= 0xfff9 && c <= 0xfffb) || c >= 0xf0000)
            return false;
    return true;
}

UserStockMeta validateMeta(const UserStockMeta& m) {
    static const char* kinds[] = {"negative", "positive", "mono", "creative"};
    if (std::find_if(std::begin(kinds), std::end(kinds), [&](const char* k) { return m.kind == k; }) == std::end(kinds))
        bad("Invalid profile kind");
    if (m.iso < 6 || m.iso > 6400 || !(0 <= m.grain && m.grain <= 2) || m.edge < 2 || m.edge > 65) bad("Invalid profile data");
    std::u32string name, source;
    if (!decode(m.name, name) || !decode(m.source, source)) bad("Invalid name or source");
    UserStockMeta out = m;
    out.name.erase(0, out.name.find_first_not_of(' '));  // printable leaves ' ' as the only whitespace
    out.name.erase(out.name.find_last_not_of(' ') + 1);
    if (out.name.empty() || name.size() > 64 || !printable(name) || source.size() > 120 || !printable(source))
        bad("Invalid name or source");
    if (m.status != "Experimental" || m.reference != "none") {
        static const char* statuses[] = {"Experimental", "Calibrated", "Reference-matched", "Verified"};
        static const char* refs[] = {"datasheet", "measurement", "reference-image"};
        const auto has = [](auto& list, const std::string& v) {
            return std::any_of(std::begin(list), std::end(list), [&](const char* x) { return v == x; });
        };
        if (!has(statuses, m.status) || !has(refs, m.reference)) bad("Invalid status or reference type");
    }
    return out;
}

// json.dumps(meta, sort_keys=True): ", " and ": " separators, ASCII escapes, float repr for grain.
static std::string metaJson(const UserStockMeta& m) {
    const auto str = [](const std::string& s) { return nlohmann::json(s).dump(-1, ' ', true); };
    const bool extra = m.status != "Experimental" || m.reference != "none";
    return "{\"edge\": " + std::to_string(m.edge) + ", \"grain\": " + nlohmann::json(double(m.grain)).dump() +
           ", \"iso\": " + std::to_string(m.iso) + ", \"kind\": " + str(m.kind) + ", \"name\": " + str(m.name) +
           (extra ? ", \"reference\": " + str(m.reference) : "") + ", \"source\": " + str(m.source) +
           (extra ? ", \"status\": " + str(m.status) : "") + "}";
}

std::string stockDigest(const UserStockMeta& m, const std::string& raw) {
    const std::string text = metaJson(m) + raw;
    unsigned char md[32];
    EVP_Digest(text.data(), text.size(), md, nullptr, EVP_sha256(), nullptr);
    char hex[65];
    for (int i = 0; i < 32; ++i) std::snprintf(hex + 2 * i, 3, "%02x", md[i]);
    return "USER_" + std::string(hex);
}

Stock describeStock(const UserStockMeta& m, const std::string& key) {
    Stock s;
    s.key = key;
    s.kind = m.kind;
    const bool mono = m.kind == "mono";
    s.name = "Custom · " + m.name;
    s.category = std::string(m.kind == "negative" ? "Negative" : m.kind == "positive" ? "Positive" : mono ? "Monochrome" : "Creative") + " · sRGB";
    s.cube = (fs::path(profileDir()) / (key + ".rgb")).string();
    s.iso = m.iso;
    s.bw = mono;
    s.custom = true;
    s.grain = m.grain;
    s.radius = 80;
    if (mono) std::fill(s.halation, s.halation + 3, .5);
    s.source = m.source;
    s.status = m.status;
    s.reference = m.reference;
    return s;
}

static std::string lower(std::string s) {  // ponytail: ASCII casefold; non-ASCII names compare exactly
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static void writeNew(const fs::path& path, const std::string& bytes) {  // open(path, 'x')
    std::FILE* f = std::fopen(path.c_str(), "wbx");
    if (!f) throw std::runtime_error("Could not create " + path.string());
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    if (std::fclose(f) != 0 || !ok) throw std::runtime_error("Could not write " + path.string());
}

std::pair<std::string, Stock> installStock(const fs::path& source, const UserStockMeta& meta, const std::vector<Stock>& current) {
    std::string ext = lower(source.extension().string());
    // ponytail: .lstock import reads formats.h records; the formats lane fills this branch in.
    if (ext == ".lstock") throw std::invalid_argument("Lumen stock import is not available in this build");
    const Lut t = loadLut(source.string());
    UserStockMeta m = meta;
    m.edge = t.edge;
    m = validateMeta(m);
    for (float v : t.rgb)
        if (!(0 <= v && v <= 1)) bad("Expected normalized RGB");  // userstocks.unpack
    std::string raw(t.rgb.size() * 4, '\0');
    std::memcpy(raw.data(), t.rgb.data(), raw.size());  // '<f4', little-endian as image.cpp assumes
    const std::string key = stockDigest(m, raw);
    for (const auto& s : current)
        if (s.key == key) return {key, s};
    Stock info = describeStock(m, key);
    for (const auto& s : current)
        if (lower(s.name) == lower(info.name)) bad("That name is in use. Give the new profile a version or scan name.");
    const fs::path root = profileDir();
    fs::create_directories(root);
    writeNew(root / (key + ".rgb"), raw);
    try {
        writeNew(root / (key + ".json"), metaJson(m));
    } catch (...) {
        fs::remove(root / (key + ".rgb"));
        throw;
    }
    return {key, info};
}

