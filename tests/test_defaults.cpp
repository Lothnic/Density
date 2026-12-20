// 1.0 defaults (core/defaults.inc, core/controls.inc from tools/gen_defaults.py): every control reads
// its 1.0 default from an empty Settings, a default grade renders as 1.0 (the input unchanged), and a
// sparse grade renders exactly like the same grade with every default spelled out.
#include <cstdio>
#include <string>
#include "check.h"
#include "graph.h"
#include "lut.h"

static Settings dense(const Settings& sparse) {
    auto numbers = sparse.numbers();
    for (const Control& c : controls()) numbers.emplace(c.name, c.initial);
    return Settings(numbers, sparse.texts());
}

int main() {
    CHECK(controls().size() == 152);  // len(engine.defaults) in 1.0
    const Settings empty;
    for (const Control& c : controls()) {
        CHECK(empty.number(c.name) == c.initial && defaultValue(c.name) == c.initial);
        CHECK(c.min <= c.initial && c.initial <= c.max && c.scale > 0);
        CHECK(findControl(c.name) == &c);
    }
    // Non-zero 1.0 defaults that stages once read as 0.
    for (auto [k, v] : {std::pair{"Mix", 100}, {"Size", 1}, {"Traps", 65}, {"Beam", 40}, {"Fatigue", 40},
                        {"Camera", 2}, {"Storage", 1}, {"Highlight toner", 1}, {"Illuminant", 65},
                        {"Dev time", 100}, {"Dev temp", 38}, {"Texture", 14}, {"Mottle", 14}, {"Edge Fog", 10},
                        {"Strength", 20}, {"Print contrast", 70}, {"Grade", 4}, {"White point", 100},
                        {"Leak spread", 20}, {"Burn reach", 20}, {"Dust life", 1}, {"Grain shadows", 100}})
        CHECK(empty.integer(k) == v);
    CHECK(empty.number("profile.iso", 200) == 200 && empty.number("not a control") == 0);
    CHECK(std::string(findControl("Exposure")->unit) == "EV" && findControl("Exposure")->scale == .1);
    CHECK(std::string(findControl("Filter")->choices).starts_with("Off|"));

    // filmlab.effective: a bypassed module returns to its defaults, flags cleared.
    const Settings bypass({{"Exposure", 5}, {"Grain", 30}, {"Bypass Light", 1}});
    const Settings e = bypass.effective();
    CHECK(e.number("Exposure") == 0 && e.number("Grain") == 30 && e.number("Bypass Light") == 0);
    CHECK(Settings({{"Exposure", 5}, {"Bypass Light", 1}}).effective().isDefault());
    CHECK(!Settings({{"Exposure", 5}}).isDefault() && empty.isDefault() && dense(empty).isDefault());

    const Image input = loadReference("tests/ref/graph/input").image;
    const Graph graph;
    // 1.0 engine.render returns the input for p == defaults, also when the bypass flags make it so.
    CHECK(graph.run(input, empty, {}).data == input.data);
    CHECK(graph.run(input, Settings({{"Years", 20}, {"Bypass Expired", 1}}), {}).data == input.data);
    // Without the shortcut every stage leaves a default grade alone.
    for (const auto& stage : graph.stages()) {
        const Error err = compare(stage->apply(input, empty, {}), input, stage->name().c_str());
        CHECK(err.max == 0);
    }

    // Sparse grades: each stage must read 1.0's default for keys it was not given.
    const auto stocks = loadStocks(".", "/nonexistent");
    int gold = 0;
    for (size_t i = 0; i < stocks.size(); ++i)
        if (stocks[i].key == "GOLD_200") gold = int(i) + 1;
    CHECK(gold);
    const Settings sparse[] = {
        Settings({{"Renderer", 2}}),
        Settings({{"Renderer", 1}, {"Stock", gold}, {"Grain", 20}}),
        Settings({{"Stock", 1}, {"Halation", 30}, {"Physical", 1}, {"Grain", 25}}),
        Settings({{"Years", 20}}),
        Settings({{"Output", 1}}),
        Settings({{"Output", 2}, {"Shadows tone", 30}, {"Highlights tone", 30}}),
        Settings({{"Output", 4}, {"Sharpen", 10}}),
        Settings({{"Filter", 2}}),
        Settings({{"Leak", 60}, {"Burn", 40}}),
        Settings({{"Grain", 40}, {"Size", 3}}),
        Settings({{"Dust", 40}, {"Film fps", 24}}),
    };
    int n = 0;
    for (const Settings& s : sparse) {
        const Settings a = withStock(s, stocks), b = withStock(dense(s), stocks);
        FrameInfo f;
        f.frame = 3;
        const std::string label = "sparse " + std::to_string(n++);
        CHECK(compare(graph.run(input, a, f), graph.run(input, b, f), label.c_str()).max == 0);
    }
    std::puts("PASS defaults");
}
