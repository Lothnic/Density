#pragma once
// Recipes: a saved full look or a subset of modules, stored as .lrecipe JSON (1.0 recipes.py).
// {"format_version": 1, "name": "...", "modules": {"Light": {"Exposure": 4}, "Stock": {"Stock": "GOLD_200"}}}
// A module listed in a recipe owns its keys: keys it omits return to their defaults.
// Stock is stored by profile id, never by list index.
#include <filesystem>
#include <map>
#include <string>
#include <variant>
#include <vector>
#include "lut.h"
#include "settings.h"

inline constexpr int recipeFormatVersion = 1;
// recipes.PRESERVE: kept from the grade with preserve=true ("keep exposure and white balance").
inline const std::vector<std::string> recipePreserve = {"Exposure", "Warmth", "Tint"};

using RecipeValue = std::variant<int, std::string>;  // ints; "Stock" is a registry key
struct Recipe {
    std::string name;
    std::map<std::string, std::map<std::string, RecipeValue>> modules;  // module -> key -> value
    std::filesystem::path path;  // where it was read from ("" for captured)
};

// recipes.MODULES: module name -> keys it owns (Stock, Light, Colour, Texture, Optics, Frames,
// Expired, Diffuse, Prints, Tube).
const std::map<std::string, std::vector<std::string>>& recipeModules();
std::filesystem::path recipeDir();      // LUMEN_RECIPE_DIR, else <data dir>/LumenDesk/recipes
std::filesystem::path builtinRecipeDir();  // recipes/ beside the app (1.0 BUILTIN)
// recipes.read: 1 MiB cap, shape checks, "needs a newer Lumen Desk"; extra top-level fields ignored.
Recipe readRecipe(const std::filesystem::path& path);
std::vector<Recipe> availableRecipes();  // built-in then user, first of each name wins
Recipe findRecipe(const std::string& nameOrPath);  // file, else case-insensitive name
// recipes.missing: "Missing film stock X", "Unsupported setting X", "Invalid value for X".
std::vector<std::string> recipeProblems(const Recipe& r, const std::vector<Stock>& stocks);
// recipes.apply: new grade; throws on problems other than unsupported keys. Renderer 1 drops to 0
// unless the stock is Gold.
Settings applyRecipe(const Settings& p, const Recipe& r, const std::vector<Stock>& stocks, bool preserve = false);
// recipes.capture: modules of p as rendered (filmlab.effective); values equal to the default omitted.
Recipe captureRecipe(const Settings& p, const std::string& name, const std::vector<std::string>& modules,
                     const std::vector<Stock>& stocks);
// recipes.save: <recipeDir>/<sanitised name>.lrecipe, exclusive create unless replace.
std::filesystem::path saveRecipe(const Recipe& r, bool replace = false);
