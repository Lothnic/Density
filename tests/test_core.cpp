// Settings, JSON sidecar and reference image round trip.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include "check.h"
#include "graph.h"

int main() {
    Json j = Json::parse(R"({"a": 1.5, "b": "x\"y\u00e9", "t": true, "f": false, "n": null, "o": {"k": -2e-3}})");
    CHECK(j.get("a")->number == 1.5);
    CHECK(j.get("b")->text == "x\"y\xc3\xa9");
    CHECK(j.get("o")->get("k")->number == -2e-3);
    CHECK(!j.get("missing"));
    bool threw = false;
    try { Json::parse("{\"a\": 1,}"); } catch (const std::exception&) { threw = true; }
    CHECK(threw);

    Settings s({{"Grain", 32}, {"Physical", 1}, {"Size", 3.6}}, {{"profile.cube", "a.cube"}});
    CHECK(s.number("Grain") == 32 && s.number("Missing", 7) == 7);
    CHECK(s.integer("Size") == 4 && s.flag("Physical") && !s.flag("Missing"));
    CHECK(s.text("profile.cube") == "a.cube" && s.text("Missing", "d") == "d");

    Reference r;
    r.image = Image(3, 2);
    for (size_t i = 0; i < r.image.data.size(); ++i) r.image.data[i] = float(i) / 7;
    r.stage = "film";
    r.seed = 3481;
    r.frame = 5;
    r.settings = s;
    const std::string base = (std::filesystem::temp_directory_path() / "lumen_test_core").string();
    saveReference(base, r);
    Reference back = loadReference(base);
    std::filesystem::remove(base + ".raw");
    std::filesystem::remove(base + ".json");
    CHECK(back.image.width == 3 && back.image.height == 2 && back.image.data == r.image.data);
    CHECK(back.stage == "film" && back.seed == 3481 && back.frame == 5);
    CHECK(back.settings.numbers() == s.numbers() && back.settings.texts() == s.texts());

    // The graph keeps 1.0 order and passes a neutral grade through unchanged.
    Graph g;
    std::vector<std::string> names;
    for (const auto& stage : g.stages()) names.push_back(stage->name());
    auto at = [&](const char* name) { return std::find(names.begin(), names.end(), name) - names.begin(); };
    const char* order[] = {"colour.to_working", "tube", "tone", "optics", "age", "gold", "film", "damage", "print", "grain", "saturation", "dust", "scratches", "weave", "frames"};
    for (size_t i = 1; i < std::size(order); i++) CHECK(at(order[i - 1]) < at(order[i]) && at(order[i]) < std::ssize(names));
    CHECK(g.run(r.image, Settings(), FrameInfo{}).data == r.image.data);
    std::puts("PASS core");
}
