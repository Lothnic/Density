// batch.py argument parsing, engine.looks and grade_for's checks (core only).
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include "cli.h"
#include "export.h"

using std::string;

const char* const usageText =
    "usage: lumen-cli [-h] [-o DIR] [--list-presets]\n"
    "                 [--preset NAME | --tube | --physical-gold | --project FILE]\n"
    "                 [--recipe NAME|FILE] [--keep-exposure-wb] [--physical | --classic]\n"
    "                 [--grain GRAIN] [--seed SEED] [--format {png,jpg,webp,tif,exr}]\n"
    "                 [--sequence {png,tif,exr}] [--start START] [--end END] [--codec CODEC]\n"
    "                 [FILE ...]\n";

const char* const helpText =
    "\nRender photos and videos into a folder. Existing outputs are never replaced.\n\n"
    "positional arguments:\n"
    "  FILE                  one or more photos, camera RAW files or clips\n\n"
    "options:\n"
    "  -h, --help            show this help message and exit\n"
    "  -o, --output DIR      destination folder, created if missing\n"
    "  --list-presets        list look and stock names, then exit\n"
    "  --preset, --look NAME named look or stock (default Clean)\n"
    "  --tube                simulate a colour tube camera with time-dependent target charge\n"
    "  --physical-gold       render the Gold 200 negative and scan simulation\n"
    "  --project FILE        read only the grade from a .lumen edit, ignoring its media and trim\n"
    "  --recipe NAME|FILE    apply a recipe (.lrecipe file or recipe name) on top of the grade\n"
    "  --keep-exposure-wb    with --recipe, keep the grade exposure and white balance\n"
    "  --physical            use physical grain\n"
    "  --classic             use classic grain\n"
    "  --grain GRAIN         override grain amount (0-100)\n"
    "  --seed SEED           override grain seed (0-9999)\n"
    "  --format FORMAT       photo output format (default png)\n"
    "  --sequence FORMAT     write clips as numbered frames in <stem>_lumen/\n"
    "  --start START         start of each clip in seconds\n"
    "  --end END             end of each clip in seconds (default full duration)\n"
    "  --codec CODEC         video codec (default LUMEN_ENCODER, else x264); mov for ProRes and DNxHR\n\n"
    "Examples\n"
    "  lumen-cli --list-presets\n"
    "  lumen-cli -o renders --preset \"Harvest 200\" --physical --seed 42 photo.jpg video.mp4\n"
    "  lumen-cli -o prints --project grade.lumen --format jpg *.png\n\n"
    "Output names use <stem>_lumen.<format>, .mp4 or .mov. Each input starts with the\n"
    "same seed. LUMEN_BACKEND selects the renderer. LUMEN_ENCODER selects the\n"
    "video encoder. Output paths go to stdout and progress goes to stderr.\n";

namespace {

string repr(const string& s) { return "'" + s + "'"; }  // ponytail: Python repr without escapes

// argparse type=int / type=float: the whole string must convert.
int toInt(const string& flag, const string& v) {
    char* end = nullptr;
    errno = 0;
    const long n = std::strtol(v.c_str(), &end, 10);
    if (v.empty() || *end || errno || n != int(n)) throw UsageError("argument " + flag + ": invalid int value: " + repr(v));
    return int(n);
}

double toFloat(const string& flag, const string& v) {
    char* end = nullptr;
    const double x = std::strtod(v.c_str(), &end);
    if (v.empty() || *end) throw UsageError("argument " + flag + ": invalid float value: " + repr(v));
    return x;
}

string choice(const string& flag, const string& v, const std::vector<string>& from) {
    string list;
    for (const auto& c : from) {
        if (c == v) return v;
        list += (list.empty() ? "" : ", ") + repr(c);
    }
    throw UsageError("argument " + flag + ": invalid choice: " + repr(v) + " (choose from " + list + ")");
}

// argparse mutually exclusive groups.
void exclusive(string& seen, const string& flag) {
    if (!seen.empty() && seen != flag) throw UsageError("argument " + flag + ": not allowed with argument " + seen);
    seen = flag;
}

}  // namespace

BatchArgs parseArgs(const std::vector<string>& argv) {
    BatchArgs a;
    std::vector<string> photo, sequence;
    for (const auto& f : stillFormats) photo.push_back(f.ext + 1);
    for (const char* e : sequenceExtensions) sequence.push_back(e + 1);
    string grade, mode;
    bool positional = false;
    for (size_t i = 0; i < argv.size(); ++i) {
        string arg = argv[i];
        if (positional || arg == "-" || arg.empty() || arg[0] != '-') {
            a.inputs.emplace_back(arg);
            continue;
        }
        if (arg == "--") {
            positional = true;
            continue;
        }
        std::optional<string> inline_;
        if (arg.starts_with("--") && arg.find('=') != string::npos) {
            inline_ = arg.substr(arg.find('=') + 1);
            arg.resize(arg.find('='));
        } else if (!arg.starts_with("--") && arg.size() > 2) {  // -oDIR
            inline_ = arg.substr(2);
            arg.resize(2);
        }
        const string flag = arg == "-o" ? "--output" : arg == "--look" ? "--preset" : arg == "-h" ? "--help" : arg;
        auto value = [&]() -> string {
            if (inline_) return *inline_;
            // argparse: a following option (not a negative number) leaves this one without a value.
            if (i + 1 >= argv.size() || (argv[i + 1].size() > 1 && argv[i + 1][0] == '-' &&
                                          !(std::isdigit((unsigned char)argv[i + 1][1]) || argv[i + 1][1] == '.')))
                throw UsageError("argument " + flag + ": expected one argument");
            return argv[++i];
        };
        auto bare = [&] {
            if (inline_) throw UsageError("argument " + flag + ": ignored explicit argument " + repr(*inline_));
        };
        if (flag == "--help") bare(), a.help = true;
        else if (flag == "--list-presets") bare(), a.listPresets = true;
        else if (flag == "--keep-exposure-wb") bare(), a.keepExposureWb = true;
        else if (flag == "--tube") bare(), exclusive(grade, flag), a.tube = true;
        else if (flag == "--physical-gold") bare(), exclusive(grade, flag), a.physicalGold = true;
        else if (flag == "--physical") bare(), exclusive(mode, flag), a.physical = 1;
        else if (flag == "--classic") bare(), exclusive(mode, flag), a.physical = 0;
        else if (flag == "--output") a.output = value();
        else if (flag == "--preset") exclusive(grade, flag), a.preset = value();
        else if (flag == "--project") exclusive(grade, flag), a.project = value();
        else if (flag == "--recipe") a.recipe = value();
        else if (flag == "--grain") a.grain = toInt(flag, value());
        else if (flag == "--seed") a.seed = toInt(flag, value());
        else if (flag == "--format") a.format = choice(flag, value(), photo);
        else if (flag == "--sequence") a.sequence = choice(flag, value(), sequence);
        else if (flag == "--start") a.start = toFloat(flag, value());
        else if (flag == "--end") a.end = toFloat(flag, value());
        else if (flag == "--codec") a.codec = value();
        else throw UsageError("unrecognized arguments: " + argv[i]);
    }
    return a;
}

std::vector<std::pair<string, Settings>> looks(const std::vector<Stock>& stocks) {
    using M = std::map<string, double>;
    std::vector<std::pair<string, M>> out = {
        {"Clean", {}},
        {"Amber 200", {{"Warmth", 26}, {"Contrast", 14}, {"Shadows", 12}, {"Saturation", 12}, {"Grain", 26}, {"Size", 3}, {"Chroma", 15}, {"Halation", 24}, {"Fade", 9}}},
        {"Blue hour 800", {{"Warmth", -32}, {"Contrast", 25}, {"Shadows", 15}, {"Highlights", -18}, {"Grain", 45}, {"Size", 5}, {"Chroma", 32}, {"Halation", 60}, {"Bloom", 22}, {"Vignette", 24}}},
        {"Soft portrait", {{"Warmth", 13}, {"Saturation", -17}, {"Contrast", -8}, {"Fade", 15}, {"Bloom", 27}, {"Grain", 17}, {"Size", 2}}},
        {"Ink 400", {{"Saturation", -100}, {"Contrast", 42}, {"Grain", 39}, {"Size", 4}, {"Shadows", -9}, {"Vignette", 22}}},
        {"Coastal slide", {{"Saturation", 40}, {"Contrast", 32}, {"Warmth", -8}, {"Grain", 12}, {"Highlights", -15}}},
        {"Home movie", {{"Warmth", 32}, {"Fade", 28}, {"Grain", 50}, {"Size", 6}, {"Chroma", 27}, {"Weave", 37}, {"Flicker", 44}, {"Dust", 40}, {"Bloom", 27}, {"Vignette", 48}}}};
    auto put = [&](const string& name, const M& m) {  // dict update: a known name keeps its place
        for (auto& [k, v] : out)
            if (k == name) return void(v = m);
        out.emplace_back(name, m);
    };
    // stock_recipe. ponytail: stocks.label's trademark prefixes only rename private assets, which 2.0 never loads.
    for (size_t i = 0; i < stocks.size(); ++i) {
        const Stock& r = stocks[i];
        const double index = double(i + 1);
        if (r.custom) {
            const bool creative = r.kind == "creative";
            put(r.name, {{"Stock", index}, {"Camera", 0}, {"Grain", creative ? 0 : 32}, {"Size", 4}, {"Chroma", 0},
                         {"Halation", 0}, {"Bloom", 0}, {"Physical", creative ? 0 : 1}});
        } else {  // Python round(): half to even, as nearbyint in the default rounding mode
            put(r.name, {{"Stock", index}, {"Grain", 32}, {"Size", 4}, {"Chroma", 0},
                         {"Halation", std::nearbyint(std::min(100.0, r.strength * 60))}, {"Bloom", std::nearbyint(100 * r.bloom)}});
        }
    }
    // stocks.aliases: old display names that projects and scripts may still use.
    for (const auto& [alias, name] : {std::pair<string, string>{"Kodak Gold 200", "Harvest 200"}})
        for (size_t i = 0; i < out.size(); ++i)
            if (out[i].first == name) {
                put(alias, M(out[i].second));
                break;
            }
    std::vector<std::pair<string, Settings>> result;
    for (auto& [name, m] : out) result.emplace_back(name, Settings(m));
    return result;
}

Settings finishGrade(const Settings& grade, const BatchArgs& a, const std::vector<Stock>& stocks) {
    for (const auto& [key, value] : grade.texts())
        if (!key.starts_with("profile.")) throw std::invalid_argument("Invalid setting " + repr(key));
    for (const auto& [key, value] : grade.numbers()) {
        if (key.starts_with("profile.")) continue;
        const Control* c = findControl(key);
        const int hi = key == "Stock" ? int(stocks.size()) : c ? c->max : 0;  // lab.other: Stock = len(profiles)
        if (!c || value != std::floor(value) || value < c->min || value > hi)
            throw std::invalid_argument("Invalid setting " + repr(key));
    }
    Settings p = grade;
    const std::pair<const char*, std::optional<int>> overrides[] = {{"Grain", a.grain}, {"Seed", a.seed}, {"Physical", a.physical}};
    for (const auto& [key, value] : overrides) {
        if (!value) continue;
        const Control* c = findControl(key);
        if (*value < c->min || *value > c->max)
            throw std::invalid_argument(string(key) + " must be between " + std::to_string(c->min) + " and " + std::to_string(c->max));
        p = p.with(key, *value);
    }
    const int stock = p.integer("Stock");
    if (p.integer("Renderer") == 1 && (stock < 1 || stocks[size_t(stock) - 1].key != "GOLD_200"))
        throw std::invalid_argument("Physical mode requires Gold 200");
    return p;
}
