// batch.main: apply one saved grade or stock recipe to local media, without a GUI.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include "cli.h"
#include "export.h"
#include "media.h"
#include "project.h"
#include "recipes.h"
#include "scheduler.h"

namespace fs = std::filesystem;
using std::string;

namespace {

std::atomic<bool> stopped{false};  // KeyboardInterrupt

int usage(const string& message) {
    std::fprintf(stderr, "%slumen-cli: error: %s\n", usageText, message.c_str());
    return 2;
}

// grade_for: the grade before finishGrade's checks. A project also brings its keyframes.
Settings gradeFor(const BatchArgs& a, const std::vector<Stock>& stocks, Keyframes& keys) {
    Settings p;
    if (a.tube) {
        p = Settings({{"Renderer", 2}});
    } else if (a.physicalGold) {
        const auto gold = std::find_if(stocks.begin(), stocks.end(), [](const Stock& s) { return s.key == "GOLD_200"; });
        p = Settings({{"Renderer", 1}, {"Stock", double(gold - stocks.begin() + 1)}, {"Grain", 32}, {"Size", 4}, {"Halation", 15}});
    } else if (a.project) {
        const Project project = readProject(*a.project);  // ignores its media and trim
        p = resolveGrade(project, stocks);
        keys = project.keyframes;
    } else {
        const string name = a.preset.value_or("Clean");
        bool found = false;
        for (const auto& [look, settings] : looks(stocks))
            if (look == name) p = settings, found = true;
        if (!found) throw std::invalid_argument("Unknown preset '" + name + "'. Run --list-presets to see available names.");
    }
    if (a.recipe) p = applyRecipe(p, findRecipe(*a.recipe), stocks, a.keepExposureWb);
    return finishGrade(p, a, stocks);
}

void exportOne(const fs::path& src, const BatchArgs& a, const Settings& grade, const Keyframes& keys, const string& tag) {
    if (!fs::is_regular_file(src)) throw std::invalid_argument("Input is missing or is not a regular file");
    const MediaInfo media = probe(src);
    string codec = a.codec.value_or(std::getenv("LUMEN_ENCODER") ? std::getenv("LUMEN_ENCODER") : "x264");
    codec.erase(0, codec.find_first_not_of(" \t\n\r\f\v"));
    codec.erase(codec.find_last_not_of(" \t\n\r\f\v") + 1);
    std::transform(codec.begin(), codec.end(), codec.begin(), [](unsigned char c) { return std::tolower(c); });
    string ext = a.format;
    if (!media.still) {
        ext = a.sequence.value_or("mp4");
        if (!a.sequence)
            for (const Codec& c : codecs())
                if (codec == c.key) ext = c.container;
    }
    const fs::path dest = *a.output / (src.stem().string() + "_lumen." + ext);
    if (fs::exists(fs::symlink_status(dest))) throw std::runtime_error("Output already exists at " + dest.string());
    if (!media.still && (a.start >= media.duration || (a.end && *a.end > media.duration + .001))) {
        char text[96];
        std::snprintf(text, sizeof text, "Trim exceeds clip duration of %.3f seconds", media.duration);
        throw std::invalid_argument(text);
    }
    Progress progress;
    ExportJob job;
    job.source = src;
    job.target = dest;
    job.grade = grade;
    job.keyframes = keys;
    job.start = media.still ? 0 : a.start;
    job.end = media.still ? std::nullopt : a.end;
    job.codec = a.codec.value_or("");
    const ExportResult result = exportMedia(
        job,
        [&](int pct) {
            if (progress.step(pct)) std::fprintf(stderr, "%s %d%%\n", tag.c_str(), pct), std::fflush(stderr);
        },
        [] { return stopped.load(); });
    if (stopped) return;
    if (!result.encoder.empty()) std::fprintf(stderr, "%s  Encoder  %s\n", tag.c_str(), result.encoder.c_str());
    if (result.output) std::printf("%s\n", result.output->string().c_str()), std::fflush(stdout);
}

}  // namespace

int runBatch(const std::vector<string>& argv) {
    BatchArgs a;
    try {
        a = parseArgs(argv);
        // stills.PHOTO / SEQUENCE list only the formats this build writes; vcodec.CODECS the codecs.
        if (!stillAvailable("." + a.format)) throw UsageError("argument --format: invalid choice: '" + a.format + "'");
        if (a.sequence && !stillAvailable("." + *a.sequence))
            throw UsageError("argument --sequence: invalid choice: '" + *a.sequence + "'");
        if (a.codec && std::none_of(codecs().begin(), codecs().end(), [&](const Codec& c) { return *a.codec == c.key; }))
            throw UsageError("argument --codec: invalid choice: '" + *a.codec + "'");
    } catch (const UsageError& e) {
        return usage(e.what());
    }
    if (a.help) {
        std::printf("%s%s", usageText, helpText);
        return 0;
    }
    std::vector<Stock> stocks;
    try {
        stocks = loadStocks(LUMEN_SOURCE_DIR, profileDir());
    } catch (const std::exception& e) {
        return usage(e.what());
    }
    if (a.listPresets) {
        for (const auto& [name, settings] : looks(stocks)) std::printf("%s\n", name.c_str());
        for (const Recipe& r : availableRecipes()) std::printf("recipe: %s\n", r.name.c_str());
        return 0;
    }
    if (a.inputs.empty() || !a.output) return usage("Supply at least one input and an output folder with -o");
    if (!std::isfinite(a.start) || a.start < 0 || (a.end && (!std::isfinite(*a.end) || *a.end <= a.start)))
        return usage("Trim times must be finite, with 0 <= start < end");
    Settings grade;
    Keyframes keys;
    string device;
    try {
        grade = gradeFor(a, stocks, keys);
        device = deviceLabel(backendFromEnv(), grade);
        if (fs::exists(*a.output) && !fs::is_directory(*a.output)) throw std::runtime_error("File exists: " + a.output->string());
        fs::create_directories(*a.output);
    } catch (const std::exception& e) {
        return usage(e.what());
    }
    const int renderer = grade.integer("Renderer");
    if (renderer) device = renderer == 2 ? "Tube CPU" : "Physical CPU";
    std::fprintf(stderr, "Renderer  %s\n", device.c_str());
    if (a.physical.value_or(0) && !grade.integer("Grain"))
        std::fprintf(stderr, "Grain is zero. Use --grain 32 to see the physical grain effect.\n");
    grade = withStock(grade, stocks);
    std::signal(SIGINT, [](int) { stopped = true; });
    const size_t total = a.inputs.size();
    size_t failures = 0;
    for (size_t index = 1; index <= total; ++index) {
        const fs::path& src = a.inputs[index - 1];
        const string tag = "[" + std::to_string(index) + "/" + std::to_string(total) + "] " + src.string();
        std::fprintf(stderr, "%s\n", tag.c_str());
        try {
            exportOne(src, a, grade, keys, tag);
        } catch (const std::exception& e) {
            ++failures;
            std::fprintf(stderr, "%s  Failed  %s\n", tag.c_str(), e.what());
        }
        if (stopped) {
            std::fprintf(stderr, "Stopped. Earlier completed files are preserved.\n");
            return 130;
        }
    }
    std::fprintf(stderr, "%zu rendered, %zu failed\n", total - failures, failures);
    return failures ? 1 : 0;
}
