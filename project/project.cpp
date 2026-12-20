// 1.0 projects.py and the project parts of main.Desk (load, save, remember/undo).
#include "project.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <openssl/evp.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

using nlohmann::json;
using nlohmann::ordered_json;

static constexpr int64_t MiB = 1 << 20;

static std::string slurp(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot read " + path.string());
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

// portable.data_dir (same rule as lut.cpp profileDir).
static fs::path dataDir() {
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
    return base;
}

static fs::path resolved(const fs::path& p) { return fs::weakly_canonical(fs::absolute(p)); }  // Path.resolve()

Fingerprint fingerprint(const fs::path& media) {
    const int64_t size = int64_t(fs::file_size(media));
    std::ifstream f(media, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot read " + media.string());
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    std::vector<char> buf(MiB);
    auto feed = [&] {
        while (f.read(buf.data(), buf.size()) || f.gcount()) EVP_DigestUpdate(ctx, buf.data(), size_t(f.gcount()));
    };
    f.read(buf.data(), MiB);
    EVP_DigestUpdate(ctx, buf.data(), size_t(f.gcount()));
    if (size > MiB) {
        f.clear();
        f.seekg(std::max(MiB, size - MiB));
        feed();
    }
    unsigned char md[32];
    EVP_DigestFinal_ex(ctx, md, nullptr);
    EVP_MD_CTX_free(ctx);
    Fingerprint out{size, {}};
    char hex[3];
    for (unsigned char c : md) std::snprintf(hex, 3, "%02x", c), out.sha256 += hex;
    return out;
}

// keyframes.clean's type checks on the stored JSON; the rest is cleanKeyframes.
static Keyframes keyframesFrom(const json& data) {
    if (!data.is_object()) throw std::invalid_argument("Invalid keyframes");
    Keyframes kf;
    for (const auto& [k, keys] : data.items()) {
        if (!keyable(k) || !keys.is_array()) throw std::invalid_argument("Invalid keyframes for '" + k + "'");
        Track& track = kf[k];
        for (const json& row : keys) {
            const std::string bad = "Invalid keyframe for '" + k + "'";
            if (!row.is_array() || row.size() != 3 || !row[0].is_number() || !row[1].is_number_integer() || !row[2].is_string())
                throw std::invalid_argument(bad);
            const int64_t v = row[1].get<int64_t>();
            const std::string e = row[2];
            if (v < -1000000 || v > 1000000 || (e != "linear" && e != "ease-in-out" && e != "hold"))
                throw std::invalid_argument(bad);
            track.push_back({row[0].get<double>(), int(v),
                             e == "linear" ? Easing::Linear : e == "hold" ? Easing::Hold : Easing::EaseInOut});
        }
    }
    return cleanKeyframes(std::move(kf));
}

static ordered_json keyframesJson(const Keyframes& kf) {
    ordered_json o = ordered_json::object();
    // ponytail: tracks come out by name (std::map); 1.0 keeps first-keyed order. 1.0 reads either.
    for (const auto& [k, keys] : kf) {
        ordered_json rows = ordered_json::array();
        for (const Keyframe& r : keys) rows.push_back({r.time, r.value, easingName(r.easing)});
        o[k] = rows;
    }
    return o;
}

static std::optional<std::string> optString(const json& j) {
    if (j.is_string()) return j.get<std::string>();
    return std::nullopt;
}

Project readProject(const fs::path& path) {
    json d = json::parse(slurp(path));
    if (!d.is_object() || !d.contains("version") || !d["version"].is_number_integer() || d["version"].get<int64_t>() < 1 ||
        d["version"].get<int64_t>() > projectVersion)
        throw std::invalid_argument("Unsupported project version");
    if (d["version"].get<int64_t>() < 5 && !(d.contains("media") && d["media"].is_object()))
        d["media"] = {{"relative", nullptr}, {"absolute", d.value("media", json())}};
    const json m = d.value("media", json());
    auto pathOrNull = [&](const char* k) { return !m.contains(k) || m[k].is_string() || m[k].is_null(); };
    if (!m.is_object() || !pathOrNull("relative") || !pathOrNull("absolute")) throw std::invalid_argument("Invalid project media");

    Project p;
    p.media.relative = optString(m.value("relative", json()));
    p.media.absolute = optString(m.value("absolute", json()));
    if (m.contains("sha256")) {  // projects.matches compares size and sha256; anything malformed never matches
        const json& size = m.value("size", json());
        p.media.print = Fingerprint{size.is_number_integer() ? size.get<int64_t>() : -1, optString(m["sha256"]).value_or("")};
    }
    const json id = d.value("stock_id", json());
    if (id.is_string()) p.stockId = id.get<std::string>();
    else if (!(id.is_null() || id == false || id == 0 || ((id.is_array() || id.is_object()) && id.empty())))  // stocks.resolve: any other truthy id is not in the registry
        throw std::invalid_argument("This film profile is missing. Import the same LUT with the original profile details.");
    p.settings = d.value("settings", json::object());
    if (d.contains("range")) {
        const json& r = d["range"];
        if (!r.is_array() || r.size() != 2 || !r[0].is_number() || !r[1].is_number() || r[0].is_boolean())
            throw std::invalid_argument("Invalid trim range");
        p.range = std::array<double, 2>{r[0].get<double>(), r[1].get<double>()};
    }
    p.keyframes = keyframesFrom(d.value("keyframes", json::object()));
    p.project = optString(d.value("project", json()));
    return p;
}

// json.dumps(record, indent=2): 1.0's key order, settings in engine.defaults order, ASCII escapes.
static std::string dump(const Project& p, bool snapshot) {
    ordered_json o;
    o["version"] = projectVersion;
    o["stock_id"] = p.stockId;
    ordered_json s = ordered_json::object();
    if (p.settings.is_object()) {
        std::set<std::string> done;
        for (const Control& c : controls())
            if (p.settings.contains(c.name)) s[c.name] = ordered_json::parse(p.settings[c.name].dump()), done.insert(c.name);
        for (const auto& [k, v] : p.settings.items())
            if (!done.count(k)) s[k] = ordered_json::parse(v.dump());
    } else {
        s = ordered_json::parse(p.settings.dump());
    }
    o["settings"] = s;
    if (p.range) o["range"] = {(*p.range)[0], (*p.range)[1]};
    ordered_json m;
    m["relative"] = p.media.relative ? ordered_json(*p.media.relative) : ordered_json();
    m["absolute"] = p.media.absolute ? ordered_json(*p.media.absolute) : ordered_json();
    if (p.media.print) m["size"] = p.media.print->size, m["sha256"] = p.media.print->sha256;
    o["media"] = m;
    o["keyframes"] = keyframesJson(p.keyframes);
    if (snapshot) o["project"] = p.project ? ordered_json(*p.project) : ordered_json();
    // ponytail: paths that are not valid UTF-8 throw here; 1.0 writes them as \udcXX escapes.
    return o.dump(2, ' ', true);
}

MediaRef mediaRef(const fs::path& media, const fs::path& at) {
    const fs::path abs = resolved(media);
    MediaRef m;
    m.absolute = abs.string();
    const fs::path rel = abs.lexically_relative(resolved(at).parent_path());  // os.path.relpath
    if (!rel.empty()) m.relative = rel.string();                              // empty: another drive
    try {
        m.print = fingerprint(abs);  // unreachable media must not block saving the edit
    } catch (const std::exception&) {
    }
    return m;
}

void saveProject(const fs::path& path, const Project& p) {
    Project q = p;
    if (p.media.absolute) {
        if (resolved(path) == fs::path(*p.media.absolute)) throw std::invalid_argument("Choose a separate edit file");
        q.media = mediaRef(*p.media.absolute, path);
    }
    writeAtomic(path, dump(q, false));
}

std::optional<fs::path> locate(const Project& p, const fs::path& projectPath) {
    std::vector<fs::path> tries;
    if (p.media.relative && !p.media.relative->empty()) tries.push_back(resolved(projectPath).parent_path() / *p.media.relative);
    if (p.media.absolute && !p.media.absolute->empty()) tries.push_back(*p.media.absolute);
    for (const fs::path& c : tries) {
        std::error_code ec;
        if (fs::is_regular_file(c, ec)) return resolved(c);
    }
    return std::nullopt;
}

bool matches(const MediaRef& m, const fs::path& candidate) { return !m.print || fingerprint(candidate) == *m.print; }

Settings resolveGrade(const Project& p, const std::vector<Stock>& stocks) {
    const std::string invalid = "Invalid edit settings";
    if (!p.settings.is_object()) throw std::invalid_argument(invalid);
    json s = p.settings;
    if (!p.stockId.empty()) {
        auto it = std::find_if(stocks.begin(), stocks.end(), [&](const Stock& x) { return x.key == p.stockId; });
        if (it == stocks.end())
            throw std::invalid_argument("This film profile is missing. Import the same LUT with the original profile details.");
        s["Stock"] = int(it - stocks.begin()) + 1;  // stocks.ids has '' first
    } else if (s.contains("Stock") && s["Stock"].is_number_integer()) {
        const auto builtins = std::count_if(stocks.begin(), stocks.end(), [](const Stock& x) { return !x.custom; });
        if (s["Stock"].get<int64_t>() > builtins) throw std::invalid_argument("Missing custom film identity");
    }
    std::map<std::string, double> numbers;
    for (const Control& c : controls()) numbers[c.name] = defaultValue(c.name);
    for (const auto& [k, v] : s.items()) {
        const Control* c = findControl(k);
        if (!c || !v.is_number_integer()) throw std::invalid_argument(invalid);
        const int64_t x = v.get<int64_t>(), hi = k == "Stock" ? int64_t(stocks.size()) : c->max;  // limits['Stock']: the registry
        if (x < c->min || x > hi) throw std::invalid_argument(invalid);
        numbers[k] = double(x);
    }
    const int stock = int(numbers["Stock"]);
    if (numbers["Renderer"] == 1 && (stock == 0 || stocks[stock - 1].key != "GOLD_200"))
        throw std::invalid_argument("Physical mode requires Gold 200");
    return Settings(numbers);
}

std::array<double, 2> resolveRange(const Project& p, double duration) {
    const std::array<double, 2> r = p.range.value_or(std::array<double, 2>{0, duration});
    if (duration && !(0 <= r[0] && r[0] < r[1] && r[1] <= duration + .001)) throw std::invalid_argument("Invalid trim range");
    return r;
}

void writeAtomic(const fs::path& path, const std::string& text) {
    // Replace a symlink's target, not the link, and keep an existing file's permissions.
    const fs::path target = resolved(path);
    static std::mt19937_64 rng{std::random_device{}()};
    fs::path tmp;
    FILE* f = nullptr;
    for (int i = 0; !f && i < 100; ++i) {
        char tag[17];
        std::snprintf(tag, sizeof tag, "%016llx", (unsigned long long)rng());
        tmp = target.parent_path() / ("." + target.filename().string() + tag);
        f = std::fopen(tmp.string().c_str(), "wbx");  // exclusive create, as NamedTemporaryFile
    }
    if (!f) throw fs::filesystem_error("Cannot write", target, std::make_error_code(std::errc(errno)));
    try {
        std::error_code ec;
        const auto st = fs::status(target, ec);
        // A new file gets 0600, as 1.0's NamedTemporaryFile.
        fs::permissions(tmp, fs::exists(st) ? st.permissions() : fs::perms::owner_read | fs::perms::owner_write);
        bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size() && std::fflush(f) == 0;
#ifdef _WIN32
        ok = ok && _commit(_fileno(f)) == 0;
#else
        ok = ok && fsync(fileno(f)) == 0;
#endif
        const int err = errno;
        ok = std::fclose(f) == 0 && ok;
        f = nullptr;
        if (!ok) throw fs::filesystem_error("Cannot write", tmp, std::make_error_code(std::errc(err)));
        fs::rename(tmp, target);
    } catch (...) {
        if (f) std::fclose(f);
        std::error_code ec;
        fs::remove(tmp, ec);
        throw;
    }
}

fs::path recoveryDir() {
    const char* dir = std::getenv("LUMEN_RECOVERY_DIR");
    return dir && *dir ? fs::path(dir) : dataDir() / "LumenDesk" / "recovery";
}

static bool isSnapshot(const fs::path& p) {
    const std::string n = p.filename().string();
    return n.size() == 26 && n.ends_with(".lumen") && std::all_of(n.begin(), n.begin() + 20, [](char c) { return c >= '0' && c <= '9'; });
}

std::vector<fs::path> snapshots() {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(recoveryDir(), ec))
        if (isSnapshot(e.path())) out.push_back(e.path());
    std::sort(out.begin(), out.end());
    return out;
}

int64_t handledStamp() {
    try {
        std::string s = slurp(recoveryDir() / "handled");
        const auto a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
        if (a == std::string::npos) return 0;
        s = s.substr(a, b - a + 1);
        size_t used = 0;
        const int64_t v = std::stoll(s, &used);
        return used == s.size() ? v : 0;
    } catch (const std::exception&) {
        return 0;
    }
}

static int64_t nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void markHandled(int64_t stamp) {
    if (!snapshots().empty()) writeAtomic(recoveryDir() / "handled", std::to_string(stamp ? stamp : nowNs()));
}

std::optional<fs::path> pendingSnapshot() {
    const auto s = snapshots();
    if (!s.empty() && std::stoll(s.back().stem().string()) > handledStamp()) return s.back();
    return std::nullopt;
}

fs::path writeSnapshot(const std::function<Project(const fs::path&)>& make) {
    const fs::path root = recoveryDir();
    fs::create_directories(root);
    char name[32];
    std::snprintf(name, sizeof name, "%020lld.lumen", (long long)nowNs());
    const fs::path path = root / name;
    writeAtomic(path, dump(make(path), true));
    auto all = snapshots();
    for (size_t i = 0; i + recoveryKeep < all.size(); ++i) {
        std::error_code ec;
        fs::remove(all[i], ec);
    }
    return path;
}

fs::path keepSnapshot(const fs::path& snapshot) {
    const fs::path kept = snapshot.parent_path() / ("kept-" + snapshot.filename().string());
    fs::rename(snapshot, kept);
    return kept;
}

double Autosave::interval() {
    const char* s = std::getenv("LUMEN_AUTOSAVE");
    return s && *s ? std::stod(s) : 60;
}

// Autosave.state: media, settings without keyframed keys (they follow the playhead), trim, keyframes.
static std::string state(const Project& p) {
    if (!p.media.absolute) return {};
    json s = p.settings;
    if (s.is_object())
        for (const auto& [k, keys] : p.keyframes) s.erase(k);
    json o = {{"media", *p.media.absolute}, {"stock_id", p.stockId}, {"settings", s},
              {"keyframes", json::parse(keyframesJson(p.keyframes).dump())}};
    if (p.range) o["range"] = *p.range;
    return o.dump();
}

void Autosave::mark(const Project* clean) { clean_ = last_ = clean ? state(*clean) : std::string(); }

bool Autosave::dirty(const Project& now) const {
    const std::string s = state(now);
    return !s.empty() && s != clean_;
}

std::optional<fs::path> Autosave::tick(const Project& now) {
    const std::string s = state(now);
    if (s.empty() || s == clean_ || s == last_) return std::nullopt;
    const fs::path path = writeSnapshot([&](const fs::path& at) {
        Project q = now;
        q.media = mediaRef(*now.media.absolute, at);
        return q;
    });
    last_ = s;
    return path;
}

void History::remember(const Edit& before) {
    undo_.push_back(before);
    if (undo_.size() > limit) undo_.erase(undo_.begin());
    redo_.clear();
}

std::optional<Edit> History::undo(const Edit& current) {
    if (undo_.empty()) return std::nullopt;
    redo_.push_back(current);
    Edit e = std::move(undo_.back());
    undo_.pop_back();
    return e;
}

std::optional<Edit> History::redo(const Edit& current) {
    if (redo_.empty()) return std::nullopt;
    undo_.push_back(current);  // 1.0 appends here without trimming to 80
    Edit e = std::move(redo_.back());
    redo_.pop_back();
    return e;
}
