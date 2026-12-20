// Renderer (api/scheduler.h): backend choice, preview vs export (1.0 test_validation_frames),
// tiles (1.0 test_validation_tiles), the stage cache, coalescing, cancellation and background export.
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <future>
#include <random>
#include <thread>
#include <unistd.h>
#include "check.h"
#include "colour.h"
#include "film.h"
#include "frames.h"
#include "print.h"
#include "resample.h"
#include "scheduler.h"

using namespace std::chrono;

namespace {
double since(steady_clock::time_point t) { return duration<double>(steady_clock::now() - t).count(); }

Image fromBytes(const Bytes& b) {
    Image x(b.width, b.height);
    for (size_t i = 0; i < b.data.size(); ++i) x.data[i] = b.data[i] / 255.f;
    return x;
}

Bytes chart() {
    auto in = OIIO::ImageInput::open("Test_chart.png");
    CHECK(in);
    const auto& spec = in->spec();
    Bytes b{spec.width, spec.height, std::vector<uint8_t>(size_t(spec.width) * spec.height * 3)};
    CHECK(in->read_image(0, 0, 0, 3, OIIO::TypeDesc::UINT8, b.data.data()));
    return b;
}

// Submit and wait for the callback (it runs on the render thread).
Image preview(Renderer& r, const RenderRequest& q) {
    std::promise<Image> done;
    r.submit(q, [&](uint64_t, Image x) { done.set_value(std::move(x)); },
             [&](uint64_t, std::string e) { done.set_exception(std::make_exception_ptr(std::runtime_error(e))); });
    return done.get_future().get();
}

bool equal(const Image& a, const Image& b) { return a.width == b.width && a.height == b.height && a.data == b.data; }

Settings with(const Settings& s, std::initializer_list<std::pair<const char*, double>> kv) {
    Settings t = s;
    for (auto [k, v] : kv) t = t.with(k, v);
    return t;
}
}  // namespace

int main() {
    // filmcore: LUMEN_BACKEND parsing and device labels.
    setenv("LUMEN_BACKEND", "CPU", 1);
    CHECK(backendFromEnv() == BackendChoice::Cpu && renderBackend() == Backend::Cpu);
    setenv("LUMEN_BACKEND", "vulkan", 1);
    CHECK(backendFromEnv() == BackendChoice::Vulkan && renderBackend() == Backend::Vulkan);  // device or not
    unsetenv("LUMEN_BACKEND");
    CHECK(backendFromEnv() == BackendChoice::Auto);
    // In-app renders run on the device the footer names (filmcore.device under Auto).
    CHECK((renderBackend() == Backend::Vulkan) == (backendLabel(BackendChoice::Auto) != cpuLabel));
    setenv("LUMEN_BACKEND", "metal", 1);
    try {
        backendFromEnv();
        CHECK(false);
    } catch (const std::exception& e) {
        CHECK(std::string(e.what()) == "LUMEN_BACKEND must be auto, cpu, vulkan or python");
    }
    unsetenv("LUMEN_BACKEND");
    CHECK(deviceLabel(BackendChoice::Cpu, Settings().with("Renderer", 2)) == "Tube · CPU");
    CHECK(deviceLabel(BackendChoice::Auto, Settings().with("Renderer", 1)) == "Physical · CPU");
    CHECK(deviceLabel(BackendChoice::Cpu, Settings()) == "CPU / C++20");
    {
        Renderer automatic;
        std::printf("  auto device: %s\n", automatic.device().c_str());
        CHECK(!automatic.device().empty());
        // On Vulkan the preview runs the ported stages on one resident frame, as Graph::run does: same
        // bits as the Vulkan graph, not the CPU graph's.
        if (renderBackend() == Backend::Vulkan) {
            const Image in = loadReference("tests/ref/graph/input").image;
            const Settings bloom = Settings().with("Exposure", 10).with("Bloom", 40).with("Vignette", 30);
            const Image vk = encode(Graph(Backend::Vulkan).run(in, bloom, {}), true);
            CHECK(equal(automatic.render({in, bloom}, true), vk));
            CHECK(!equal(vk, encode(Graph().run(in, bloom, {}), true)));
        }
    }

    Renderer r(BackendChoice::Cpu);
    CHECK(r.device() == "CPU / C++20");
    const std::string dir = "tests/ref/graph/";
    const Image input = loadReference(dir + "input").image;
    const Settings look = loadReference(dir + "look").settings;

    // render(precise) is Graph::run plus the caller's clip; the default grade returns the source.
    {
        const Reference ref = loadReference(dir + "look");
        FrameInfo f;
        f.frame = ref.frame;
        Image want = encode(Graph().run(input, look, f), true);
        RenderRequest q{input, look, ref.frame};
        CHECK(equal(r.render(q, true), want));
        CHECK(equal(r.render(q, false), encode(Graph().run(input, look, f), false)));
        CHECK(equal(r.render({input, Settings()}, false), input));
    }

    // 1.0 test_validation_tiles: bars across every candidate tile edge; the film stage's 512 tiles
    // equal one tile over the whole image.
    {
        const int w = 700, h = 300;
        Image x(w, h);
        std::mt19937 rng(3);
        for (float& v : x.data) v = float(rng() % 200) / 255.f;
        for (int edge : {16, 64, 127, 128, 254, 256, 381, 512})
            for (int j = 0; j < h; ++j)
                for (int i = 0; i < w; ++i)
                    if (std::abs(i - edge) <= 3 || std::abs(j - edge) <= 3)
                        for (int c = 0; c < 3; ++c) x.data[3 * (size_t(j) * w + i) + c] = 1;
        const Settings grade = with(look, {{"Physical", 1}, {"Grain", 60}, {"Size", 6}, {"Chroma", 40}, {"Seed", 9},
                                           {"Halation", 90}, {"Bloom", 30}, {"Filter", 2}, {"Strength", 80}});
        const Image tiled = r.render({x, grade, 17}, true);
        Graph g;
        FrameInfo f;
        f.frame = 17;
        const Settings s = grade.effective();
        Image whole = x;
        for (const auto& stage : g.stages())
            whole = stage->name() == "film" ? FilmStage(Backend::Cpu, 1024).apply(whole, s, f) : stage->apply(whole, s, f);
        CHECK(compare(tiled, encode(whole, true), "tiles 512 vs whole").max == 0);
    }

    // 1.0 test_validation_frames, photo: the proxy preview equals the export downscaled to the proxy.
    const Bytes big8 = resizeBicubic(chart(), 2600, 1800);
    const Image big = fromBytes(big8);
    const Settings still = with(look, {{"Grain", 0}, {"Halation", 70}, {"Bloom", 30}, {"Filter", 2}, {"Vignette", 30},
                                       {"Contrast", 20}, {"Curve Master 128", 9}});
    double full;
    {
        const Image proxy = fromBytes(resizeBicubic(big8, 1300, 900));  // thumbnail((1300, 950))
        RenderRequest q{proxy, still};
        q.span = 2600;
        const Image shown = preview(r, q);
        auto t = steady_clock::now();
        const Image exported = r.render({big, still}, false);
        full = since(t);
        const Bytes down = resizeBicubic(toBytes(exported), proxy.width, proxy.height);
        const Bytes view = toBytes(shown);
        std::vector<int> delta(view.data.size());
        double mean = 0;
        for (size_t i = 0; i < delta.size(); ++i) mean += delta[i] = std::abs(int(view.data[i]) - int(down.data[i]));
        mean /= double(delta.size());
        std::sort(delta.begin(), delta.end());
        const int p95 = delta[delta.size() * 95 / 100];
        std::printf("  proxy vs export: mean %.3f, p95 %d levels (full render %.2f s)\n", mean, p95, full);
        CHECK(mean < 1 && p95 <= 2);
    }

    // Video: shuffled previews equal the frames an export renders (grain animates per exposure).
    const Settings grain = with(look, {{"Physical", 1}, {"Grain", 50}, {"Chroma", 30}, {"Seed", 7}, {"Halation", 60},
                                       {"Film fps", 24}, {"Dust", 30}, {"Weave", 20}});
    {
        std::vector<int> order(24);
        for (int k = 0; k < 24; ++k) order[k] = k;
        std::shuffle(order.begin(), order.end(), std::mt19937(4));
        std::vector<Image> sent(24);
        for (int k = 0; k < 24; ++k) sent[k] = r.render({input, grain, k, {24, 1}, k / 24.}, false);
        CHECK(!equal(sent[5], sent[6]));
        for (int i = 0; i < 27; ++i) {
            const int k = order[i % 24];
            CHECK(equal(preview(r, {input, grain, k, {24, 1}, k / 24.}), sent[k]));
        }
        std::puts("  shuffled previews equal exported frames");
    }

    // Stage cache: a downstream change resumes after the last stage that does not read it.
    {
        const RenderRequest base{input, look, 3};
        preview(r, base);
        auto reused = [&](const Settings& s) {
            const auto before = r.cacheStats();
            const Image out = preview(r, {input, s, 3});
            CHECK(equal(out, r.render({input, s, 3}, false)));
            return r.cacheStats().hits - before.hits;
        };
        CHECK(reused(look) == 15);                           // repeat: every stage
        CHECK(reused(look.with("Saturation", 40)) == 10);   // up to grain
        CHECK(reused(look.with("Grain", 70)) == 5);         // up to age (gold is the first grain reader)
        CHECK(reused(look.with("Exposure", 9)) == 0);       // read from the first stage on
        CHECK(reused(look.with("Frame style", 2)) == 14);
        std::puts("  cache: downstream-only changes reuse upstream stages");
    }

    // Every entry of the first-reader table: a cached render after changing one key equals an
    // uncached one, on grades that switch on each stage's branches.
    {
        const Settings busy = with(look, {{"Years", 12}, {"Output", 2}, {"Dust", 40}, {"Film fps", 24}, {"Frame style", 1},
                                          {"Weave", 30}, {"Scratches", 40}, {"Bloom", 30}, {"Saturation", 20},
                                          {"Physical", 0}, {"Filter", 2}, {"Leak", 50}, {"Burn", 30}, {"Vignette", 20},
                                          {"Acutance", 10}, {"Vintage Lens", 30}, {"Texture", 40}});
        std::vector<Settings> bases = {look, busy, loadReference(dir + "gold").settings,
                                       loadReference(dir + "space").settings};
        bases.push_back(busy.with("Output", 5).with("Frame style", 3));
        int checked = 0;
        for (const Settings& b : bases) {
            preview(r, {input, b, 4, {24, 1}});
            std::vector<std::pair<std::string, double>> changes;
            for (const Control& c : controls()) {
                if (std::string(c.name) == "Renderer" || std::string(c.name) == "Stock") continue;
                changes.emplace_back(c.name, b.number(c.name) == c.max ? c.min : c.max);
            }
            for (const char* k : {"profile.iso", "profile.halation_radius", "profile.halation_red", "profile.grain_coeff"})
                changes.emplace_back(k, b.number(k, 1) * 1.5 + 1);
            changes.emplace_back("profile.is_bw", !b.flag("profile.is_bw", false));
            for (const auto& [k, v] : changes) {
                const Settings s = b.with(k, v);
                const uint64_t before = r.cacheStats().hits;
                Image got;
                try {
                    got = preview(r, {input, s, 4, {24, 1}});
                } catch (const std::exception&) {
                    continue;  // out of range for this grade (1.0 raises the same)
                }
                if (r.cacheStats().hits == before) continue;  // nothing reused: a full run already
                const Image want = r.render({input, s, 4, {24, 1}}, false);
                if (!equal(got, want)) std::fprintf(stderr, "stale cache after changing %s\n", k.c_str());
                CHECK(equal(got, want));  // the base grade's stages stay cached for the next key
                ++checked;
            }
        }
        std::printf("  first-reader table: %d single-key changes that reuse stages match uncached renders\n", checked);
    }

    // Tube (Renderer 2): charge carries while time advances under 0.25 s; a new clip resets it.
    {
        const Settings tube = loadReference(dir + "tube").settings;
        const int clipA = 0, clipB = 0;
        Image a = r.render({input, tube, 0, {24, 1}, 1.0, 0, &clipA}, false);
        Image b = r.render({input, tube, 1, {24, 1}, 1.04, 0, &clipA}, false);
        Image c = r.render({input, tube, 0, {24, 1}, 1.0, 0, &clipB}, false);
        const Image x = InputSpaceStage().apply(input, tube.effective(), {});
        Tube t;
        CHECK(equal(a, encode(t.read(x, tube.effective(), 1. / 30), false)));
        Image carried = encode(t.read(x, tube.effective(), 1.04 - 1.0), false);
        CHECK(compare(b, carried, "tube carried").max == 0);
        CHECK(equal(c, a));
    }

    // Coalescing: of a burst of submits only the newest is delivered.
    {
        std::atomic<int> delivered{0};
        std::atomic<uint64_t> last{0};
        std::promise<void> done;
        uint64_t newest = 0;
        for (int k = 0; k < 10; ++k)
            newest = r.submit({input, grain, k, {24, 1}}, [&, k](uint64_t g, Image) {
                ++delivered, last = g;
                if (k == 9) done.set_value();
            }, nullptr);
        done.get_future().wait();
        while (r.busy()) std::this_thread::sleep_for(milliseconds(1));
        CHECK(delivered == 1 && last == newest);
    }

    // Cancellation: a newer request drops the running full-size render within one stage, its result
    // never arrives, and the cache stays inside its limit.
    {
        std::atomic<bool> stale{false};
        const Settings heavy = with(grain, {{"Bloom", 40}, {"Vintage Lens", 40}, {"Analogize", 100}});
        r.submit({big, heavy, 1, {24, 1}}, [&](uint64_t, Image) { stale = true; }, nullptr);
        std::this_thread::sleep_for(milliseconds(50));
        auto t = steady_clock::now();
        r.invalidate();
        while (r.busy()) std::this_thread::sleep_for(milliseconds(1));
        const double latency = since(t);
        std::printf("  cancel latency %.3f s (full render %.2f s)\n", latency, full);
        CHECK(!stale && latency < std::max(.25, .6 * full));
        preview(r, {big, still});
        const auto stats = r.cacheStats();
        std::printf("  cache %.0f MB of %.0f MB\n", stats.bytes / 1048576., Renderer::cacheLimit / 1048576.);
        CHECK(stats.bytes > 0 && stats.bytes <= Renderer::cacheLimit);
    }

    // Background export: progress to 100, cancel, errors, one job at a time.
    {
        auto run = [&](ExportJob job, bool cancel) {
            std::promise<std::pair<ExportResult, std::string>> done;
            std::vector<int> seen;
            r.startExport(job, [&](int p) { seen.push_back(p); },
                          [&](ExportResult e, std::string err) { done.set_value({e, err}); });
            if (cancel) {
                std::this_thread::sleep_for(milliseconds(20));
                try {
                    r.startExport(job, nullptr, nullptr);
                    CHECK(false);
                } catch (const std::runtime_error& e) {
                    CHECK(std::string(e.what()) == "An export is already running");
                }
                r.cancelExport();
            }
            auto out = done.get_future().get();
            CHECK(std::is_sorted(seen.begin(), seen.end()));
            if (!cancel && out.second.empty()) CHECK(seen.back() == 100);
            return out.first.output ? out.first.output->string() : out.second;
        };
        const fs::path dir = fs::temp_directory_path() / ("lumen_sched_" + std::to_string(getpid()));
        fs::remove_all(dir);
        fs::create_directories(dir);
        const fs::path clip = dir / "in.mp4";
        CHECK(std::system(("ffmpeg -v error -f lavfi -i testsrc2=size=640x360:rate=24:duration=8 -pix_fmt yuv420p '" + clip.string() + "'").c_str()) == 0);
        ExportJob job;
        job.source = clip, job.target = dir / "out.mp4", job.codec = "x264";
        CHECK(run(job, false) == fs::weakly_canonical(job.target).string() && fs::exists(job.target));
        job.target = dir / "cancelled.mp4";
        CHECK(run(job, true).empty() && !fs::exists(job.target));
        job.source = dir / "missing.mov";
        CHECK(!run(job, false).empty() && !fs::exists(job.target));
        CHECK(run(ExportJob{"Test_chart.png", dir / "b.png"}, false) == fs::weakly_canonical(dir / "b.png").string());
        fs::remove_all(dir);
    }
    r.shutdown();
    std::puts("PASS scheduler");
}
