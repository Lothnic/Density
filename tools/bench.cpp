// Performance bench (docs/performance.md): times the app's render paths on this machine.
//   bench [--work DIR] [section ...]   sections: preview playback slider open export movie crystal (default all)
// Inputs are generated once with the ffmpeg CLI into DIR (default /tmp/lumen-bench). Each section
// prints its timings and the process's peak RSS so far; run one section per process for its own peak.
#include <sys/resource.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "export.h"
#include "gpu.h"
#include "lut.h"
#include "media.h"
#include "microscope.h"
#include "print.h"
#include "resample.h"
#include "scheduler.h"

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {
fs::path work = "/tmp/lumen-bench";

double ms(Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); }
double pct(std::vector<double> v, double q) {
    std::sort(v.begin(), v.end());
    const double k = q * double(v.size() - 1);
    const size_t lo = size_t(k), hi = std::min(lo + 1, v.size() - 1);
    return v[lo] + (v[hi] - v[lo]) * (k - double(lo));
}
void report(const char* what, const std::vector<double>& t) {
    std::printf("  %-34s p50 %8.1f ms  p95 %8.1f ms  %6.1f fps\n", what, pct(t, .5), pct(t, .95), 1000 / pct(t, .5));
    std::fflush(stdout);
}
void peak() {
    rusage u{};
    getrusage(RUSAGE_SELF, &u);
    std::printf("  peak RSS %.0f MB\n", double(u.ru_maxrss) / 1024);
}
fs::path input(const std::string& name, const std::string& lavfi) {
    const fs::path p = work / name;
    if (!fs::exists(p)) {
        fs::create_directories(work);
        const std::string cmd = "ffmpeg -loglevel error -y " + lavfi + " '" + p.string() + "'";
        if (std::system(cmd.c_str())) throw std::runtime_error("ffmpeg failed: " + cmd);
    }
    return p;
}

const std::vector<Stock>& stocks() {
    static const auto s = loadStocks(shareDir(), profileDir());
    return s;
}
int gold() {
    for (size_t i = 0; i < stocks().size(); ++i)
        if (stocks()[i].key == "GOLD_200") return int(i) + 1;
    throw std::runtime_error("no GOLD_200 stock");
}
// Film Lab with a stock picked (main.Desk: defaults | Stock, Camera 0), and the stock's look
// (stock_recipe: grain 32, size 4, halation, bloom) on physical grain with chroma.
Settings stockOnly() { return withStock(Settings().with("Stock", gold()).with("Camera", 0), stocks()); }
Settings grainHalation() {
    const Stock& r = stocks()[size_t(gold() - 1)];
    return withStock(Settings()
                         .with("Stock", gold()).with("Grain", 32).with("Size", 4).with("Chroma", 40)
                         .with("Halation", std::nearbyint(std::min(100.0, r.strength * 60)))
                         .with("Bloom", std::nearbyint(100 * r.bloom)).with("Physical", 1),
                     stocks());
}

// The viewer's path (app/viewer.cpp): Graph::run on the frame, then 8-bit for display.
std::vector<double> frames(const Graph& g, const Image& src, const Settings& s, int n) {
    FrameInfo f;
    encode(g.run(src, s, f), false);  // warm: pipelines, tables
    std::vector<double> t;
    for (int i = 1; i <= n; ++i) {
        f.frame = i;  // a new film exposure each frame: grain moves
        const auto a = Clock::now();
        encode(g.run(src, s, f), false);
        t.push_back(ms(a));
    }
    return t;
}

void preview() {
    std::printf("1080p preview (Graph::run + 8-bit, 1920x1080)\n");
    const Image src = decodeStill(input("frame1080.png", "-f lavfi -i testsrc2=s=1920x1080 -frames:v 1"));
    for (BackendChoice b : {BackendChoice::Auto, BackendChoice::Cpu}) {
        const Graph g(backendLabel(b) != cpuLabel ? Backend::Vulkan : Backend::Cpu);
        std::printf(" %s\n", backendLabel(b).c_str());
        report("Film Lab default (stock)", frames(g, src, stockOnly(), 20));
        report("stock + grain + halation", frames(g, src, grainHalation(), 20));
    }
    peak();
}

// Where a frame's time goes: each graph stage on its own (profiling aid). 1080p, and a 720 px
// playback proxy of a 4K source (span 3840).
void stages() {
    std::printf("Stage times (frame 1; stock only, then stock + grain + halation)\n");
    const Image full = decodeStill(input("frame1080.png", "-f lavfi -i testsrc2=s=1920x1080 -frames:v 1"));
    for (Backend b : {Backend::Vulkan, Backend::Cpu})
    for (int span : {0, 3840}) {
        const Graph g(b);
        const Image src = span ? proxy(full, 720, 720) : full;
        for (const Settings& s : {stockOnly().effective(), grainHalation().effective()}) {
            FrameInfo f;
            f.frame = 1;
            f.span = span;
            g.run(src, s, f);
            Image x = src;
            std::printf(" %s %dx%d span %d\n", b == Backend::Cpu ? "CPU" : "Vulkan", src.width, src.height, span);
            for (const auto& st : g.stages()) {
                Image in = x, y;
                const auto a = Clock::now();
                // Vulkan: a stage with a GPU path runs alone on a resident frame (upload + run + download).
                std::optional<GpuFrame> gf;
                if (b == Backend::Vulkan) gf.emplace(in);
                const bool onGpu = gf && st->gpu(*gf, s, f);
                if (onGpu) gf->finish(), y = std::move(in);
                else y = st->apply(std::move(in), s, f);
                const double t = ms(a);
                if (t > .5) std::printf("  %-12s %8.1f ms%s\n", st->name().c_str(), t, onGpu ? "  (GPU, with transfers)" : "");
                x = std::move(y);
            }
            const auto a = Clock::now();
            encode(x, false);
            std::printf("  %-12s %8.1f ms\n", "encode", ms(a));
        }
    }
}

void playback() {
    std::printf("4K source playback (VideoDecoder at proxy width, render per frame, unthrottled)\n");
    const fs::path clip = input("clip4k.mp4", "-f lavfi -i testsrc2=s=3840x2160:r=24 -t 4 -c:v libx264 -preset ultrafast -pix_fmt yuv420p");
    const Settings s = grainHalation();
    const Graph g(renderBackend());
    for (int width : {720, 1280}) {
        for (bool render : {false, true}) {
            VideoDecoder dec(clip, width);
            dec.open(0, 4, {24, 1});
            Image img;
            std::vector<double> t, r;
            auto a = Clock::now();
            for (int k = 0; dec.next(img); ++k) {
                if (render) {
                    FrameInfo f;
                    f.frame = k;
                    f.span = 3840;
                    const auto b = Clock::now();
                    encode(g.run(img, s, f), false);
                    r.push_back(ms(b));
                }
                t.push_back(ms(a));
                a = Clock::now();
            }
            t.erase(t.begin());  // first frame: open and seek
            if (render) report("  of which render", r);
            char what[64];
            std::snprintf(what, sizeof what, "%d px %s", width, render ? "decode + render" : "decode only");
            report(what, t);
        }
    }
    peak();
}

void slider() {
    std::printf("Slider latency (24 MP still, 1300x950 proxy, change -> preview ready)\n");
    const Image full = decodeStill(input("still24.png", "-f lavfi -i testsrc2=s=6000x4000 -frames:v 1"));
    const Image px = proxy(full, 1300, 950);
    const Settings base = grainHalation();
    Renderer r;
    std::printf(" %s, proxy %dx%d\n", r.device().c_str(), px.width, px.height);
    for (const char* key : {"Exposure", "Saturation", "Halation"}) {
        // Viewer path today: Graph::run on the proxy per change (app/viewer.cpp).
        std::vector<double> direct, queued;
        const Graph g(renderBackend());
        FrameInfo f;
        f.span = 6000;
        g.run(px, base, f);
        for (int i = 0; i < 24; ++i) {
            const auto a = Clock::now();
            encode(g.run(px, base.with(key, 5 + i), f), false);
            direct.push_back(ms(a));
        }
        // Scheduler path: Renderer::submit with the stage cache, one change at a time.
        std::mutex m;
        std::condition_variable cv;
        for (int i = 0; i < 25; ++i) {
            RenderRequest q{px, base.with(key, 5 + i)};
            q.span = 6000;
            bool done = false;
            const auto a = Clock::now();
            r.submit(q, [&](uint64_t, Image) { std::lock_guard l(m); done = true; cv.notify_one(); },
                     [&](uint64_t, std::string e) { std::fprintf(stderr, "%s\n", e.c_str()); std::exit(1); });
            std::unique_lock l(m);
            cv.wait(l, [&] { return done; });
            if (i) queued.push_back(ms(a));  // the first fills the cache
        }
        report((std::string(key) + " graph").c_str(), direct);
        report((std::string(key) + " renderer (cached)").c_str(), queued);
    }
    peak();
}

void exporting() {
    std::printf("24 MP still export (exportMedia, stock + grain + halation)\n");
    const fs::path src = input("still24.png", "-f lavfi -i testsrc2=s=6000x4000 -frames:v 1");
    std::printf(" %s\n", backendLabel(backendFromEnv()).c_str());
    for (const char* ext : {".jpg", ".tif"}) {
        std::vector<double> t;
        for (int i = 0; i < 3; ++i) {
            const fs::path out = work / (std::string("out") + ext);
            fs::remove(out);
            ExportJob job;
            job.source = src;
            job.target = out;
            job.grade = grainHalation();
            const auto a = Clock::now();
            exportMedia(job, [](int) {}, [] { return false; });
            t.push_back(ms(a));
        }
        report(ext, t);
    }
    peak();
}

// Desk::prepare: probe, full decode and the preview proxy. DIR/still24.dng is timed when it is there.
void opening() {
    std::printf("Opening a 24 MP photo (probe + decode + proxy)\n");
    input("still24.png", "-f lavfi -i testsrc2=s=6000x4000 -frames:v 1");
    input("photo24.jpg", "-f lavfi -i testsrc2=s=6000x4000,noise=alls=14 -frames:v 1 -q:v 3");
    for (const char* name : {"photo24.jpg", "still24.png", "still24.dng"}) {
        const fs::path p = work / name;
        if (!fs::exists(p)) continue;
        std::vector<double> t;
        for (int i = 0; i < 4; ++i) {
            fs::last_write_time(p, fs::file_time_type::clock::now());  // a RAW is developed once per file version
            const auto a = Clock::now();
            probe(p);
            const Image full = decodeStill(p);
            const Image px = proxy(full, 1300, 950);
            t.push_back(ms(a));
        }
        report(name, t);
    }
    peak();
}

void movie() {
    std::printf("Video export (stock + grain + halation, no audio)\n");
    const fs::path hd = input("clip1080.mp4", "-f lavfi -i testsrc2=s=1920x1080:r=24 -t 5 -c:v libx264 -preset ultrafast -pix_fmt yuv420p");
    const fs::path uhd = input("clip4k.mp4", "-f lavfi -i testsrc2=s=3840x2160:r=24 -t 4 -c:v libx264 -preset ultrafast -pix_fmt yuv420p");
    const char* only = std::getenv("BENCH_CODEC");  // x264 or nvenc
    for (const fs::path& src : {hd, uhd})
        for (const char* codec : {"x264", "nvenc"}) {
            if (only && std::string(only) != codec) continue;
            const MediaInfo info = probe(src);
            if (std::string(codec) == "nvenc" && !nvencAvailable(info.width, info.height, info.fps)) continue;
            const fs::path out = work / "out.mp4";
            fs::remove(out);
            ExportJob job;
            job.source = src;
            job.target = out;
            job.grade = grainHalation();
            job.codec = codec;
            const auto a = Clock::now();
            exportMedia(job, [](int) {}, [] { return false; });
            report((src.stem().string() + " " + codec + ", per frame").c_str(), {ms(a) / std::round(info.duration * info.fps.value())});
        }
    peak();
}

void crystal() {
    std::printf("Crystal region (Microscope inspect, 256 px view, 24 MP frame)\n");
    Image lin = decodeStill(input("still24.png", "-f lavfi -i testsrc2=s=6000x4000 -frames:v 1"));
    for (float& v : lin.data) v = linear(v);
    const auto frame = std::make_shared<const Image>(std::move(lin));
    for (CrystalDevice d : {CrystalDevice::Auto, CrystalDevice::Cpu})
        for (int scale : {1, 4}) {
            if (d == CrystalDevice::Cpu && scale == 1) continue;  // ~100 s a region: not a preview
            MicroscopeRequest q;
            q.linear = frame;
            q.fullWidth = frame->width, q.fullHeight = frame->height;
            q.region = {2900, 1900, 256 / scale, 256 / scale, 0, scale};
            q.grade = grainHalation();
            q.device = d;
            std::string dev;
            std::vector<double> t;
            for (int i = 0; i < 4; ++i) {
                q.frame = i;
                const auto a = Clock::now();
                dev = inspect(q).device;
                if (i) t.push_back(ms(a));
            }
            char what[64];
            std::snprintf(what, sizeof what, "%s, %dx zoom", dev.c_str(), scale);
            report(what, t);
        }
    peak();
}
}  // namespace

int main(int argc, char** argv) {
    setupRendering();  // as the app and CLI
    std::vector<std::string> run;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--work" && i + 1 < argc) work = argv[++i];
        else run.push_back(a);
    }
    if (run.empty()) run = {"preview", "playback", "slider", "open", "export", "movie", "crystal"};
    try {
        for (const std::string& s : run) {
            if (s == "preview") preview();
            else if (s == "stages") stages();
            else if (s == "playback") playback();
            else if (s == "slider") slider();
            else if (s == "open") opening();
            else if (s == "export") exporting();
            else if (s == "movie") movie();
            else if (s == "crystal") crystal();
            else throw std::invalid_argument("unknown section " + s);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
