// formats lane: 1.0 test_recipes.py (starters, module ownership, preserve, tolerant reader, missing
// stock, capture/save/find) against references from tools/ref_formats.py.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>
#include "check.h"
#include "recipes.h"
#include "stocks_user.h"

namespace fs = std::filesystem;
using nlohmann::json;
using std::string;

static json slurp(const fs::path& p) {
    std::ifstream in(p);
    return json::parse(in);
}

template <class F> static string error(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

// The grade's controls that differ from their 1.0 default, as the references store them.
static json sparse(const Settings& s) {
    json out = json::object();
    for (const Control& c : controls())
        if (s.number(c.name) != c.initial) out[c.name] = s.integer(c.name);
    return out;
}

static Settings grade(const json& sparse) {
    std::map<string, double> n;
    for (const auto& [k, v] : sparse.items()) n[k] = v.get<double>();
    return Settings(n);
}

static Recipe fromJson(const fs::path& file, const json& doc) {
    std::ofstream(file) << doc.dump();
    return readRecipe(file);
}

static json modulesJson(const Recipe& r) {
    json out = json::object();
    for (const auto& [mod, keys] : r.modules) {
        out[mod] = json::object();
        for (const auto& [k, v] : keys)
            out[mod][k] = std::holds_alternative<int>(v) ? json(std::get<int>(v)) : json(std::get<string>(v));
    }
    return out;
}

int main() {
    const json ref = slurp("tests/ref/formats/recipes.json");
    const fs::path tmp = fs::temp_directory_path() / "lumen_test_recipes";
    fs::remove_all(tmp);
    fs::create_directories(tmp / "user");
    setenv("LUMEN_RECIPE_DIR", (tmp / "user").c_str(), 1);
    setenv("LUMEN_PROFILE_DIR", (tmp / "films").c_str(), 1);

    // recipes.MODULES and the registry ids the references were made with.
    for (const auto& [mod, keys] : ref["modules"].items()) CHECK(recipeModules().at(mod) == keys.get<std::vector<string>>());
    CHECK(recipeModules().size() == ref["modules"].size());
    for (const auto& [mod, keys] : recipeModules())
        for (const string& k : keys) CHECK(findControl(k));
    std::vector<Stock> stocks = loadStocks(".", profileDir());
    CHECK(stocks.size() + 1 == ref["ids"].size());
    for (size_t i = 0; i < stocks.size(); ++i) CHECK(stocks[i].key == ref["ids"][i + 1].get<string>());

    // Starters: built-in recipes/ files, no problems, 1.0's applied grades.
    const Settings defaults;
    const auto starters = availableRecipes();
    CHECK(starters.size() == 3);
    for (const Recipe& r : starters) {
        CHECK(recipeProblems(r, stocks).empty() && r.path.parent_path() == builtinRecipeDir());
        CHECK(slurp(r.path)["format_version"] == 1);
        json want = json::object();
        for (const auto& kv : ref["starters"][r.name]) want[kv[0].get<string>()] = kv[1];
        CHECK(sparse(applyRecipe(defaults, r, stocks)) == want);
    }
    const Settings gs = applyRecipe(defaults, findRecipe("golden summer"), stocks);
    CHECK(gs.number("Exposure") > 0 && gs.number("Warmth") > 0 && stocks[size_t(gs.integer("Stock")) - 1].key == "GOLD_200");
    CHECK(gs.text("profile.cube").ends_with("Gold200_Physical_Preview.cube"));  // the new stock's profile.* keys
    CHECK(applyRecipe(defaults, findRecipe("Himalayan Documentary"), stocks).integer("Gauge") == 2);

    // Module ownership, preserve, tolerant values, missing stock, invalid values, renderer drop.
    int n = 0;
    for (const json& c : ref["cases"]) {
        const Recipe r = fromJson(tmp / "case.lrecipe", {{"name", "case"}, {"modules", c["modules"]}});
        std::vector<string> missing = recipeProblems(r, stocks);
        CHECK(json(missing) == c["missing"]);
        Settings out;
        const string e = error([&] { out = applyRecipe(grade(c["base"]), r, stocks, c["preserve"]); });
        if (c.contains("error")) CHECK(e == c["error"].get<string>());
        else {
            if (sparse(out) != c["ok"]) std::fprintf(stderr, "case %d: %s\n", n, sparse(out).dump().c_str());
            CHECK(e.empty() && sparse(out) == c["ok"]);
        }
        ++n;
    }
    std::printf("  %d apply cases match 1.0\n", n);

    // capture: modules as rendered (bypassed at defaults), defaults omitted, stock by id.
    for (const json& c : ref["captures"]) {
        const Recipe r = captureRecipe(grade(c["p"]), "Cap", c["modules"].get<std::vector<string>>(), stocks);
        CHECK(r.name == "Cap" && modulesJson(r) == c["recipe"]["modules"]);
    }

    // Tolerant reader: no format_version and extra fields; newer versions and non-recipes refused.
    const fs::path loose = tmp / "user" / "loose.lrecipe";
    Recipe r = fromJson(loose, {{"modules", {{"Light", {{"Exposure", 3}, {"Future knob", 1}}}}}, {"author", "me"}});
    CHECK(r.name == "loose" && recipeProblems(r, stocks) == std::vector<string>{"Unsupported setting Future knob"});
    CHECK(applyRecipe(defaults, r, stocks).integer("Exposure") == 3);
    CHECK(error([&] { fromJson(loose, {{"format_version", 99}, {"modules", json::object()}}); }) == "loose.lrecipe needs a newer Lumen Desk");
    CHECK(error([&] { fromJson(loose, {{"modules", {{"Light", 3}}}}); }) == "loose.lrecipe is not a recipe");
    CHECK(error([&] { fromJson(loose, json::array()); }) == "loose.lrecipe is not a recipe");
    std::ofstream(loose) << string((1 << 20) + 1, ' ');
    CHECK(error([&] { readRecipe(loose); }) == "Recipe file is too large");
    CHECK(availableRecipes().size() == 3);  // a broken user file is skipped
    fs::remove(loose);

    // Capture/save/find round trip with selected modules.
    const Settings p = grade({{"Exposure", 5}, {"Grain", 40}, {"Years", 3}});
    const fs::path saved = saveRecipe(captureRecipe(p, "My look", {"Light", "Texture"}, stocks));
    CHECK(saved == tmp / "user" / "My look.lrecipe");
    CHECK(slurp(saved) == json({{"format_version", 1}, {"name", "My look"}, {"modules", {{"Light", {{"Exposure", 5}}}, {"Texture", {{"Grain", 40}}}}}}));
    const Recipe mine = findRecipe("my look");
    CHECK(mine.modules.size() == 2 && mine.modules.count("Light") && mine.modules.count("Texture"));
    CHECK(sparse(applyRecipe(defaults, mine, stocks)) == json({{"Exposure", 5}, {"Grain", 40}}));
    CHECK(findRecipe(saved.string()).name == "My look");
    CHECK(!error([&] { saveRecipe(mine); }).empty());  // exclusive create
    CHECK(saveRecipe(mine, true) == saved);
    CHECK(saveRecipe(captureRecipe(p, " a/b:c? ", {"Light"}, stocks)).filename() == "a_b_c_.lrecipe");
    CHECK(saveRecipe(captureRecipe(p, "///", {"Light"}, stocks)).filename() == "___.lrecipe");
    CHECK(saveRecipe(captureRecipe(p, "  ", {"Light"}, stocks)).filename() == "Recipe.lrecipe");
    CHECK(availableRecipes().size() == 7 && availableRecipes()[0].name == "Golden Summer");
    CHECK(error([&] { findRecipe("No such recipe"); }) == "Unknown recipe 'No such recipe'");

    // A user profile is referenced by id; its index and profile.* follow the registry.
    const auto [key, info] = installStock("Delta100_study.cube", {"Delta study", 100, "mono", .7, "Published curve study"}, stocks);
    stocks = loadStocks(".", profileDir());
    const Settings user = applyRecipe(defaults, fromJson(tmp / "u.lrecipe", {{"modules", {{"Stock", {{"Stock", key}}}}}}), stocks);
    CHECK(user.integer("Stock") == int(stocks.size()) && user.flag("profile.is_bw") && user.text("profile.cube") == info.cube);
    CHECK(captureRecipe(user, "u", {"Stock"}, stocks).modules.at("Stock").at("Stock") == RecipeValue(key));

    // Folders: LUMEN_RECIPE_DIR, else <data dir>/LumenDesk/recipes beside 1.0's films folder.
    unsetenv("LUMEN_RECIPE_DIR");
    unsetenv("LUMEN_PROFILE_DIR");
#if !defined(_WIN32) && !defined(__APPLE__)
    setenv("XDG_DATA_HOME", "/data", 1);
    CHECK(recipeDir() == "/data/LumenDesk/recipes" && profileDir() == "/data/LumenDesk/films");
    unsetenv("XDG_DATA_HOME");
#endif
    {  // nested 200000 deep: a parse error, not a stack overflow
        std::ofstream(tmp / "deep.lrecipe") << R"({"modules": {"Light": {"x": )" << std::string(200000, '[') + std::string(200000, ']') << "}}}";
        bool threw = false;
        try {
            readRecipe(tmp / "deep.lrecipe");
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("nested too deeply") != std::string::npos;
        }
        CHECK(threw);
    }
    fs::remove_all(tmp);
    std::puts("PASS recipes: modules, starters, ownership, preserve, tolerant reader, missing stock, capture/save/find, user stock ids");
}
