// 1.0 formats.py (versioned profile records) and userstocks.py (install, export).
#include "formats.h"
#include "json.h"
#include <openssl/evp.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include "lut.h"
#include "stocks_user.h"

namespace fs = std::filesystem;
using nlohmann::json;
using std::string;

namespace {
[[noreturn]] void bad(const string& message) { throw std::invalid_argument(message); }

string sha256(const string& data) {
    unsigned char md[32];
    EVP_Digest(data.data(), data.size(), md, nullptr, EVP_sha256(), nullptr);
    char hex[65];
    for (int i = 0; i < 32; ++i) std::snprintf(hex + 2 * i, 3, "%02x", md[i]);
    return string(hex, 64);
}

// json.dumps(v, sort_keys=True, separators=(',', ':')). nlohmann objects iterate in UTF-8 byte
// order, which is Python's code point order.
void canonical(const json& v, string& out) {
    switch (v.type()) {
    case json::value_t::object: {
        out += '{';
        for (auto it = v.begin(); it != v.end(); ++it) {
            if (it != v.begin()) out += ',';
            out += pyString(it.key()) + ':';
            canonical(it.value(), out);
        }
        out += '}';
        break;
    }
    case json::value_t::array:
        out += '[';
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) out += ',';
            canonical(v[i], out);
        }
        out += ']';
        break;
    case json::value_t::string: out += pyString(v.get_ref<const string&>()); break;
    case json::value_t::boolean: out += v.get<bool>() ? "true" : "false"; break;
    case json::value_t::number_integer: out += std::to_string(v.get<int64_t>()); break;
    case json::value_t::number_unsigned: out += std::to_string(v.get<uint64_t>()); break;
    case json::value_t::number_float: {
        const double d = v.get<double>();
        out += std::isnan(d) ? "NaN" : std::isinf(d) ? (d > 0 ? "Infinity" : "-Infinity") : pyRepr(d);
        break;
    }
    default: out += "null";
    }
}

// formats.text: a nonblank printable string of at most limit characters.
bool text(const json& v, size_t limit) {
    std::u32string code;
    if (!v.is_string() || !utf8(v.get_ref<const string&>(), &code)) return false;
    return code.size() <= limit && printable(code) && code.find_first_not_of(U' ') != std::u32string::npos;
}

bool among(const json& v, auto list) {
    return v.is_string() && std::find(list.begin(), list.end(), v.get_ref<const string&>()) != list.end();
}

string lower(string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

string readAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + path.string());
    return {std::istreambuf_iterator<char>(in), {}};
}

// Opens for writing; exclusive (Python mode 'x') unless replace.
std::FILE* create(const fs::path& path, bool replace = false) {
    std::FILE* f = std::fopen(path.c_str(), replace ? "wb" : "wbx");
    if (!f) throw std::runtime_error((fs::exists(path) ? "File exists: " : "Cannot write ") + path.string());
    return f;
}

void write(const fs::path& path, const string& data, bool replace = false) {
    std::FILE* f = create(path, replace);
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (std::fclose(f) != 0 || !ok) throw std::runtime_error("Cannot write " + path.string());
}

const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

string base64(const string& raw) {
    string out(4 * ((raw.size() + 2) / 3), '\0');
    EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), reinterpret_cast<const unsigned char*>(raw.data()), int(raw.size()));
    return out;
}

// base64.b64decode(s, validate=True).
// ponytail: Python's finer padding messages (excess, discontinuous) all read "Incorrect padding" here.
string unbase64(const string& s) {
    size_t pad = 0;
    while (pad < s.size() && s[s.size() - 1 - pad] == '=') ++pad;
    for (size_t i = 0; i < s.size() - pad; ++i)
        if (!std::strchr(b64, s[i]) || !s[i]) bad("Only base64 data is allowed");
    if (s.size() % 4 || pad > 2) bad("Incorrect padding");
    string out;
    unsigned acc = 0;
    int bits = 0;
    for (size_t i = 0; i < s.size() - pad; ++i) {
        acc = acc << 6 | unsigned(std::strchr(b64, s[i]) - b64);
        if ((bits += 6) >= 8) out += char(acc >> (bits -= 8) & 0xff);
    }
    return out;
}

// json.dumps(meta) (sorted: sort_keys=True), as userstocks writes and digests it.
string metaText(const UserStockMeta& m, bool sorted) {
    const bool extra = !(m.status == "Experimental" && m.reference == "none");
    std::vector<std::pair<string, string>> f = {{"name", pyString(m.name)}, {"iso", std::to_string(m.iso)},
                                                {"kind", pyString(m.kind)}, {"grain", pyRepr(m.grain)},
                                                {"source", pyString(m.source)}, {"edge", std::to_string(m.edge)}};
    if (extra) f.insert(f.end(), {{"status", pyString(m.status)}, {"reference", pyString(m.reference)}});
    if (sorted) std::sort(f.begin(), f.end());
    string out = "{";
    for (const auto& [k, v] : f) out += (out.size() > 1 ? ", \"" : "\"") + k + "\": " + v;
    return out + "}";
}
}  // namespace

string profileChecksum(const json& content) {
    string text;
    canonical(content, text);
    return sha256(text);
}

ProfileRecord validateProfile(const json& doc, const string& kind) {
    if (!doc.is_object()) bad("Profile file must hold a JSON object");
    auto get = [&](const char* k) { return doc.contains(k) ? doc[k] : json(); };
    const json format = get("format"), v = get("format_version"), status = get("status"), reference = get("reference");
    if (!among(format, profileKinds) || (!kind.empty() && format != kind)) bad("Wrong profile format");
    const auto inRange = [](auto x) { return x >= 1 && x <= profileFormatVersion; };
    if (!v.is_number_integer() || !(v.is_number_unsigned() ? inRange(v.get<uint64_t>()) : inRange(v.get<int64_t>())))
        bad("Unsupported profile format version");
    if (!text(get("origin"), 120) || !text(get("version"), 32)) bad("Invalid origin or version");
    if (!among(status, profileStatuses) || !among(reference, profileReferences)) bad("Invalid status or reference type");
    if (status != "Experimental" && reference == "none") bad(status.get<string>() + " needs a reference type");
    const json content = get("content");
    if (!content.is_object()) bad("Missing content");
    if (format != ".lstock") {
        const json s = content.contains("settings") ? content["settings"] : json();
        if (!s.is_object() || !std::all_of(s.begin(), s.end(), [](const json& x) { return x.is_number(); }))
            bad("Content needs a settings object of numbers");
    }
    if (get("sha256") != profileChecksum(content)) bad("Profile file failed its checksum");
    ProfileRecord r;
    r.format = format.get<string>();
    r.formatVersion = v.get<int>();
    r.origin = doc["origin"].get<string>();
    r.version = doc["version"].get<string>();
    r.status = status.get<string>();
    r.reference = reference.get<string>();
    r.sha256 = doc["sha256"].get<string>();
    r.content = content;
    return r;
}

ProfileRecord makeProfile(const string& kind, const json& content, const string& origin, const string& version,
                          const string& status, const string& reference) {
    ProfileRecord r;
    r.format = kind;
    r.origin = origin;
    r.version = version;
    r.status = status;
    r.reference = reference;
    r.sha256 = profileChecksum(content);
    r.content = content;
    return validateProfile(toJson(r), kind);
}

ProfileRecord loadProfile(const fs::path& path) {
    if (fs::file_size(path) > profileMaxBytes) bad("Profile file is too large");
    json doc;
    try {
        doc = parseJson(readAll(path));
    } catch (const json::parse_error& e) {
        bad(e.what());
    }
    return validateProfile(doc, lower(path.extension().string()));
}

ProfileRecord saveProfile(const fs::path& path, const json& content, const string& origin, const string& version,
                          const string& status, const string& reference) {
    ProfileRecord r = makeProfile(lower(path.extension().string()), content, origin, version, status, reference);
    fs::path part = path;
    part += ".part";
    write(part, toJson(r).dump(1, ' ', true), true);
    fs::rename(part, path);
    return r;
}

json toJson(const ProfileRecord& r) {
    return {{"format", r.format}, {"format_version", r.formatVersion}, {"origin", r.origin}, {"version", r.version},
            {"status", r.status}, {"reference", r.reference}, {"sha256", r.sha256}, {"content", r.content}};
}

// --- userstocks.py ---

UserStockMeta validateMeta(const UserStockMeta& m) {
    static const char* kinds[] = {"negative", "positive", "mono", "creative"};
    if (std::find(std::begin(kinds), std::end(kinds), m.kind) == std::end(kinds)) bad("Invalid profile kind");
    if (m.iso < 6 || m.iso > 6400 || !(0 <= m.grain && m.grain <= 2) || m.edge < 2 || m.edge > 65) bad("Invalid profile data");
    std::u32string name, source;
    if (!utf8(m.name, &name) || !utf8(m.source, &source)) bad("Invalid name or source");
    UserStockMeta out = m;
    // isprintable leaves ' ' as the only whitespace strip() can remove.
    out.name.erase(0, out.name.find_first_not_of(' '));
    out.name.erase(out.name.find_last_not_of(' ') + 1);
    if (out.name.empty() || name.size() > 64 || !printable(name) || source.size() > 120 || !printable(source))
        bad("Invalid name or source");
    if (!(m.status == "Experimental" && m.reference == "none") &&
        (!among(json(m.status), profileStatuses) || !among(json(m.reference), profileReferences) || m.reference == "none"))
        bad("Invalid status or reference type");
    return out;
}

string stockDigest(const UserStockMeta& m, const string& raw) { return "USER_" + sha256(metaText(m, true) + raw); }

Stock describeStock(const UserStockMeta& m, const string& key) {
    Stock s;
    s.key = key;
    s.kind = m.kind;
    s.bw = m.kind == "mono";
    s.name = "Custom · " + m.name;
    s.category = string(m.kind == "negative" ? "Negative" : m.kind == "positive" ? "Positive" : s.bw ? "Monochrome" : "Creative") + " · sRGB";
    s.cube = (fs::path(profileDir()) / (key + ".rgb")).string();
    s.iso = m.iso;
    s.custom = true;
    s.grain = m.grain;
    s.radius = 80;
    if (s.bw) std::fill(s.halation, s.halation + 3, .5);
    s.source = m.source;
    s.status = m.status;
    s.reference = m.reference;
    return s;
}

std::pair<string, Stock> installStock(const fs::path& source, const UserStockMeta& meta, const std::vector<Stock>& current) {
    UserStockMeta m = meta;
    string raw;
    if (lower(source.string()).ends_with(".lstock")) {
        const ProfileRecord doc = loadProfile(source);
        const json& c = doc.content;
        if (!c.contains("table")) bad("'table'");
        if (!c["table"].is_string()) bad("argument should be a bytes-like object or ASCII string, not '" + string(c["table"].type_name()) + "'");
        raw = unbase64(c["table"].get<string>());
        if (!c.contains("edge")) bad("'edge'");
        m.edge = c["edge"].is_number_integer() ? c["edge"].get<int>() : 0;  // not an int: "Invalid profile data"
        m.status = doc.status;
        m.reference = doc.reference;
    } else {
        const Lut t = loadLut(source.string());
        m.edge = t.edge;
        raw.assign(reinterpret_cast<const char*>(t.rgb.data()), t.rgb.size() * sizeof(float));  // little-endian
    }
    m = validateMeta(m);
    // userstocks.unpack
    if (raw.size() != size_t(m.edge) * m.edge * m.edge * 12) bad("Incorrect table size");
    std::vector<float> table(raw.size() / 4);
    std::memcpy(table.data(), raw.data(), raw.size());
    for (float v : table)
        if (!(0 <= v && v <= 1)) bad("Expected normalized RGB");
    const string key = stockDigest(m, raw);
    for (const Stock& s : current)
        if (s.key == key) return {key, s};
    Stock info = describeStock(m, key);
    // ponytail: casefold as ASCII lowercase; names differing only in non-ASCII case both install.
    for (const Stock& s : current)
        if (lower(s.name) == lower(info.name)) bad("That name is in use. Give the new profile a version or scan name.");
    const fs::path root = profileDir();
    fs::create_directories(root);
    write(root / (key + ".rgb"), raw);
    try {
        write(root / (key + ".json"), metaText(m, false));
    } catch (...) {
        std::error_code ec;
        fs::remove(root / (key + ".rgb"), ec);
        throw;
    }
    return {key, info};
}

void exportStock(const string& key, const fs::path& path, const string& origin, const string& version) {
    const fs::path root = profileDir();
    readUserStock(root.string(), key);
    json m = json::parse(readAll(root / (key + ".json")));
    const string raw = readAll(root / (key + ".rgb"));
    const string status = m.value("status", "Experimental"), reference = m.value("reference", "none");
    m.erase("status");
    m.erase("reference");
    m["table"] = base64(raw);
    saveProfile(path, m, origin, version, status, reference);
}
