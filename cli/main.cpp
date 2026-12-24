// lumen-cli: the 2.0 command line.
//   lumen-cli --version
//   lumen-cli [batch.py arguments]            batch rendering (cli/batch.cpp, when LUMEN_CLI_BATCH)
//   lumen-cli --data-dir                      where the stock tables and recipes are read from
//   lumen-cli render IN OUT [Key=Value ...]   grade a still through Graph; Stock takes an id or index
//   lumen-cli grain_meter REF SIM [--crop X Y W H] [--json]   1.0 grain_meter.py
//   lumen-cli benchmark [--width --height --runs --tile --backend --require-gpu]   1.0 benchmark.sh
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include "colour.h"
#include "graph.h"
#include "image.h"
#include "cli.h"
#include "lut.h"
#include "media.h"

static int render(int argc, char** argv) {
    const auto stocks = loadStocks(shareDir(), profileDir());
    std::map<std::string, double> grade;
    for (int i = 4; i < argc; ++i) {
        const char* eq = std::strchr(argv[i], '=');
        if (!eq) throw std::invalid_argument(std::string("expected Key=Value, got ") + argv[i]);
        const std::string key(argv[i], size_t(eq - argv[i])), value(eq + 1);
        auto it = std::find_if(stocks.begin(), stocks.end(), [&](const Stock& s) { return s.key == value; });
        char* end = nullptr;
        const double number = std::strtod(value.c_str(), &end);
        if (key == "Stock" && it != stocks.end()) grade[key] = double(it - stocks.begin() + 1);
        else if (!value.empty() && *end == 0) grade[key] = number;
        else throw std::invalid_argument("not a number: " + std::string(argv[i]));
    }
    const Image in = decodeStill(argv[2]);  // 1.0 still rules: EXIF orientation, RGB, RAW
    FrameInfo f;
    f.span = std::max(in.width, in.height);
    int shown = 0;
    const CrystalWatch crystals = [&](const CrystalProgress& tile) {  // "Discrete sites=3"
        if (const int v = int(100 * tile.done); v >= shown + 5) shown = v, std::fprintf(stderr, "crystals %d%%\n", v);
    };
    f.crystals = &crystals;
    Image out = Graph().run(in, withStock(Settings(grade), stocks), f);
    for (float& v : out.data) v = std::clamp(v, 0.f, 1.f);  // engine.render(precise=True) clip
    saveStill(argv[3], out, Settings(grade));
    return 0;
}

int main(int argc, char** argv) {
    setupRendering();
    if (argc == 2 && (!std::strcmp(argv[1], "--version") || !std::strcmp(argv[1], "-V"))) {
        std::printf("lumen-cli %s\n", LUMEN_VERSION);
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--data-dir")) {
        std::printf("%s\n", shareDir().c_str());
        return 0;
    }
    const std::vector<std::string> rest(argv + std::min(argc, 2), argv + argc);
    if (argc >= 2 && !std::strcmp(argv[1], "grain_meter")) return grainMeter(rest);
    if (argc >= 2 && !std::strcmp(argv[1], "benchmark")) return benchmark(rest);
    // ponytail: "render" as the first argument is the subcommand, not an input file named render.
    if (argc >= 4 && !std::strcmp(argv[1], "render")) try {
        return render(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "lumen-cli: %s\n", e.what());
        return 1;
    }
#ifdef LUMEN_CLI_BATCH
    return runBatch(std::vector<std::string>(argv + 1, argv + argc));
#else
    std::fprintf(stderr, "usage: lumen-cli --version\n       lumen-cli render IN OUT [Key=Value ...]\n"
                         "lumen-cli: this build lacks the modules batch rendering needs (see cli/CMakeLists.txt)\n");
    return 2;
#endif
}
