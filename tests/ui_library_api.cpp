// Stand-in for the api/ functions the Library, Recipes and Deliver workspaces call, linked into
// test_ui_library only while lumenapi has no sources (app/library/CMakeLists.txt). It follows the
// 1.0 behaviour the smoke test relies on, in the simplest form; the real lanes replace it.
// ponytail: delete this file once library.h, recipes.h, media.h and export.h are implemented.
#include <QImage>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>
#include "export.h"
#include "library.h"
#include "recipes.h"

using nlohmann::json;

static json readJson(const fs::path& p) {
    std::ifstream f(p);
    return f ? json::parse(f, nullptr, false) : json();
}
static void writeJson(const fs::path& p, const json& j) { std::ofstream(p) << j.dump(2); }

// ---- library.h ----

std::string mediaKind(const fs::path& path) {
    std::string e = path.extension().string();
    for (char& c : e) c = char(std::tolower(c));
    if (e == ".lumen") return "project";
    if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".tif" || e == ".tiff") return "photo";
    if (e == ".mp4" || e == ".mov") return "video";
    return "";
}

Library::Library(fs::path home) : home_(std::move(home)) { fs::create_directories(home_); }
fs::path Library::defaultHome() { return std::getenv("LUMEN_LIBRARY_DIR"); }

void Library::add(const fs::path& p) {
    json s = readJson(home_ / "library.json");
    if (s.is_null()) s = {{"folders", json::array()}, {"files", json::array()}};
    const std::string a = fs::canonical(p).string();
    json& list = s[fs::is_directory(a) ? "folders" : "files"];
    if (std::find(list.begin(), list.end(), a) == list.end()) list.push_back(a);
    writeJson(home_ / "library.json", s);
}

std::vector<std::string> Library::folders() const {
    const json s = readJson(home_ / "library.json");
    return s.is_null() ? std::vector<std::string>{} : s["folders"].get<std::vector<std::string>>();
}

std::vector<std::string> Library::scan(const std::function<bool()>& cancel) {
    json index = json::array();
    for (const std::string& folder : folders())
        for (const auto& e : fs::directory_iterator(folder)) {
            if (cancel()) return {};
            const std::string kind = mediaKind(e.path());
            if (kind.empty()) continue;
            json item = {{"path", e.path().string()}, {"name", e.path().filename().string()}, {"kind", kind}};
            if (kind == "project") {
                const std::string media = readJson(e.path())["media"]["absolute"];
                item["media"] = media;
                item["missing"] = !fs::exists(media);
            } else if (kind == "photo") {
                const QImage im(QString::fromStdString(e.path().string()));
                item["width"] = im.width();
                item["height"] = im.height();
                fs::create_directories(home_ / "thumbs");
                const fs::path thumb = home_ / "thumbs" / (e.path().stem().string() + ".jpg");
                im.scaled(256, 256, Qt::KeepAspectRatio).save(QString::fromStdString(thumb.string()));
                item["thumb"] = thumb.string();
            }
            index.push_back(item);
        }
    writeJson(home_ / "index.json", index);
    return {};
}

std::vector<LibraryItem> Library::search(const std::string& text) const {
    std::vector<LibraryItem> out;
    for (const json& j : readJson(home_ / "index.json")) {
        LibraryItem r{j["path"], j["name"], j["kind"]};
        if (r.name.find(text) == std::string::npos) continue;
        if (j.contains("width")) r.width = j["width"].get<int>(), r.height = j["height"].get<int>(), r.duration = 0;
        if (j.contains("thumb")) r.thumb = j["thumb"].get<std::string>();
        if (j.contains("media")) r.media = j["media"].get<std::string>();
        r.missing = j.value("missing", false);
        out.push_back(r);
    }
    std::ranges::sort(out, [](const auto& a, const auto& b) { return std::pair(a.kind != "project", a.name) < std::pair(b.kind != "project", b.name); });
    return out;
}

int Library::relink(const std::string& oldMedia, const fs::path& newMedia) {
    int n = 0;
    for (const LibraryItem& r : search())
        if (r.media == oldMedia) {
            json d = readJson(r.path);
            d["media"]["absolute"] = fs::canonical(newMedia).string();
            writeJson(r.path, d);
            ++n;
        }
    return n;
}

// ---- recipes.h ----

const std::map<std::string, std::vector<std::string>>& recipeModules() {
    static const std::map<std::string, std::vector<std::string>> m = {
        {"Stock", {"Stock", "Mix"}}, {"Light", {"Exposure", "Highlights", "Whites", "Shadows"}},
        {"Colour", {"Warmth", "Tint", "Vibrance", "Fade"}}, {"Texture", {"Grain", "Size", "Chroma", "Physical", "Gauge"}},
        {"Optics", {"Bloom", "Halation"}}, {"Tube", {"Tube EV"}}};
    return m;
}

std::vector<Recipe> availableRecipes() {
    std::vector<Recipe> out;
    for (const fs::path dir : {fs::path(LUMEN_SOURCE_DIR "/recipes"), fs::path(std::getenv("LUMEN_RECIPE_DIR"))}) {
        if (!fs::is_directory(dir)) continue;
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(dir))
            if (e.path().extension() == ".lrecipe") files.push_back(e.path());
        std::ranges::sort(files);
        for (const fs::path& p : files) {
            const json d = readJson(p);
            Recipe r{d.value("name", p.stem().string()), {}, p};
            for (const auto& [m, keys] : d["modules"].items())
                for (const auto& [k, v] : keys.items())
                    r.modules[m][k] = v.is_string() ? RecipeValue(v.get<std::string>()) : RecipeValue(v.get<int>());
            if (std::ranges::none_of(out, [&](const Recipe& o) { return o.name == r.name; })) out.push_back(r);
        }
    }
    return out;
}

std::vector<std::string> recipeProblems(const Recipe& r, const std::vector<Stock>& stocks) {
    std::vector<std::string> out;
    for (const auto& [m, keys] : r.modules)
        for (const auto& [k, v] : keys)
            if (k == "Stock" && std::ranges::none_of(stocks, [&](const Stock& s) { return s.key == std::get<std::string>(v); }))
                out.push_back("Missing film stock " + std::get<std::string>(v));
    return out;
}

Settings applyRecipe(const Settings& p, const Recipe& r, const std::vector<Stock>& stocks, bool preserve) {
    const auto problems = recipeProblems(r, stocks);
    if (!problems.empty()) throw std::invalid_argument(problems[0]);
    auto numbers = p.numbers();
    for (const auto& [m, keys] : r.modules) {
        for (const std::string& k : recipeModules().at(m)) numbers.erase(k);
        for (const auto& [k, v] : keys)
            if (k == "Stock") {
                for (size_t i = 0; i < stocks.size(); ++i)
                    if (stocks[i].key == std::get<std::string>(v)) numbers[k] = double(i + 1);
            } else numbers[k] = std::get<int>(v);
    }
    if (preserve)
        for (const std::string& k : recipePreserve) numbers[k] = p.number(k);
    return Settings(numbers, p.texts());
}

Recipe captureRecipe(const Settings& p, const std::string& name, const std::vector<std::string>& modules, const std::vector<Stock>&) {
    Recipe r{name, {}, {}};
    for (const std::string& m : modules)
        for (const std::string& k : recipeModules().at(m))
            if (k != "Stock" && p.number(k) != defaultValue(k)) r.modules[m][k] = p.integer(k);
    return r;
}

fs::path saveRecipe(const Recipe& r, bool replace) {
    const fs::path path = fs::path(std::getenv("LUMEN_RECIPE_DIR")) / (r.name + ".lrecipe");
    if (!replace && fs::exists(path))
        throw fs::filesystem_error("save", path, std::make_error_code(std::errc::file_exists));
    json modules = json::object();
    for (const auto& [m, keys] : r.modules)
        for (const auto& [k, v] : keys) modules[m][k] = std::get<int>(v);
    writeJson(path, {{"format_version", 1}, {"name", r.name}, {"modules", modules}});
    return path;
}

// ---- media.h ----

MediaInfo probe(const fs::path& path) {
    MediaInfo m;
    m.path = path.string();
    if (mediaKind(path) == "video") {
        m.still = false, m.width = 64, m.height = 48, m.duration = 1, m.fps = {24, 1};
        return m;
    }
    const QImage im(QString::fromStdString(path.string()));
    if (im.isNull()) throw std::runtime_error("Unsupported file");
    m.width = im.width(), m.height = im.height();
    return m;
}

// ---- export.h ----

std::string normalExtension(const fs::path& p) {
    std::string e = p.extension().string();
    for (char& c : e) c = char(std::tolower(c));
    return e == ".jpeg" ? ".jpg" : e == ".tiff" ? ".tif" : e;
}
bool stillAvailable(const std::string& ext) { return ext != ".exr"; }

const std::vector<Codec>& codecs() {
    static const std::vector<Codec> c = {{"auto", "H.264 · Auto", "mp4", {"nvenc", "x264"}},
                                         {"x264", "H.264 · x264", "mp4", {"x264"}},
                                         {"prores_hq", "ProRes 422 HQ", "mov", {"prores_hq"}}};
    return c;
}
std::vector<std::string> availableCodecs(int, int, Rational) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));  // probing takes a while
    return {"auto", "x264", "prores_hq"};
}
std::string describeExport(const std::string& codec, int, int, Rational fps, bool hasAudio, bool audio) {
    return "Codec  " + codec + "\nFrame rate  " + std::to_string(fps.value()) +
           "\nAudio  " + (!hasAudio ? "None (source has no audio)" : audio ? "AAC 192 kb/s" : "Off");
}

// A slow export: ten steps, cancellable; writes the target (a sequence: its folder).
ExportResult exportMedia(const ExportJob& job, const std::function<void(int)>& progress, const std::function<bool()>& cancel) {
    if (job.target.filename().string().starts_with("fail")) throw std::runtime_error("Video encoding failed");
    for (int i = 1; i <= 10; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        if (cancel()) return {};
        progress(i * 10);
    }
    const bool sequence = probe(job.source).still == false && mediaKind(job.target) == "photo";
    const fs::path out = sequence ? fs::path(job.target).replace_extension() : job.target;
    if (sequence) fs::create_directory(out);
    else std::ofstream(out) << "x";
    return {out, mediaKind(job.target) == "video" ? "x264" : ""};
}
