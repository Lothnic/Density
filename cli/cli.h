#pragma once
// lumen-cli batch mode: 1.0 batch.py. args.cpp holds the parts that need only the core (argument
// parsing, engine.looks, grade_for's checks); batch.cpp runs the render through the api/ modules.
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "lut.h"
#include "settings.h"

struct BatchArgs {
    std::vector<std::filesystem::path> inputs;
    std::optional<std::filesystem::path> output, project;
    bool help = false, listPresets = false, tube = false, physicalGold = false, keepExposureWb = false;
    std::optional<std::string> preset, recipe, sequence, codec;
    std::optional<int> physical, grain, seed;  // --physical 1 / --classic 0
    std::string format = "png";
    double start = 0;
    std::optional<double> end;
};

// argparse's exit-2 errors ("argument --seed: invalid int value: 'x'", parser.error messages).
struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// batch.arguments().parse_args: options and positionals in any order, --opt=value, -oDIR, "--".
// --format/--sequence accept every stills format here; batch.cpp drops those this build cannot write.
BatchArgs parseArgs(const std::vector<std::string>& argv);
extern const char* const usageText;  // usage line
extern const char* const helpText;   // --help body after the usage line

// engine.looks in 1.0 order: named looks, one per stock (stock_recipe, by its label), then aliases.
std::vector<std::pair<std::string, Settings>> looks(const std::vector<Stock>& stocks);

// grade_for after the grade is built: every key a control with an integer in range ("Invalid setting
// 'X'"), the --grain/--seed/--physical overrides ("Grain must be between 0 and 100"), and Renderer 1
// only with Gold 200. Throws std::invalid_argument.
Settings finishGrade(const Settings& p, const BatchArgs& a, const std::vector<Stock>& stocks);

// export_one's progress: report at every 10 % step and at 100.
struct Progress {
    int last = 0;
    bool step(int pct) {
        if (pct < last + 10 && pct != 100) return false;
        last = pct;
        return true;
    }
};

int runBatch(const std::vector<std::string>& argv);  // batch.main (batch.cpp)
int grainMeter(const std::vector<std::string>& args);  // grain_meter.py (tools.cpp): exit 2 on input errors
int benchmark(const std::vector<std::string>& args);   // benchmark.py: exit 1 when --require-gpu finds no GPU
