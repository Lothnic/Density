// lumen-cli parts that need only the core: batch.py argument parsing, engine.looks
// (tests/ref/cli/looks.json from tools/ref_cli.py) and grade_for's checks and overrides.
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>
#include "check.h"
#include "cli.h"

using Args = std::vector<std::string>;

static std::string usageError(const Args& argv) {
    try {
        parseArgs(argv);
    } catch (const UsageError& e) {
        return e.what();
    }
    return "";
}

static std::string gradeError(const Settings& p, const BatchArgs& a, const std::vector<Stock>& stocks) {
    try {
        finishGrade(p, a, stocks);
    } catch (const std::invalid_argument& e) {
        return e.what();
    }
    return "";
}

int main() {
    // test_batch's first run.
    BatchArgs a = parseArgs({"-o", "out", "--preset", "Kodak Gold 200", "--physical", "--seed", "59", "--grain", "37",
                             "--start", ".25", "--end", ".75", "test image.png", "test clip.mp4"});
    CHECK(a.output == "out" && a.preset == "Kodak Gold 200" && a.physical == 1 && a.seed == 59 && a.grain == 37);
    CHECK(a.start == .25 && a.end == .75 && a.inputs.size() == 2 && a.inputs[1] == "test clip.mp4" && a.format == "png");
    a = parseArgs({"x.png", "-oDIR", "--look=Ink 400", "--classic", "--format", "jpg", "--codec", "prores_hq",
                   "--sequence=tif", "--recipe", "Golden Summer", "--keep-exposure-wb", "--", "--odd.png"});
    CHECK(a.output == "DIR" && a.preset == "Ink 400" && a.physical == 0 && a.format == "jpg" && a.codec == "prores_hq");
    CHECK(a.sequence == "tif" && a.recipe == "Golden Summer" && a.keepExposureWb && a.inputs.size() == 2 && a.inputs[1] == "--odd.png");
    a = parseArgs({"--project", "grade.lumen", "--start", "-1", "--list-presets"});
    CHECK(a.project == "grade.lumen" && a.start == -1 && a.listPresets && !a.end);
    CHECK(parseArgs({"--tube", "--physical", "--physical"}).tube && parseArgs({"--physical-gold"}).physicalGold);
    CHECK(parseArgs({"-h"}).help && parseArgs({"--help"}).help);
    CHECK(std::isnan(parseArgs({"--start", "nan"}).start));  // rejected by the trim check in runBatch

    CHECK(usageError({"--seed", "abc"}) == "argument --seed: invalid int value: 'abc'");
    CHECK(usageError({"--grain", "1.5"}) == "argument --grain: invalid int value: '1.5'");
    CHECK(usageError({"--start", "x"}) == "argument --start: invalid float value: 'x'");
    CHECK(usageError({"--preset", "Clean", "--tube"}) == "argument --tube: not allowed with argument --preset");
    CHECK(usageError({"--project", "a", "--physical-gold"}) == "argument --physical-gold: not allowed with argument --project");
    CHECK(usageError({"--physical", "--classic"}) == "argument --classic: not allowed with argument --physical");
    CHECK(usageError({"--format", "bmp"}).starts_with("argument --format: invalid choice: 'bmp' (choose from 'png', 'jpg'"));
    CHECK(usageError({"--sequence", "jpg"}).starts_with("argument --sequence: invalid choice: 'jpg'"));
    CHECK(usageError({"-o"}) == "argument --output: expected one argument");
    CHECK(usageError({"-o", "--tube"}) == "argument --output: expected one argument");
    CHECK(usageError({"--tube=1"}) == "argument --tube: ignored explicit argument '1'");
    CHECK(usageError({"--bogus"}) == "unrecognized arguments: --bogus");

    // engine.looks for the built-in stocks, in 1.0 order and values.
    const auto stocks = loadStocks(".", "/nonexistent");
    const auto table = looks(stocks);
    std::ifstream in("tests/ref/cli/looks.json");
    const auto ref = nlohmann::json::parse(in);
    CHECK(table.size() == ref.size());
    for (size_t i = 0; i < ref.size(); ++i) {
        CHECK(table[i].first == ref[i][0].get<std::string>());
        CHECK(table[i].second.numbers().size() == ref[i][1].size());
        for (const auto& [key, value] : ref[i][1].items()) CHECK(table[i].second.number(key) == value.get<double>());
    }
    std::printf("  looks: %zu match 1.0\n", table.size());

    // grade_for: overrides, ranges and the Gold check.
    Settings gold;
    for (const auto& [name, s] : table)
        if (name == "Kodak Gold 200") gold = s;
    a = parseArgs({"--physical", "--seed", "59", "--grain", "37"});
    const Settings p = finishGrade(gold, a, stocks);
    CHECK(p.integer("Physical") == 1 && p.integer("Seed") == 59 && p.integer("Grain") == 37 && p.integer("Halation") == 18);
    CHECK(gradeError(gold, parseArgs({"--seed", "10000"}), stocks) == "Seed must be between 0 and 9999");
    CHECK(gradeError(gold, parseArgs({"--grain", "-1"}), stocks) == "Grain must be between 0 and 100");
    const BatchArgs none;
    const std::pair<std::string, double> invalid[] = {{"Grain", 101}, {"Seed", -1}, {"Unknown", 1}, {"Size", 2.5}, {"Stock", double(stocks.size() + 1)}};
    for (const auto& [key, value] : invalid)
        CHECK(gradeError(Settings({{key, value}}), none, stocks) == "Invalid setting '" + key + "'");
    CHECK(gradeError(Settings({}, {{"Grain", "4"}}), none, stocks) == "Invalid setting 'Grain'");
    CHECK(gradeError(Settings({{"Stock", 8}}), none, stocks).empty());
    CHECK(gradeError(Settings({{"Renderer", 1}, {"Stock", 2}}), none, stocks) == "Physical mode requires Gold 200");
    CHECK(gradeError(Settings({{"Renderer", 1}}), none, stocks) == "Physical mode requires Gold 200");
    CHECK(gradeError(Settings({{"Renderer", 1}, {"Stock", 1}}), none, stocks).empty());

    // export_one's progress: every 10 % and 100.
    Progress progress;
    std::string seen;
    for (int pct : {0, 3, 9, 10, 14, 25, 33, 99, 100}) if (progress.step(pct)) seen += std::to_string(pct) + " ";
    CHECK(seen == "10 25 99 100 ");
    std::puts("PASS cli");
}
