// The whole Graph against 1.0 engine.render(precise=True) on the chart crop (tools/ref_graph.py).
// Run from the repository root.
#include <algorithm>
#include <cstdio>
#include <string>
#include "check.h"
#include "graph.h"

int main() {
    const std::string dir = "tests/ref/graph/";
    const Image input = loadReference(dir + "input").image;
    const Graph graph;
    std::puts("Graph vs 1.0 engine.render");
    for (const char* name : {"look", "space", "gold", "tube", "p3"}) {
        const Reference ref = loadReference(dir + name);
        CHECK(ref.stage == "graph");
        FrameInfo f;
        f.frame = ref.frame;
        f.seed = ref.seed;
        Image out = graph.run(input, ref.settings, f);
        // ponytail: render(precise=True) ends with clip(0, 1); the caller owns that step in 2.0.
        for (float& v : out.data) v = std::clamp(v, 0.f, 1.f);
        // look: float rounding through tone and film (measured 3e-5). space, p3: colour.to_working
        // rounds to 8 bits in both (p3's HSL and curve turned a float working image into 3+ levels).
        // gold: Renderer 1 (exposure, bloom, halation, gold film), float rounding (measured 1.3e-5).
        // tube: Renderer 2 on Rec.709 input, 8-bit output (measured 0).
        const std::string n = name;
        const Error e = compare(out, ref.image, name);
        CHECK(e.max <= (n == "tube" ? 1. / 255 : 1e-4) && e.mean < 1e-3);
    }
    std::puts("PASS graph");
}
