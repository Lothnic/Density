// Classic grain against 1.0 engine.render references (tools/ref_grain.py): exact with the
// recorded NumPy cells, statistical with 2.0's hashed cells. grain_meter.measure exact.
// Run from the repository root.
#include <fstream>
#include <sstream>
#include <string>
#include "check.h"
#include "grain.h"
#include "graph.h"

static FrameInfo info(const Reference& r) {
    FrameInfo f;
    f.frame = r.frame;
    f.seed = r.seed;
    f.span = r.settings.integer("span");
    return f;
}

struct Moments { double mean = 0, sd = 0, lag = 0; };
// Residual (out - in) green plane: mean, SD and horizontal lag-1 correlation.
static Moments moments(const Image& out, const Image& in) {
    const int w = in.width, h = in.height;
    std::vector<double> r(size_t(w) * h);
    Moments m;
    for (size_t i = 0; i < r.size(); ++i) m.mean += r[i] = double(out.data[i * 3 + 1]) - in.data[i * 3 + 1];
    m.mean /= double(r.size());
    double ab = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double u = r[size_t(y) * w + x] - m.mean;
            m.sd += u * u;
            if (x) ab += u * (r[size_t(y) * w + x - 1] - m.mean);
        }
    m.lag = ab / (double(h) * (w - 1)) / (m.sd / double(r.size()));
    m.sd = std::sqrt(m.sd / double(r.size()));
    return m;
}

static double field(const Json& j, const std::string& key) {
    const Json* v = j.get(key);
    CHECK(v);
    return v->kind == Json::Number ? v->number : std::nan("");
}

static void same(double a, double b) {
    CHECK((std::isnan(a) && std::isnan(b)) || std::fabs(a - b) <= 1e-9 * std::max(1., std::fabs(b)));
}

int main() {
    const std::string dir = "tests/ref/grain/";
    const Image input = loadReference(dir + "input").image;
    std::puts("C++ with 1.0 NumPy cells vs 1.0 reference");
    for (const char* name : {"default", "chroma", "fine", "coarse"}) {
        Reference ref = loadReference(dir + name), cells = loadReference(dir + name + "_cells");
        CHECK(ref.stage == "grain");
        const int layers = cells.settings.integer("layers"), gw = cells.image.width, gh = cells.image.height / layers;
        CHECK(gh * layers == cells.image.height);
        // Layer 0 mono, 1-3 chroma: the draw order of 1.0 noise().
        GrainCells recorded = [&](int l, int x, int y) {
            CHECK(l < layers && x >= 0 && x < gw && y >= 0 && y < gh);
            return cells.image.data[((size_t(l) * gh + y) * gw + x) * 3];
        };
        Image out = classicGrain(input, ref.settings, info(ref), recorded);
        // render(precise=True) clips its float result; the stage leaves that to the pipeline's end.
        for (float& v : out.data) v = std::clamp(v, 0.f, 1.f);
        Error e = compare(out, ref.image, name);
        CHECK(e.max <= 1. / 255);
        // The recorded grid size must be what classicGrain asked for: last cell reached.
        bool corner = false;
        classicGrain(input, ref.settings, info(ref), [&](int l, int x, int y) {
            corner |= x == gw - 1 && y == gh - 1;
            return recorded(l, x, y);
        });
        CHECK(corner);
    }

    std::puts("Hashed cells: standard normal, independent");
    {
        double sum = 0, sq = 0, lag = 0;
        const int n = 512;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                double v = grainCell(3481, 1, x, y);
                sum += v, sq += v * v, lag += v * grainCell(3481, 1, x + 1, y);
            }
        const double count = double(n) * n, mean = sum / count, sd = std::sqrt(sq / count - mean * mean);
        std::printf("  cells mean %.4f sd %.4f lag %.4f\n", mean, sd, lag / count);
        CHECK(std::fabs(mean) < .01 && std::fabs(sd - 1) < .01 && std::fabs(lag / count) < .01);
        CHECK(grainCell(3481, 1, 3, 4) != grainCell(3482, 1, 3, 4) && grainCell(3481, 1, 3, 4) != grainCell(3481, 2, 3, 4));
    }

    std::puts("Hashed render vs 1.0 NumPy render (flat 118/255 patch)");
    Reference flat = loadReference(dir + "flat");
    Image grey(flat.image.width, flat.image.height);
    std::fill(grey.data.begin(), grey.data.end(), 118.f / 255);
    GrainStage stage;
    Image ours = stage.apply(grey, flat.settings, info(flat));
    for (float& v : ours.data) v = std::clamp(v, 0.f, 1.f);
    Moments a = moments(ours, grey), b = moments(flat.image, grey);
    std::printf("  2.0 mean %.4f sd %.4f lag %.3f | 1.0 mean %.4f sd %.4f lag %.3f\n", a.mean, a.sd, a.lag, b.mean, b.sd, b.lag);
    // ~1900 cells per draw: SD within 10%, lag-1 correlation within .05, mean near zero.
    CHECK(std::fabs(a.sd / b.sd - 1) < .1 && std::fabs(a.lag - b.lag) < .05 && std::fabs(a.mean) < .1 * a.sd);
    // Channel correlation from chroma mixing, via the meter on both.
    GrainStats sa = measureGrain(ours), sb = measureGrain(flat.image);
    std::printf("  RG correlation 2.0 %.3f 1.0 %.3f\n", sa.rg, sb.rg);
    CHECK(std::fabs(sa.rg - sb.rg) < .08 && std::fabs(sa.channels[1].acfY[0] - sb.channels[1].acfY[0]) < .05);

    // Regions reproduce the full render exactly; the graph runs the stage.
    FrameInfo f = info(flat);
    Image full = stage.apply(input, flat.settings, f);
    FrameInfo r = f;
    r.fullWidth = input.width, r.fullHeight = input.height, r.x = 40, r.y = 30;
    Image part(50, 40);
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 50; ++x)
            for (int k = 0; k < 3; ++k) part.data[(y * 50 + x) * 3 + k] = input.data[((y + 30) * input.width + x + 40) * 3 + k];
    Image region = stage.apply(part, flat.settings, r);
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 50; ++x)
            for (int k = 0; k < 3; ++k)
                CHECK(region.data[(y * 50 + x) * 3 + k] == full.data[((y + 30) * input.width + x + 40) * 3 + k]);
    CHECK(Graph().run(input, flat.settings, f).data == full.data);
    // Physical grain belongs to the film stage; zero grain is a no-op.
    Settings physical(std::map<std::string, double>{{"Grain", 50}, {"Physical", 1}}, {});
    CHECK(stage.apply(input, physical, f).data == input.data);
    CHECK(stage.apply(input, Settings(), f).data == input.data);

    std::puts("grain_meter.measure vs 1.0");
    std::ifstream file(dir + "meter.json");
    std::stringstream text;
    text << file.rdbuf();
    const Json meter = Json::parse(text.str());
    for (int c = 0; c < 3; ++c) {
        const std::string ch(1, "RGB"[c]);
        const GrainChannel& m = sb.channels[c];
        same(m.mean, field(meter, ch + ".mean"));
        same(m.rms, field(meter, ch + ".rms"));
        same(m.trendSpan, field(meter, ch + ".trend_span"));
        same(m.clippedFraction, field(meter, ch + ".clipped_fraction"));
        const char* lags[] = {"1", "2", "4", "8"};
        for (int k = 0; k < 4; ++k) {
            same(m.acfX[k], field(meter, ch + ".acf_x." + lags[k]));
            same(m.acfY[k], field(meter, ch + ".acf_y." + lags[k]));
        }
    }
    same(sb.rg, field(meter, "corr.RG"));
    same(sb.rb, field(meter, "corr.RB"));
    same(sb.gb, field(meter, "corr.GB"));
    std::printf("  G rms %.4f acf_x.1 %.4f matches\n", sb.channels[1].rms, sb.channels[1].acfX[0]);
    bool threw = false;
    try {
        measureGrain(input);  // the chart crop has structure
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
        stage.apply(input, Settings({{"Grain", 50}, {"Gauge", 9}}, {}), FrameInfo{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);  // gauge index from the grade is checked, not read past gates[]
    std::puts("PASS grain");
}
