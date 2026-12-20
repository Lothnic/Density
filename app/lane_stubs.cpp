// ponytail: stand-ins for the api/ functions the Desk calls, built only while lumenapi is still an
// INTERFACE library (no lane merged). They cover the subset the shell test drives (flat v5 projects,
// still images, history). Delete this file and its CMake line when the project, keyframes, media and
// scheduler lanes merge; a duplicate-symbol link error means that time has come.
#include <QImageReader>
#include <fstream>
#include <regex>
#include "project.h"
#include "scheduler.h"

using nlohmann::json;

Project readProject(const fs::path& path) {
    std::ifstream f(path);
    const json d = json::parse(f, nullptr, false);
    if (!d.is_object() || !d.contains("version") || !d["version"].is_number_integer() || d["version"] < 1 || d["version"] > 5)
        throw std::invalid_argument("Unsupported project version");
    Project p;
    const json m = d["version"] < 5 && !d.value("media", json()).is_object() ? json{{"relative", nullptr}, {"absolute", d.value("media", json())}}
                                                                              : d.value("media", json());
    if (!m.is_object()) throw std::invalid_argument("Invalid project media");
    for (const char* k : {"relative", "absolute"}) {
        if (m.contains(k) && !m[k].is_null() && !m[k].is_string()) throw std::invalid_argument("Invalid project media");
        if (m.contains(k) && m[k].is_string()) (k[0] == 'r' ? p.media.relative : p.media.absolute) = m[k].get<std::string>();
    }
    if (m.contains("sha256")) p.media.print = Fingerprint{m.value("size", int64_t(0)), m["sha256"].get<std::string>()};
    p.stockId = d.value("stock_id", json("")).is_string() ? d.value("stock_id", "") : "";
    p.settings = d.value("settings", json::object());
    if (d.contains("range") && d["range"].is_array() && d["range"].size() == 2) p.range = {d["range"][0].get<double>(), d["range"][1].get<double>()};
    if (d.contains("project") && d["project"].is_string()) p.project = d["project"].get<std::string>();
    return p;
}

MediaRef mediaRef(const fs::path& media, const fs::path& at) {
    const fs::path abs = fs::absolute(media);
    return {fs::relative(abs, fs::absolute(at).parent_path()).string(), abs.string(), std::nullopt};
}

void saveProject(const fs::path& path, const Project& p) {
    json d{{"version", projectVersion}, {"stock_id", p.stockId}, {"settings", p.settings}};
    if (p.range) d["range"] = *p.range;
    const MediaRef m = mediaRef(p.media.absolute.value_or(""), path);
    d["media"] = {{"relative", *m.relative}, {"absolute", *m.absolute}};
    if (p.project) d["project"] = *p.project;
    writeAtomic(path, d.dump(2));
}

void writeAtomic(const fs::path& path, const std::string& text) {
    const fs::path tmp = path.string() + ".tmp";
    std::ofstream(tmp) << text;
    fs::rename(tmp, path);
}

std::optional<fs::path> locate(const Project& p, const fs::path& projectPath) {
    for (const auto& c : {p.media.relative ? fs::absolute(projectPath).parent_path() / *p.media.relative : fs::path(),
                          fs::path(p.media.absolute.value_or(""))})
        if (!c.empty() && fs::is_regular_file(c)) return fs::canonical(c);
    return std::nullopt;
}

bool matches(const MediaRef& m, const fs::path& candidate) { return !m.print || fs::file_size(candidate) == uint64_t(m.print->size); }

Settings resolveGrade(const Project& p, const std::vector<Stock>& stocks) {
    std::map<std::string, double> n;
    for (const auto& [k, v] : p.settings.items()) {
        const Control* c = findControl(k);
        if (!c || !v.is_number_integer() || v < c->min || v > c->max) throw std::invalid_argument("Invalid edit settings");
        n[k] = v.get<int>();
    }
    if (!p.stockId.empty()) {
        const auto it = std::find_if(stocks.begin(), stocks.end(), [&](const Stock& s) { return s.key == p.stockId; });
        if (it == stocks.end()) throw std::invalid_argument("This film profile is missing. Import the same LUT with the original profile details.");
        n["Stock"] = double(it - stocks.begin() + 1);
    }
    return Settings(n);
}

std::array<double, 2> resolveRange(const Project& p, double duration) {
    const auto r = p.range.value_or(std::array<double, 2>{0, duration});
    if (duration && !(0 <= r[0] && r[0] < r[1] && r[1] <= duration + .001)) throw std::invalid_argument("Invalid trim range");
    return r;
}

fs::path recoveryDir() { return fs::path(qEnvironmentVariable("LUMEN_RECOVERY_DIR", "/tmp/lumen-recovery").toStdString()); }

std::vector<fs::path> snapshots() {
    std::vector<fs::path> s;
    if (fs::is_directory(recoveryDir()))
        for (const auto& e : fs::directory_iterator(recoveryDir()))
            if (std::regex_match(e.path().filename().string(), std::regex("[0-9]{20}\\.lumen"))) s.push_back(e.path());
    std::sort(s.begin(), s.end());
    return s;
}

int64_t handledStamp() {
    std::ifstream f(recoveryDir() / "handled");
    int64_t v = 0;
    f >> v;
    return v;
}

void markHandled(int64_t stamp) {
    if (snapshots().empty()) return;
    if (!stamp) stamp = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    writeAtomic(recoveryDir() / "handled", std::to_string(stamp));
}

std::optional<fs::path> pendingSnapshot() {
    const auto s = snapshots();
    if (s.empty() || std::stoll(s.back().stem().string()) <= handledStamp()) return std::nullopt;
    return s.back();
}

fs::path keepSnapshot(const fs::path& snapshot) {
    const fs::path kept = snapshot.parent_path() / ("kept-" + snapshot.filename().string());
    fs::rename(snapshot, kept);
    return kept;
}

double Autosave::interval() { return 0; }
void Autosave::mark(const Project*) {}
std::optional<fs::path> Autosave::tick(const Project&) { return std::nullopt; }

void History::remember(const Edit& before) {
    undo_.push_back(before);
    if (undo_.size() > limit) undo_.erase(undo_.begin());
    redo_.clear();
}
std::optional<Edit> History::undo(const Edit& current) {
    if (undo_.empty()) return std::nullopt;
    redo_.push_back(current);
    const Edit e = undo_.back();
    undo_.pop_back();
    return e;
}
std::optional<Edit> History::redo(const Edit& current) {
    if (redo_.empty()) return std::nullopt;
    undo_.push_back(current);
    const Edit e = redo_.back();
    redo_.pop_back();
    return e;
}

Keyframes cleanKeyframes(Keyframes kf) { return kf; }
Settings evaluate(const Settings& p, const Keyframes&, double) { return p; }

MediaInfo probe(const std::filesystem::path& path) {
    QImageReader r(QString::fromStdString(path.string()));
    r.setAutoTransform(true);
    const QSize size = r.size();
    if (!size.isValid()) throw std::runtime_error("Unsupported media");
    MediaInfo m;
    m.path = fs::canonical(path).string();
    m.width = size.width();
    m.height = size.height();
    return m;
}

BackendChoice backendFromEnv() { return BackendChoice::Cpu; }
std::string deviceLabel(BackendChoice, const Settings& s) {
    const int r = s.integer("Renderer");
    return r == 2 ? "Tube · CPU" : r == 1 ? "Physical · CPU" : "CPU";
}
