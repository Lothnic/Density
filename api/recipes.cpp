// 1.0 recipes.py: .lrecipe read/find/apply/capture/save.
#include "recipes.h"
#include "json.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <stdexcept>

namespace fs = std::filesystem;
using nlohmann::json;
using std::string;

namespace {
[[noreturn]] void bad(const string& message) { throw std::invalid_argument(message); }

// ponytail: str.casefold as ASCII lowercase.
string fold(string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Python repr() of a str, for "Unknown recipe 'x'". ponytail: escapes only quotes, \\ and \n\r\t.
string quote(const string& s) {
    const char q = s.find('\'') != string::npos && s.find('"') == string::npos ? '"' : '\'';
    string out(1, q);
    for (char c : s) {
        if (c == '\\' || c == q) out += '\\', out += c;
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out + q;
}

// A recipe value as 1.0 sees it: int stays int; anything else is kept as its Python str() so
// "Stock" can match a registry key and every other key reads "Invalid value".
RecipeValue value(const json& v) {
    if (v.is_number_integer() && !v.is_number_unsigned() && v.get<int64_t>() >= INT32_MIN && v.get<int64_t>() <= INT32_MAX) return v.get<int>();
    if (v.is_number_unsigned() && v.get<uint64_t>() <= INT32_MAX) return v.get<int>();
    if (v.is_string()) return v.get<string>();
    if (v.is_boolean()) return string(v.get<bool>() ? "True" : "False");
    if (v.is_null()) return string("None");
    return v.dump();
}

string show(const RecipeValue& v) { return std::holds_alternative<int>(v) ? std::to_string(std::get<int>(v)) : std::get<string>(v); }

int stockIndex(const std::vector<Stock>& stocks, const string& id) {
    if (id.empty()) return 0;
    for (size_t i = 0; i < stocks.size(); ++i)
        if (stocks[i].key == id) return int(i) + 1;
    return -1;
}

string stockId(const std::vector<Stock>& stocks, int index) {
    if (index < 0 || index > int(stocks.size())) throw std::out_of_range("Stock index out of range");
    return index ? stocks[size_t(index) - 1].key : "";
}

// str.isalnum. ponytail: non-ASCII counts as alphanumeric except Latin-1 symbols and Unicode spaces/punctuation blocks.
bool alnum(char32_t c) {
    if (c < 0x80) return std::isalnum(int(c));
    return !(c < 0xc0 || c == 0xd7 || c == 0xf7 || (c >= 0x2000 && c <= 0x2bff) || c == 0x3000 || (c >= 0x3001 && c <= 0x303f));
}
}  // namespace

const std::map<string, std::vector<string>>& recipeModules() {
    // recipes.MODULES as 1.0 builds it from engine.controls, curves, hsl, straylight and frames.
    static const std::map<string, std::vector<string>> modules = {
        {"Stock", {"Stock", "Mix", "Camera", "Renderer", "Illuminant", "Dev time", "Dev temp", "Discrete sites", "Push pull"}},
        {"Light", {"Exposure", "Midtones", "Whites", "Blacks", "Contrast", "Shadows", "Highlights", "Curve Master 64",
                   "Curve Master 128", "Curve Master 192", "Curve Red 64", "Curve Red 128", "Curve Red 192", "Curve Green 64",
                   "Curve Green 128", "Curve Green 192", "Curve Blue 64", "Curve Blue 128", "Curve Blue 192"}},
        {"Colour", {"Warmth", "Tint", "Vibrance", "Saturation", "Fade", "Red Hue", "Red Saturation", "Red Lightness",
                    "Orange Hue", "Orange Saturation", "Orange Lightness", "Yellow Hue", "Yellow Saturation",
                    "Yellow Lightness", "Green Hue", "Green Saturation", "Green Lightness", "Aqua Hue", "Aqua Saturation",
                    "Aqua Lightness", "Blue Hue", "Blue Saturation", "Blue Lightness", "Purple Hue", "Purple Saturation",
                    "Purple Lightness", "Magenta Hue", "Magenta Saturation", "Magenta Lightness"}},
        {"Texture", {"Grain", "Size", "Chroma", "Seed", "Grain ISO", "Dust", "Analogize", "Push", "Flash", "Grain shadows",
                     "Grain midtones", "Grain highlights", "Crispness", "Dye diffusion", "Flicker", "Weave", "Jitter",
                     "Breathing", "Film fps", "Dust life", "Scratches", "Scratch drift", "Physical", "Gauge"}},
        {"Optics", {"Bloom", "Halation", "Vignette", "Acutance", "Vintage Lens", "Halation threshold", "Clip boost",
                    "Broad halo", "AH backing", "Leak", "Leak warmth", "Leak spread", "Burn", "Burn warmth", "Burn reach"}},
        {"Frames", {"Frame style", "Frame border", "Frame corners", "Gate softness", "Gate roughness", "Gate glow",
                    "Hole glow", "Hole warmth", "Gate flicker", "Gate leaks", "Instant texture", "Instant sheen",
                    "Instant chemistry", "Instant scratches", "Instant margin"}},
        {"Expired", {"Years", "Storage", "Character", "Texture", "Mottle", "Edge Fog", "Lab correction", "Roll"}},
        {"Diffuse", {"Filter", "Strength", "Filter warmth"}},
        {"Prints", {"Output", "Paper", "Print exposure", "Print contrast", "Grade", "Paper warmth", "Shadow toner",
                    "Highlight toner", "Shadows tone", "Highlights tone", "White point", "Black point", "Sharpen"}},
        {"Tube", {"Tube EV", "Traps", "Beam", "Fatigue"}},
    };
    return modules;
}

fs::path recipeDir() {
    if (const char* dir = std::getenv("LUMEN_RECIPE_DIR"); dir && *dir) return dir;
    return fs::path(dataDir()) / "LumenDesk" / "recipes";
}

fs::path builtinRecipeDir() { return fs::path(shareDir()) / "recipes"; }

Recipe readRecipe(const fs::path& path) {
    if (fs::file_size(path) > 1 << 20) bad("Recipe file is too large");
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + path.string());
    json d;
    try {
        d = parseJson(in);
    } catch (const json::parse_error& e) {
        bad(e.what());
    }
    const string file = path.filename().string();
    if (!d.is_object() || !d.contains("modules") || !d["modules"].is_object() ||
        !std::all_of(d["modules"].begin(), d["modules"].end(), [](const json& m) { return m.is_object(); }))
        bad(file + " is not a recipe");
    const json v = d.value("format_version", json(1));
    if (!v.is_number_integer() || (v.is_number_unsigned() ? v.get<uint64_t>() > uint64_t(recipeFormatVersion)
                                                          : v.get<int64_t>() > recipeFormatVersion))
        bad(file + " needs a newer Lumen Desk");
    // ponytail: tolerant reader, extra top-level fields (author, notes, ...) are ignored.
    Recipe r;
    const json name = d.value("name", json());
    const bool falsy = name.is_null() || name == "" || name == 0 || name == 0.0 || name == false || (name.is_structured() && name.empty());
    r.name = falsy ? path.stem().string() : show(value(name));
    for (const auto& [module, keys] : d["modules"].items())
        for (const auto& [k, v] : keys.items()) r.modules[module][k] = value(v);
    r.path = path;
    return r;
}

std::vector<Recipe> availableRecipes() {
    std::vector<Recipe> out;
    std::set<string> names;
    for (const fs::path& folder : {builtinRecipeDir(), recipeDir()}) {
        std::vector<fs::path> paths;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(folder, ec))
            if (e.path().filename().string().ends_with(".lrecipe")) paths.push_back(e.path());
        std::sort(paths.begin(), paths.end());
        for (const auto& path : paths) {
            try {
                Recipe r = readRecipe(path);
                if (names.insert(r.name).second) out.push_back(std::move(r));
            } catch (const std::exception&) {
            }
        }
    }
    return out;
}

Recipe findRecipe(const string& nameOrPath) {
    std::error_code ec;
    if (fs::is_regular_file(nameOrPath, ec)) return readRecipe(nameOrPath);
    for (Recipe& r : availableRecipes())
        if (fold(r.name) == fold(nameOrPath)) return r;
    bad("Unknown recipe " + quote(nameOrPath));
}

std::vector<string> recipeProblems(const Recipe& r, const std::vector<Stock>& stocks) {
    std::vector<string> out;
    for (const auto& [module, keys] : r.modules)
        for (const auto& [k, v] : keys) {
            const Control* c = findControl(k);
            if (k == "Stock") {
                if (!std::holds_alternative<string>(v) || stockIndex(stocks, std::get<string>(v)) < 0) out.push_back("Missing film stock " + show(v));
            } else if (!c) out.push_back("Unsupported setting " + k);
            else if (!std::holds_alternative<int>(v) || std::get<int>(v) < c->min || std::get<int>(v) > c->max)
                out.push_back("Invalid value for " + k);
        }
    return out;
}

Settings applyRecipe(const Settings& p, const Recipe& r, const std::vector<Stock>& stocks, bool preserve) {
    string problems;
    for (const string& m : recipeProblems(r, stocks))
        if (!m.starts_with("Unsupported")) problems += (problems.empty() ? "" : "; ") + m;
    if (!problems.empty()) bad(problems);
    auto numbers = p.numbers();
    auto texts = p.texts();
    for (const auto& [name, keys] : r.modules) {
        if (auto owned = recipeModules().find(name); owned != recipeModules().end())
            for (const string& k : owned->second) numbers[k] = defaultValue(k);
        for (const auto& [k, v] : keys) {
            if (k == "Stock") numbers[k] = stockIndex(stocks, std::get<string>(v));
            else if (findControl(k)) numbers[k] = std::get<int>(v);
        }
    }
    if (preserve)
        for (const string& k : recipePreserve) numbers[k] = p.number(k);
    Settings out(numbers, texts);
    if (out.integer("Renderer") == 1 && stockId(stocks, out.integer("Stock")) != "GOLD_200") numbers["Renderer"] = 0;
    if (out.integer("Stock") != p.integer("Stock")) {  // 2.0: drop the old stock's resolved profile.* keys
        std::erase_if(numbers, [](const auto& kv) { return kv.first.starts_with("profile."); });
        std::erase_if(texts, [](const auto& kv) { return kv.first.starts_with("profile."); });
        return withStock(Settings(numbers, texts), stocks);
    }
    return Settings(numbers, texts);
}

Recipe captureRecipe(const Settings& p, const string& name, const std::vector<string>& modules, const std::vector<Stock>& stocks) {
    const Settings e = p.effective();
    Recipe r;
    r.name = name;
    for (const string& mod : modules) {
        auto& m = r.modules[mod];
        for (const string& k : recipeModules().at(mod))
            if (e.number(k) != defaultValue(k)) m[k] = int(std::lround(e.number(k)));
        if (m.count("Stock") || mod == "Stock") m["Stock"] = stockId(stocks, e.integer("Stock"));
    }
    return r;
}

fs::path saveRecipe(const Recipe& r, bool replace) {
    const fs::path folder = recipeDir();
    fs::create_directories(folder);
    std::u32string code;
    utf8(r.name, &code);
    string stem;
    for (char32_t c : code) {
        if (alnum(c) || c == ' ' || c == '-' || c == '_') {
            // re-encode the code point as UTF-8
            if (c < 0x80) stem += char(c);
            else if (c < 0x800) stem += char(0xc0 | c >> 6), stem += char(0x80 | (c & 63));
            else if (c < 0x10000) stem += char(0xe0 | c >> 12), stem += char(0x80 | (c >> 6 & 63)), stem += char(0x80 | (c & 63));
            else stem += char(0xf0 | c >> 18), stem += char(0x80 | (c >> 12 & 63)), stem += char(0x80 | (c >> 6 & 63)), stem += char(0x80 | (c & 63));
        } else stem += '_';
    }
    stem.erase(0, stem.find_first_not_of(' '));
    stem.erase(stem.find_last_not_of(' ') + 1);
    if (stem.empty()) stem = "Recipe";
    const fs::path path = folder / (stem + ".lrecipe");
    // 1.0 writes module keys in MODULES order (capture walks it); keys a module does not own follow.
    nlohmann::ordered_json modules = nlohmann::ordered_json::object();
    for (const auto& [mod, keys] : r.modules) {
        auto& out = modules[mod] = nlohmann::ordered_json::object();
        auto put = [&](const string& k) {
            const RecipeValue& v = keys.at(k);
            if (std::holds_alternative<int>(v)) out[k] = std::get<int>(v);
            else out[k] = std::get<string>(v);
        };
        auto owned = recipeModules().find(mod);
        std::set<string> done;
        if (owned != recipeModules().end())
            for (const string& k : owned->second)
                if (keys.count(k)) put(k), done.insert(k);
        for (const auto& [k, v] : keys)
            if (!done.count(k)) put(k);
    }
    nlohmann::ordered_json doc = {{"format_version", recipeFormatVersion}, {"name", r.name}, {"modules", modules}};
    std::FILE* f = std::fopen(path.c_str(), replace ? "wb" : "wbx");
    if (!f && !replace && fs::exists(path))  // 1.0 FileExistsError: callers ask before replacing
        throw fs::filesystem_error("File exists", path, std::make_error_code(std::errc::file_exists));
    if (!f) throw std::runtime_error("Cannot write " + path.string());
    const string text = doc.dump(2, ' ', true);
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !ok) throw std::runtime_error("Cannot write " + path.string());
    return path;
}
