// Ported from 1.0 lutio.py (load), stocks.py (registry, table, sample) and userstocks.py (read, scan).
#include "lut.h"
#ifndef LUMEN_LITE  // the phone build (core/lite.cmake): .cube tables and built-in films only
#include <OpenImageIO/filesystem.h>
#include <OpenImageIO/imageio.h>
#include <OpenImageIO/sysutil.h>
#include <lcms2.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <zlib.h>
#endif
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>

namespace fs = std::filesystem;
using std::string;
using std::string_view;

namespace {
constexpr size_t maxBytes = 32 * 1024 * 1024;

[[noreturn]] void bad(const string& message) { throw std::invalid_argument(message); }

// Python's strict UTF-8 decoder: no overlongs, surrogates or code points past U+10FFFF.
}  // namespace

bool utf8(string_view s, std::u32string* out) {
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        char32_t cp;
        size_t n;
        if (c < 0x80) cp = c, n = 0;
        else if (c >= 0xc2 && c < 0xe0) cp = c & 31, n = 1;
        else if (c >= 0xe0 && c < 0xf0) cp = c & 15, n = 2;
        else if (c >= 0xf0 && c < 0xf5) cp = c & 7, n = 3;
        else return false;
        if (i + n >= s.size() && n) return false;
        for (size_t k = 1; k <= n; ++k) {
            unsigned char d = s[i + k];
            if ((d & 0xc0) != 0x80) return false;
            cp = cp << 6 | (d & 63);
        }
        if ((n == 2 && cp < 0x800) || (n == 3 && (cp < 0x10000 || cp > 0x10ffff)) || (cp >= 0xd800 && cp <= 0xdfff))
            return false;
        if (out) out->push_back(cp);
        i += n + 1;
    }
    return true;
}

namespace {
string readFile(const fs::path& path, size_t limit) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + path.string());
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    string data(ec ? limit : size_t(std::min<uintmax_t>(limit, size)), '\0');  // not 32 MB of zeros for a 1 MB table
    in.read(data.data(), std::streamsize(limit));
    data.resize(size_t(in.gcount()));
    return data;
}

// Python float() of one whitespace-free token.
// ponytail: '_' digit separators and non-ASCII digits, which Python also accepts, are refused.
std::optional<double> pyFloat(string_view s) {
    if (s.find_first_of("_(") != string_view::npos) return std::nullopt;
    if (s.size() > 1 && s[0] == '+' && s[1] != '-' && s[1] != '+') s.remove_prefix(1);
    double v = 0;
#ifdef LUMEN_LITE  // the NDK's libc++ has no floating-point from_chars; Android's strtod is always in the C locale
    const string token(s);
    char* stop = nullptr;
    v = std::strtod(token.c_str(), &stop);
    if (token.empty() || stop != token.c_str() + token.size() || token.find_first_of("xX") != string::npos) return std::nullopt;
    return v;
#else
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (end != s.data() + s.size()) return std::nullopt;
    if (ec == std::errc::result_out_of_range) return std::strtod(string(s).c_str(), nullptr);  // inf or 0, as Python
    if (ec != std::errc()) return std::nullopt;
    return v;
#endif
}

// The usual data row of a .cube, "0.0606781915 0.0609097406 1": false for anything else, which the full parser
// then reads or refuses. Below 2^53, and so exact in a double, the digits divided by a power of ten round once: the
// result is the one from_chars gives.
bool plainRow(string_view line, double (&row)[3]) {
    static constexpr double tens[] = {1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15};
    size_t i = 0;
    for (int k = 0; k < 3; ++k) {
        if (k && (i >= line.size() || line[i++] != ' ')) return false;
        uint64_t digits = 0;
        int n = 0, decimals = -1;
        for (; i < line.size() && line[i] != ' '; ++i) {
            const unsigned d = unsigned(line[i]) - '0';
            if (d < 10) {
                if (++n > 15) return false;
                digits = digits * 10 + d;
                if (decimals >= 0) ++decimals;
            } else if (line[i] == '.' && decimals < 0) decimals = 0;
            else return false;
        }
        if (!n) return false;
        row[k] = double(digits) / tens[std::max(decimals, 0)];
        if (row[k] > 1) return false;
    }
    return i == line.size();
}

Lut parseCube(string_view text) {
    unsigned char high = 0;
    for (char c : text) high |= static_cast<unsigned char>(c);
    if (high >= 0x80 && !utf8(text)) bad("A .cube must be UTF-8 text");
    const bool returns = text.find('\r') != string_view::npos;
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    std::set<string> headers;
    Lut t;
    size_t total = 0, count = 0;
    int lineNo = 0;
    for (size_t i = 0; i < text.size();) {
        // Universal newlines, as StringIO(newline=None): \n, \r\n and \r end a line.
        size_t end = returns ? text.find_first_of("\r\n", i) : text.find('\n', i), next = text.size();
        string_view line = text.substr(i, end == string_view::npos ? string_view::npos : end - i);
        if (end != string_view::npos) {
            next = end + 1;
            if (text[end] == '\r' && next < text.size() && text[next] == '\n') ++next;
        }
        i = next;
        ++lineNo;
        if (double row[3]; t.edge && count < total && plainRow(line, row)) {
            for (int k = 0; k < 3; ++k) t.rgb[3 * count + size_t(k)] = float(row[k]);
            ++count;
            continue;
        }
        const string at = std::to_string(lineNo);
        size_t chars = end != string_view::npos;
        for (unsigned char c : line) chars += (c & 0xc0) != 0x80;
        if (chars > 8192) bad("Line " + at + " exceeds 8192 characters");
        const string_view body = line.substr(0, line.find('#'));
        std::vector<string_view> fields;
        // ponytail: ASCII whitespace only; Python's split() also splits on Unicode spaces.
        constexpr const char* space = " \t\v\f\x1c\x1d\x1e\x1f";
        for (size_t a = body.find_first_not_of(space); a != string_view::npos;) {
            size_t b = body.find_first_of(space, a);
            fields.push_back(body.substr(a, b == string_view::npos ? b : b - a));
            a = b == string_view::npos ? b : body.find_first_not_of(space, b);
        }
        if (fields.empty()) continue;
        string key(fields[0]);
        for (char& c : key) c = char(std::toupper(static_cast<unsigned char>(c)));
        if (key.starts_with("LUT_1D")) bad("1D shapers and combined 1D/3D transforms are unsupported");
        const bool domain = key == "DOMAIN_MIN" || key == "DOMAIN_MAX" || key == "LUT_3D_INPUT_RANGE";
        if (domain || key == "TITLE" || key == "LUT_3D_SIZE") {
            if (count || headers.count(key)) bad("Duplicate or misplaced " + key + " on line " + at);
            headers.insert(key);
            if (key == "TITLE") continue;
            if (key == "LUT_3D_SIZE") {
                string_view n = fields.size() == 2 ? fields[1] : "";
                const bool digits = !n.empty() && n.find_first_not_of("0123456789") == string_view::npos;
                while (n.size() > 1 && n[0] == '0') n.remove_prefix(1);
                const int edge = digits && n.size() <= 2 ? std::stoi(string(n)) : 0;
                if (edge < 2 || edge > 65) bad("LUT_3D_SIZE must be an integer from 2 to 65");
                t.edge = edge;
                total = size_t(edge) * edge * edge;
                t.rgb.resize(3 * total);
            } else {
                if (headers.count("LUT_3D_INPUT_RANGE") && (headers.count("DOMAIN_MIN") || headers.count("DOMAIN_MAX")))
                    bad("Mixed input domain declarations are unsupported");
                std::vector<double> want = key == "DOMAIN_MIN" ? std::vector<double>{0, 0, 0}
                                          : key == "DOMAIN_MAX" ? std::vector<double>{1, 1, 1}
                                                                : std::vector<double>{0, 1};
                std::vector<double> got;
                for (size_t k = 1; k < fields.size(); ++k) {
                    auto v = pyFloat(fields[k]);
                    if (!v) bad("could not convert string to float: '" + string(fields[k]) + "'");
                    got.push_back(*v);
                }
                if (got != want) bad("Unsupported " + key + ". Supply a normalized 0–1 domain");
            }
            continue;
        }
        if (!t.edge) bad("Expected LUT_3D_SIZE before line " + at);
        if (count >= total) bad("Extra data after " + std::to_string(total) + " RGB rows");
        double row[3];
        bool ok = fields.size() == 3 && body.find('_') == string_view::npos;
        for (int k = 0; ok && k < 3; ++k) {
            auto v = pyFloat(fields[size_t(k)]);
            ok = bool(v);
            row[k] = ok ? *v : 0;
        }
        if (!ok) bad("Expected three RGB numbers on line " + at);
        for (double v : row)
            if (!(0 <= v && v <= 1)) bad("Line " + at + " needs finite RGB values in the range 0–1");
        for (int k = 0; k < 3; ++k) t.rgb[3 * count + size_t(k)] = float(row[k]);
        ++count;
    }
    if (!t.edge) bad("Missing LUT_3D_SIZE");
    if (count != total) bad("Expected " + std::to_string(total) + " RGB rows, read " + std::to_string(count));
    return t;
}

#ifdef LUMEN_LITE
Lut parseHald(const string&, const string&, bool) { bad("Hald images are not supported in this build"); }
#else
// The PNG chunks Pillow reports in im.info/n_frames, which OpenImageIO folds away. libpng also
// drops an iCCP profile that does not describe RGB, so the profile is inflated here.
struct PngInfo {
    bool transparency = false, animated = false;
    std::optional<double> gamma;
    string icc;
};
PngInfo pngChunks(const string& data) {
    PngInfo info;
    auto be32 = [&](size_t at) {
        const auto* p = reinterpret_cast<const unsigned char*>(data.data() + at);
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    };
    for (size_t at = 8; at + 12 <= data.size();) {
        const uint32_t length = be32(at);
        const string type = data.substr(at + 4, 4);
        if (type == "IEND" || length > data.size() - at - 12) break;
        if (type == "tRNS") info.transparency = true;
        if (type == "gAMA" && length == 4) info.gamma = be32(at + 8) / 100000.0;
        if (type == "acTL" && length >= 4) info.animated = be32(at + 8) != 1;
        if (type == "iCCP") {
            const string chunk = data.substr(at + 8, length);
            const size_t name = chunk.find('\0');
            if (name == string::npos || name + 2 > chunk.size()) bad("Unreadable Hald image");
            const auto* packed = reinterpret_cast<const Bytef*>(chunk.data() + name + 2);
            for (uLongf size = 1 << 16;; size *= 4) {
                info.icc.assign(size, '\0');
                const int status = uncompress(reinterpret_cast<Bytef*>(info.icc.data()), &size, packed, uLong(chunk.size() - name - 2));
                if (status == Z_OK) { info.icc.resize(size); break; }
                if (status != Z_BUF_ERROR || size > maxBytes) bad("Unreadable Hald image");
            }
        }
        at += 12 + length;
    }
    return info;
}

Lut parseHald(const string& data, const string& path, bool png) {
    using namespace OIIO;
    Filesystem::IOMemReader memory(data.data(), data.size());
    ImageSpec config;
    config.attribute("oiio:UnassociatedAlpha", 1);  // keep alpha as stored so the opacity check sees it
    auto in = ImageInput::open(path, &config, &memory);
    if (!in || in->format_name() != string(png ? "png" : "tiff")) bad("Unreadable Hald image");
    const ImageSpec spec = in->spec();
    int level = 0;
    for (int k = 2; k <= 8; ++k)
        if (spec.width == k * k * k && spec.height == k * k * k) level = k;
    if (!level) bad("Expected a square Hald at level 2–8, from 8×8 through 512×512");
    // Pillow modes RGB and RGBA only: PNG colour types 2 and 6 without tRNS; TIFF RGB(A) with unassociated alpha.
    const PngInfo info = png ? pngChunks(data) : PngInfo{};
    const bool rgb = png ? (data[25] == 2 || data[25] == 6) && !info.transparency
                         : spec.nchannels == 3 || (spec.nchannels == 4 && spec.get_int_attribute("oiio:UnassociatedAlpha") == 1);
    if (!rgb) bad("Expected opaque RGB Hald data");
    ImageSpec second;
    if (info.animated || in->seek_subimage(1, 0, second) || spec.get_int_attribute("Orientation", 1) != 1)
        bad("Hald data must be a single image in normal orientation");
    in->seek_subimage(0, 0, second);
    if (info.gamma && std::abs(*info.gamma - .45455) > .005)
        bad("Unsupported Hald transfer function. Supply an sRGB image");
    string icc = info.icc;
    if (const ParamValue* p = spec.find_attribute("ICCProfile"); !png && p)
        icc.assign(static_cast<const char*>(p->data()), p->type().size());
    if (!icc.empty()) {
        cmsHPROFILE profile = cmsOpenProfileFromMem(icc.data(), cmsUInt32Number(icc.size()));
        if (!profile) bad("Unreadable Hald image");
        char text[512] = {};
        cmsGetProfileInfoASCII(profile, cmsInfoDescription, "en", "US", text, sizeof text);
        cmsCloseProfile(profile);
        string description(text);
        for (char& c : description) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (description.find("srgb") == string::npos) bad("Unsupported Hald profile. Supply an sRGB image");
    }
    int bits = png ? static_cast<unsigned char>(data[24]) : spec.get_int_attribute("oiio:BitsPerSample");
    if (!png && (!spec.channelformats.empty() || spec.get_int_attribute("tiff:PhotometricInterpretation") != 2))
        bad("Expected a uniform RGB TIFF bit depth");
    if (bits != 8 && bits != 16) bad("Only 8-bit and 16-bit Hald images are supported");
    const size_t pixels = size_t(spec.width) * spec.height, channels = size_t(spec.nchannels);
    std::vector<uint16_t> values(pixels * channels);
    if (!in->read_image(0, 0, 0, spec.nchannels, TypeDesc::UINT16, values.data())) bad("Unreadable Hald image");
    const unsigned maximum = (1u << bits) - 1;
    if (bits == 8)  // UINT16 reads scale 8-bit by 257
        for (auto& v : values) v = uint16_t(v / 257);
    for (size_t i = 0; channels == 4 && i < pixels; ++i)
        if (values[4 * i + 3] != maximum) bad("Hald pixels must be opaque");
    Lut t;
    t.edge = level * level;
    t.rgb.resize(3 * pixels);
    for (size_t i = 0; i < pixels; ++i)
        for (size_t c = 0; c < 3; ++c) t.rgb[3 * i + c] = float(values[channels * i + c]) / float(maximum);
    return t;
}
#endif

}  // namespace

// Python repr() of a float, as json.dumps writes it.
string pyRepr(double v) {
    char buf[64];
    auto end = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::scientific).ptr;
    string s(buf, end), sign;
    if (s[0] == '-') sign = "-", s.erase(0, 1);
    const size_t e = s.find('e');
    const int exponent = std::stoi(s.substr(e + 1));
    string digits = s.substr(0, e);
    digits.erase(std::remove(digits.begin(), digits.end(), '.'), digits.end());
    if (exponent < -4 || exponent >= 16) {
        string mantissa = digits.substr(0, 1) + (digits.size() > 1 ? "." + digits.substr(1) : "");
        std::snprintf(buf, sizeof buf, "e%c%02d", exponent < 0 ? '-' : '+', std::abs(exponent));
        return sign + mantissa + buf;
    }
    if (exponent < 0) return sign + "0." + string(size_t(-exponent - 1), '0') + digits;
    if (digits.size() <= size_t(exponent) + 1) digits += string(size_t(exponent) + 1 - digits.size(), '0') + "0";
    return sign + digits.substr(0, size_t(exponent) + 1) + "." + digits.substr(size_t(exponent) + 1);
}

// json.dumps string with ensure_ascii.
string pyString(const string& utf) {
    std::u32string code;
    utf8(utf, &code);
    string out = "\"";
    char buf[16];
    for (char32_t c : code) {
        if (c == '"' || c == '\\') out += '\\', out += char(c);
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c == '\b') out += "\\b";
        else if (c == '\f') out += "\\f";
        else if (c >= 0x20 && c < 0x7f) out += char(c);
        else if (c < 0x10000) std::snprintf(buf, sizeof buf, "\\u%04x", unsigned(c)), out += buf;
        else {
            std::snprintf(buf, sizeof buf, "\\u%04x\\u%04x", unsigned(0xd800 | (c - 0x10000) >> 10), unsigned(0xdc00 | ((c - 0x10000) & 0x3ff)));
            out += buf;
        }
    }
    return out + '"';
}

// str.isprintable. ponytail: listed non-printable ranges only; unassigned code points pass.
bool printable(const std::u32string& s) {
    for (char32_t c : s)
        if (c < 0x20 || (c >= 0x7f && c <= 0xa0) || c == 0xad || (c >= 0x600 && c <= 0x605) || c == 0x61c ||
            c == 0x6dd || c == 0x70f || c == 0x1680 || c == 0x180e || (c >= 0x2000 && c <= 0x200f) ||
            (c >= 0x2028 && c <= 0x202f) || (c >= 0x205f && c <= 0x206f) || c == 0x3000 ||
            (c >= 0xd800 && c <= 0xf8ff) || c == 0xfeff || (c >= 0xfff9 && c <= 0xfffb) || c >= 0xf0000)
            return false;
    return true;
}

namespace {
const Stock builtins[] = {
    // stocks.BUILTIN, then catalogue.CATALOGUE in order.
    {"GOLD_200", "Harvest 200", "Color Negative · physical model", "Gold200_Physical_Preview.cube", 200, false, false, 1, 80, .3, .1, {1, .35, .12}},
    {"PORTRAIT_160", "Sitter 160", "Color Negative · portrait", "Portrait160.cube", 160, false, false, .8, 70, .22, .12, {1, .4, .18}},
    {"NIGHT_500T", "Lamplight 500T", "Color Negative · tungsten night", "Night500T.cube", 500, false, false, 1.5, 120, .75, .22, {1, .18, .06}},
    {"SLIDE_100", "Clearwater 100", "Color Reversal · daylight slide", "Slide100.cube", 100, false, false, .6, 60, .12, .05, {1, .4, .2}},
    {"MONO_FINE_100", "Silverpoint 100", "B&W Negative · fine grain", "MonoFine100.cube", 100, true, false, .55, 60, .1, .06, {1, 1, 1}},
    {"MONO_CINE_250", "Monolith 250", "B&W Negative · high-contrast cine", "MonoCine250.cube", 250, true, false, 1.2, 90, .25, .1, {1, 1, 1}},
    {"EXPIRED_400", "Attic 400", "Color Negative · expired consumer", "Expired400.cube", 400, false, false, 1.8, 90, .4, .18, {1, .45, .15}},
    {"REEL_8", "Homereel 50", "Color Reversal · Super 8", "Reel8.cube", 50, false, false, 2.2, 110, .35, .2, {1, .35, .12}},
    // 0.2.14. Append only: projects without a stock_id refer to the first eight by number (project.cpp).
    {"PORTRAIT_400", "Sitter 400", "Color Negative · portrait", "Portrait400.cube", 400, false, false, .85, 70, .25, .12, {1, .4, .18}},
    {"PORTRAIT_800", "Sitter 800", "Color Negative · low-light portrait", "Portrait800.cube", 800, false, false, 1, 80, .35, .15, {1, .38, .15}},
    {"STUDIO_160", "Atelier 160", "Color Negative · soft studio portrait", "Studio160.cube", 160, false, false, .85, 70, .2, .12, {1, .4, .2}},
    {"CONSUMER_400", "Cornershop 400", "Color Negative · consumer daylight", "Consumer400.cube", 400, false, false, 1.2, 85, .35, .12, {1, .38, .14}},
    {"DAY_250D", "Skylight 250D", "Color Negative · daylight cine", "Day250D.cube", 250, false, false, .8, 60, .1, .08, {1, .3, .1}},
    {"NIGHT_800T", "Neon 800T", "Color Negative · tungsten, no halation backing", "Night800T.cube", 800, false, false, 1.3, 140, 1.2, .28, {1, .14, .05}},
    {"CROSS_250", "Crossbath 250", "Color Negative · cross-processed cine", "Cross250.cube", 250, false, false, 1.4, 90, .4, .14, {1, .3, .1}},
    {"SLIDE_SOFT_100", "Softwater 100", "Color Reversal · soft portrait slide", "SlideSoft100.cube", 100, false, false, .525, 60, .1, .05, {1, .4, .2}},
    {"SLIDE_DAILY_100", "Daytrip 100", "Color Reversal · consumer slide", "SlideDaily100.cube", 100, false, false, .75, 65, .14, .06, {1, .4, .2}},
    {"SLIDE_VIVID_100", "Rainforest 100", "Color Reversal · vivid landscape slide", "SlideVivid100.cube", 100, false, false, .6, 60, .12, .05, {1, .4, .2}},
    {"SLIDE_COOL_100", "Glacier 100", "Color Reversal · cool neutral slide", "SlideCool100.cube", 100, false, false, .6, 60, .12, .05, {1, .4, .2}},
    {"SLIDE_HERITAGE_64", "Postcard 64", "Color Reversal · mid-century slide", "SlideHeritage64.cube", 64, false, false, .94, 60, .15, .06, {1, .35, .15}},
    {"INSTANT_640", "Parlour 640", "Instant · integral colour print", "Instant640.cube", 640, false, false, .7, 120, .25, .25, {1, .5, .25}},
    {"MONO_125", "Pewter 125", "B&W Negative · classic medium speed", "Mono125.cube", 125, true, false, .85, 65, .12, .07, {1, 1, 1}},
    {"MONO_400", "Graphite 400", "B&W Negative · flexible high speed", "Mono400.cube", 400, true, false, 1.05, 75, .18, .09, {1, 1, 1}},
    {"MONO_PRESS_400", "Newsprint 400", "B&W Negative · gritty press", "MonoPress400.cube", 400, true, false, 1.2, 80, .2, .1, {1, 1, 1}},
};
}  // namespace

Lut loadLut(const string& path) {
    const fs::path src(path);
    string suffix = src.extension().string();
    for (char& c : suffix) c = char(std::tolower(static_cast<unsigned char>(c)));
    const bool png = suffix == ".png", hald = png || suffix == ".tif" || suffix == ".tiff";
    if (suffix != ".cube" && !hald) bad("Choose a .cube or a square Hald PNG/TIFF");
    std::error_code ec;
    const auto size = fs::is_regular_file(src, ec) ? fs::file_size(src, ec) : 0;
    if (ec || size == 0 || size > maxBytes) bad("Expected a nonempty regular LUT file up to 32 MiB");
    const string data = readFile(src, maxBytes + 1);
    if (data.size() > maxBytes) bad("LUT exceeds 32 MiB");
    return hald ? parseHald(data, path, png) : parseCube(data);
}

Image sampleLut(const Lut& t, const Image& in) {
    // NumPy: z float32, f = z - lo promotes to float64, weights and terms are float64, out stays float32.
    const int n = t.edge;
    Image out(in.width, in.height);
    const size_t count = size_t(in.width) * in.height;
#pragma omp parallel for schedule(guided)
    for (long long p = 0; p < (long long)count; ++p) {
        int lo[3];
        double f[3];
        for (int c = 0; c < 3; ++c) {
            const float z = std::clamp(in.data[3 * size_t(p) + size_t(c)], 0.f, 1.f) * float(n - 1);
            lo[c] = std::min(int(z), n - 2);
            f[c] = double(z) - lo[c];
        }
        float acc[3] = {0, 0, 0};
        for (int i = 0; i < 8; ++i) {
            const int r = i & 1, g = i >> 1 & 1, b = i >> 2;
            const double w = (r ? f[0] : 1 - f[0]) * (g ? f[1] : 1 - f[1]) * (b ? f[2] : 1 - f[2]);
            const float* v = &t.rgb[3 * (size_t(lo[0] + r) + size_t(n) * (size_t(lo[1] + g) + size_t(n) * size_t(lo[2] + b)))];
            for (int c = 0; c < 3; ++c) acc[c] = float(double(acc[c]) + double(v[c]) * w);
        }
        std::copy(acc, acc + 3, &out.data[3 * size_t(p)]);
    }
    return out;
}

string profileDir() {
    if (const char* dir = std::getenv("LUMEN_PROFILE_DIR"); dir && *dir) return dir;
    return (fs::path(dataDir()) / "LumenDesk" / "films").string();
}

string dataDir() {
    const char* home = std::getenv("HOME");
    fs::path base = home ? home : "";
#if defined(_WIN32)
    const char* local = std::getenv("LOCALAPPDATA");
    if (!local || !*local) local = std::getenv("APPDATA");
    const char* profile = std::getenv("USERPROFILE");
    base = local && *local ? fs::path(local) : fs::path(profile ? profile : "") / "AppData" / "Local";
#elif defined(__APPLE__)
    base = base / "Library" / "Application Support";
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    base = xdg && *xdg ? fs::path(xdg) : base / ".local" / "share";
#endif
    return base.string();
}

string shareDir() {
    if (const char* dir = std::getenv("LUMEN_DATA_DIR"); dir && *dir) return dir;
#ifdef LUMEN_LITE
    return {};  // callers pass the folder
#else
    const fs::path exe = OIIO::Sysutil::this_program_path();
    const fs::path installed = (exe.parent_path() / ".." / "share" / "lumendesk").lexically_normal();
    std::error_code ec;
    return fs::exists(installed / builtins[0].cube, ec) ? installed.string() : LUMEN_SOURCE_DIR;
#endif
}

#ifdef LUMEN_LITE
std::pair<Stock, Lut> readUserStock(const string&, const string&) { bad("Imported films are not supported in this build"); }
#else
std::pair<Stock, Lut> readUserStock(const string& dir, const string& key) {
    if (key.size() != 69 || !key.starts_with("USER_") || key.find_first_not_of("0123456789abcdef", 5) != string::npos)
        bad("Invalid film ID");
    const fs::path root(dir);
    if (fs::file_size(root / (key + ".json")) > 4096) bad("Invalid film metadata");
    const auto j = nlohmann::json::parse(readFile(root / (key + ".json"), 4096));
    // userstocks.meta(**m): exactly these keywords, the last two optional.
    static const std::set<string> names{"name", "iso", "kind", "grain", "source", "edge", "status", "reference"};
    if (!j.is_object()) bad("Invalid film metadata");
    for (const auto& [k, v] : j.items())
        if (!names.count(k)) bad("Invalid film metadata");
    for (const char* k : {"name", "iso", "kind", "grain", "source", "edge"})
        if (!j.contains(k)) bad("Invalid film metadata");
    static const std::set<string> kinds{"negative", "positive", "mono", "creative"};
    const auto& kind = j["kind"];
    if (!kind.is_string() || !kinds.count(kind.get<string>())) bad("Invalid profile kind");
    const auto &iso = j["iso"], &grain = j["grain"], &edge = j["edge"];
    if (!(grain.is_number() || grain.is_boolean())) bad("Invalid profile data");
    const double g = grain.is_boolean() ? double(grain.get<bool>()) : grain.get<double>();
    if (!iso.is_number_integer() || iso.get<double>() < 6 || iso.get<double>() > 6400 || !(0 <= g && g <= 2) ||
        !edge.is_number_integer() || edge.get<double>() < 2 || edge.get<double>() > 65)
        bad("Invalid profile data");
    if (!j["name"].is_string() || !j["source"].is_string()) bad("Invalid name or source");
    string name = j["name"].get<string>();
    const string source = j["source"].get<string>();
    std::u32string nameCode, sourceCode;
    utf8(name, &nameCode);
    utf8(source, &sourceCode);
    // isprintable leaves ' ' as the only whitespace strip() can remove.
    name.erase(0, name.find_first_not_of(' '));
    name.erase(name.find_last_not_of(' ') + 1);
    if (name.empty() || nameCode.size() > 64 || !printable(nameCode) || sourceCode.size() > 120 || !printable(sourceCode))
        bad("Invalid name or source");
    const auto status = j.value("status", nlohmann::json("Experimental")), reference = j.value("reference", nlohmann::json("none"));
    const bool extra = !(status == "Experimental" && reference == "none");
    static const std::set<string> statuses{"Experimental", "Calibrated", "Reference-matched", "Verified"},
        references{"datasheet", "measurement", "reference-image"};
    if (extra && (!status.is_string() || !statuses.count(status.get<string>()) || !reference.is_string() ||
                  !references.count(reference.get<string>())))
        bad("Invalid status or reference type");
    const int n = edge.get<int>();
    // digest: sha256(json.dumps(meta, sort_keys=True)) continued over the table bytes.
    string digest = "{\"edge\": " + std::to_string(n) + ", \"grain\": " + pyRepr(g) +
                    ", \"iso\": " + std::to_string(iso.get<int>()) + ", \"kind\": " + pyString(kind.get<string>()) +
                    ", \"name\": " + pyString(name) +
                    (extra ? ", \"reference\": " + pyString(reference.get<string>()) : "") +
                    ", \"source\": " + pyString(source) +
                    (extra ? ", \"status\": " + pyString(status.get<string>()) : "") + "}";
    const size_t bytes = size_t(n) * n * n * 12;
    const string raw = readFile(root / (key + ".rgb"), bytes + 1);
    digest += raw;
    unsigned char md[32];
    EVP_Digest(digest.data(), digest.size(), md, nullptr, EVP_sha256(), nullptr);
    char hex[65];
    for (int i = 0; i < 32; ++i) std::snprintf(hex + 2 * i, 3, "%02x", md[i]);
    if (key.compare(5, 64, hex) != 0) bad("Film profile failed integrity check");
    if (raw.size() != bytes) bad("Incorrect table size");
    Lut t;
    t.edge = n;
    t.rgb.resize(bytes / 4);
    std::memcpy(t.rgb.data(), raw.data(), bytes);  // little-endian float32, as image.cpp assumes
    for (float v : t.rgb)
        if (!(0 <= v && v <= 1)) bad("Expected normalized RGB");
    // userstocks.describe
    Stock s;
    s.key = key;
    s.kind = kind.get<string>();
    const bool mono = s.kind == "mono";
    s.name = "Custom · " + name;
    s.category = string(s.kind == "negative" ? "Negative" : s.kind == "positive" ? "Positive" : mono ? "Monochrome" : "Creative") + " · sRGB";
    s.cube = (root / (key + ".rgb")).string();
    s.iso = iso.get<int>();
    s.bw = mono;
    s.custom = true;
    s.grain = g;
    s.radius = 80;
    if (mono) std::fill(s.halation, s.halation + 3, .5);
    s.source = source;
    s.status = status.get<string>();
    s.reference = reference.get<string>();
    return {s, t};
}
#endif

std::vector<Stock> loadStocks(const string& root, const string& userDir) {
    std::vector<Stock> out(std::begin(builtins), std::end(builtins));
    for (auto& s : out) s.cube = (fs::path(root) / s.cube).string();
    std::error_code ec;
    std::vector<fs::path> found;
    for (const auto& entry : fs::directory_iterator(userDir, ec)) {
        const string file = entry.path().filename().string();
        if (file.starts_with("USER_") && file.ends_with(".json")) found.push_back(entry.path());
    }
    std::sort(found.begin(), found.end());
    for (const auto& path : found) {
        try {
            out.push_back(readUserStock(userDir, path.stem().string()).first);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "Ignoring damaged local profile %s (%s)\n", path.filename().string().c_str(), e.what());
        }
    }
    return out;
}

Lut stockTable(const string& cube) {
    const fs::path path(cube);
    // Parsing a table costs tens of ms, every preview frame. Cached by path, write time and size,
    // so a table rewritten in place is read again. ponytail: unbounded; there are a handful of stocks.
    static std::mutex lock;
    static std::map<string, std::pair<std::pair<fs::file_time_type, uintmax_t>, Lut>> cache;
    std::error_code e1, e2;
    const auto stamp = std::make_pair(fs::last_write_time(path, e1), fs::file_size(path, e2));
    if (!e1 && !e2) {
        std::lock_guard g(lock);
        auto it = cache.find(cube);
        if (it != cache.end() && it->second.first == stamp) return it->second.second;
    }
    Lut lut = path.extension() == ".rgb" ? readUserStock(path.parent_path().string(), path.stem().string()).second
                                         : loadLut(cube);
    if (!e1 && !e2) {
        std::lock_guard g(lock);
        cache[cube] = {stamp, lut};
    }
    return lut;
}

Settings withStock(const Settings& s, const std::vector<Stock>& stocks) {
    const int index = s.integer("Stock");
    if (!index) return s;
    if (index < 0 || index > int(stocks.size())) throw std::out_of_range("Stock index out of range");
    const Stock& r = stocks[size_t(index) - 1];
    auto numbers = s.numbers();
    auto texts = s.texts();
    texts["profile.cube"] = r.cube;
    texts["profile.category"] = r.category;
    numbers["profile.is_bw"] = r.bw;
    numbers["profile.iso"] = r.iso;
    numbers["profile.grain_coeff"] = r.grain;
    numbers["profile.halation_radius"] = r.radius;
    numbers["profile.halation_red"] = r.halation[0];
    numbers["profile.halation_green"] = r.halation[1];
    numbers["profile.halation_blue"] = r.halation[2];
    return Settings(numbers, texts);
}
