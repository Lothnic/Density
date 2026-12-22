// LUT loading, sampling and the stock registry against 1.0 (tools/ref_luts.py). Run from the repository root.
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>
#include <string>
#include "check.h"
#include "lut.h"

using nlohmann::json;

static const std::string dir = "tests/ref/luts/";

static json read(const std::string& path) {
    std::ifstream in(path);
    std::stringstream s;
    s << in.rdbuf();
    return json::parse(s.str());
}

static void sameTable(const Lut& t, const json& want, const std::string& label) {
    CHECK(t.rgb.size() == want.size());
    for (size_t i = 0; i < t.rgb.size(); ++i)
        if (t.rgb[i] != want[i].get<float>()) {
            std::fprintf(stderr, "%s: table differs at %zu\n", label.c_str(), i);
            std::exit(1);
        }
}

int main() {
    // lutio.load verdicts: identical tables, or the same error text.
    std::puts("lutio.load cases");
    const json cases = read(dir + "cases.json")["cases"];
    CHECK(cases.size() == 38);
    for (const auto& c : cases) {
        const std::string file = c["file"];
        try {
            Lut t = loadLut(file);
            CHECK(c["error"].is_null());
            CHECK(t.edge == c["edge"].get<int>());
            sameTable(t, c["table"], file);
            std::printf("  %-36s ok\n", file.c_str());
        } catch (const std::invalid_argument& e) {
            std::printf("  %-36s %s\n", file.c_str(), e.what());
            if (c["error"].is_null() || c["error"].get<std::string>() != e.what()) {
                std::fprintf(stderr, "expected: %s\n", c["error"].dump().c_str());
                std::exit(1);
            }
        }
    }

    // Hald tables decoded by OpenImageIO match Pillow (8-bit) and FFmpeg (16-bit) decodes exactly.
    std::puts("Hald tables");
    for (const char* name : {"table_hald8", "table_hald16", "table_hald16a", "table_hald8a"}) {
        Reference ref = loadReference(dir + name);
        Lut t = loadLut(ref.settings.text("file"));
        Image got(ref.image.width, ref.image.height);
        CHECK(got.data.size() == t.rgb.size());
        got.data = t.rgb;
        CHECK(compare(got, ref.image, name).max == 0);
    }

    // stocks.sample: same float32/float64 arithmetic order, so bit-identical (target was 1/255).
    std::puts("stocks.sample");
    for (const char* name : {"gold", "night", "mono", "slide_wide", "hald8_sample"}) {
        Reference ref = loadReference(dir + name);
        CHECK(ref.stage == "lut");
        Image in = loadReference(dir + ref.settings.text("input")).image;
        CHECK(compare(sampleLut(loadLut(ref.settings.text("cube")), in), ref.image, name).max == 0);
    }

    // Registry: built-ins then valid user profiles, damaged ones skipped; grade() keys and user tables.
    std::puts("stock registry");
    const json want = read(dir + "stocks.json")["stocks"];
    const std::vector<Stock> stocks = loadStocks("", dir + "films");
    CHECK(stocks.size() == want.size());
    for (size_t i = 0; i < stocks.size(); ++i) {
        const Stock& s = stocks[i];
        const json& w = want[i];
        std::printf("  %-12.12s %s\n", s.key.c_str(), s.name.c_str());
        auto text = [&](const char* k) { return w[k].get<std::string>(); };
        CHECK(s.key == text("key") && s.name == text("display_name") && s.kind == text("kind") && s.source == text("source"));
        CHECK(s.status == text("status") && s.reference == text("reference") && s.custom == w["custom"].get<bool>());
        CHECK(s.strength == w["strength"].get<double>() && s.bloom == w["bloom"].get<double>());
        const Settings got = withStock(Settings({{"Stock", double(i + 1)}}, {}), stocks);
        for (const auto& [k, v] : w["grade"].items()) {
            if (v.is_string()) CHECK(got.text(k, "?") == v.get<std::string>());
            else CHECK(got.number(k, -1) == (v.is_boolean() ? double(v.get<bool>()) : v.get<double>()));
        }
        CHECK(got.numbers().size() + got.texts().size() == w["grade"].size());
        if (s.custom) sameTable(stockTable(s.cube), w["table"], s.key);
        else CHECK(stockTable(s.cube).edge == 33);  // every listed film has its table
    }
    CHECK(withStock(Settings({{"Stock", 0}}, {}), stocks).texts().empty());
    bool threw = false;
    try { withStock(Settings({{"Stock", double(stocks.size() + 1)}}, {}), stocks); } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);
    try {
        readUserStock(dir + "films", "USER_" + std::string(64, '0'));
        CHECK(false);
    } catch (const std::invalid_argument& e) {
        CHECK(std::string(e.what()) == "Film profile failed integrity check");
    }
    // A flipped table byte fails the digest too.
    const auto tmp = std::filesystem::temp_directory_path() / "lumen_test_luts";
    std::filesystem::remove_all(tmp);
    std::filesystem::copy(dir + "films", tmp);
    const Stock& last = stocks.back();
    {
        std::fstream f(tmp / (last.key + ".rgb"), std::ios::in | std::ios::out | std::ios::binary);
        f.seekg(5);
        const char c = char(f.get() ^ 0x40);
        f.seekp(5);
        f.put(c);
    }
    CHECK(loadStocks("", tmp.string()).size() == stocks.size() - 1);
    std::filesystem::remove_all(tmp);

    // stockTable caches by path, write time and size: a table rewritten in place is read again.
    {
        const auto cube = std::filesystem::temp_directory_path() / "lumen_test_cache.cube";
        auto write = [&](const char* body) { std::ofstream(cube) << "LUT_3D_SIZE 2\n" << body; };
        write("0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n");
        CHECK(stockTable(cube.string()).rgb == loadLut(cube.string()).rgb);
        write("0 0 0\n.5 0 0\n0 .5 0\n.5 .5 0\n0 0 .5\n.5 0 .5\n0 .5 .5\n.5 .5 .5\n");  // same size, new time
        std::filesystem::last_write_time(cube, std::filesystem::last_write_time(cube) + std::chrono::seconds(2));
        CHECK(stockTable(cube.string()).rgb == loadLut(cube.string()).rgb);
        CHECK(stockTable(cube.string()).rgb[3] == .5f);
        std::filesystem::remove(cube);
    }

    // userstocks.location
    setenv("LUMEN_PROFILE_DIR", "/films", 1);
    CHECK(profileDir() == "/films");
    unsetenv("LUMEN_PROFILE_DIR");
#if !defined(_WIN32) && !defined(__APPLE__)
    setenv("XDG_DATA_HOME", "/data", 1);
    CHECK(profileDir() == "/data/LumenDesk/films");
#endif
    std::puts("PASS luts");
}
