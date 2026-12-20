// Expired stock, prints and viewing modes, saturation and encode against 1.0 references
// (tools/ref_print.py). Run from the repository root.
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include "check.h"
#include "graph.h"
#include "print.h"
#include "frames.h"
#include "tone.h"
#include "resample.h"

struct Stats { double mean = 0, std = 0, corrX = 0, corrY = 0; };

static double corr(const std::vector<Image>& fields, int dx, int dy) {
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0, n = 0;
    for (const Image& f : fields)
        for (int y = 0; y + dy < f.height; ++y)
            for (int x = 0; x + dx < f.width; ++x)
                for (int c = 0; c < 3; ++c) {
                    double a = f.data[(size_t(y) * f.width + x) * 3 + c], b = f.data[(size_t(y + dy) * f.width + x + dx) * 3 + c];
                    sa += a, sb += b, saa += a * a, sbb += b * b, sab += a * b, n += 1;
                }
    return (sab / n - sa / n * sb / n) / std::sqrt((saa / n - sa * sa / n / n) * (sbb / n - sb * sb / n / n));
}

// Damage minus the same damage with the random term off, pooled over 64 rolls as ref_print.py.
static Stats measure(const Image& input, std::map<std::string, double> grade) {
    DamageStage damage;
    std::map<std::string, double> off = grade;
    off["Mottle"] = off["Edge Fog"] = 0;
    Image base = damage.apply(input, Settings(off, {}), {});
    std::vector<Image> fields;
    Stats s;
    double sq = 0, n = 0;
    for (int roll = 0; roll < 64; ++roll) {
        grade["Roll"] = roll;
        Image f = damage.apply(input, Settings(grade, {}), {});
        for (size_t i = 0; i < f.data.size(); ++i) {
            f.data[i] -= base.data[i];
            s.mean += f.data[i], sq += double(f.data[i]) * f.data[i], n += 1;
        }
        fields.push_back(std::move(f));
    }
    s.mean /= n;
    s.std = std::sqrt(sq / n - s.mean * s.mean);
    s.corrX = corr(fields, 4, 0);
    s.corrY = corr(fields, 0, 4);
    return s;
}

int main() {
    const std::string dir = "tests/ref/print/";
    const Image input = loadReference(dir + "input").image;
    AgeStage age;
    DamageStage damage;
    PrintStage print;
    SaturationStage saturation;
    std::map<std::string, const Stage*> stages = {{"age", &age}, {"damage", &damage}, {"print", &print}, {"saturation", &saturation}};

    std::puts("C++ vs 1.0 reference");
    const char* sets[] = {"age_warm", "age_hot_teal", "age_mono", "damage_texture", "cinema_warm", "cinema_contrast",
                          "darkroom_hard", "darkroom_soft", "scanner", "optical", "led", "projector", "saturation"};
    for (const char* name : sets) {
        Reference ref = loadReference(dir + name);
        Image out = stages.at(ref.stage)->apply(input, ref.settings, {});
        CHECK(compare(out, ref.image, name).max <= 1. / 255);
    }
    CHECK(compare(labBlur(input, 4.5), loadReference(dir + "blur").image, "blur 4.5 (resize path)").max <= 1. / 255);
    // 8-bit encode is exact; precise renders clip.
    Image wide = loadReference(dir + "encode_in").image;
    CHECK(compare(encode(wide, false), loadReference(dir + "encode").image, "encode 8-bit").max == 0);
    for (float v : encode(wide, true).data) CHECK(v >= 0 && v <= 1);

    // Disabled with 1.0 defaults: each stage returns its input.
    for (const auto& [name, stage] : stages) CHECK(stage->apply(input, Settings(), {}).data == input.data);

    // Mottle and edge fog: statistics over rolls against NumPy's draws (different generator).
    std::ifstream file(dir + "stats.json");
    std::stringstream text;
    text << file.rdbuf();
    Json stats = Json::parse(text.str());
    std::puts("damage statistics over 64 rolls, C++ / 1.0");
    for (const char* name : {"mottle", "edge"}) {
        const Json& py = *stats.get(name);
        std::map<std::string, double> grade = {{"Years", 15}, {"Texture", 0}, {"Mottle", 0}, {"Edge Fog", 0}};
        grade[name == std::string("mottle") ? "Mottle" : "Edge Fog"] = 20;
        Stats c = measure(input, grade);
        double mean = py.get("mean")->number, sd = py.get("std")->number;
        std::printf("  %-7s mean %.5f / %.5f  std %.5f / %.5f  corr x %.3f / %.3f  y %.3f / %.3f\n", name, c.mean, mean,
                    c.std, sd, c.corrX, py.get("corr_x")->number, c.corrY, py.get("corr_y")->number);
        CHECK(std::fabs(c.mean - mean) <= .1 * sd);
        CHECK(std::fabs(c.std / sd - 1) <= .1);
        CHECK(std::fabs(c.corrX - py.get("corr_x")->number) <= .06);
        CHECK(std::fabs(c.corrY - py.get("corr_y")->number) <= .06);
    }
    // A new roll changes the pattern, not the age.
    Settings a({{"Years", 15}, {"Roll", 1}}, {}), b({{"Years", 15}, {"Roll", 2}}, {});
    CHECK(compare(damage.apply(input, a, {}), damage.apply(input, b, {}), "roll 1 vs 2").max > 1e-3);

    // Graph order as 1.0 engine.render: age before the film stage; damage, print, saturation after.
    Graph g;
    std::map<std::string, size_t> at;
    for (size_t i = 0; i < g.stages().size(); ++i) at[g.stages()[i]->name()] = i;
    CHECK(at.at("age") < at.at("film") && at.at("film") < at.at("damage") && at.at("damage") < at.at("print") &&
          at.at("print") < at.at("saturation"));
    std::puts("PASS print");
}
