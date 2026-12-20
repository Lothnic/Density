// Renderer: 1.0 preview.Preview/Latest, main.Writer and filmcore.device over the 2.0 Graph.
#include "scheduler.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_map>
#include "frames.h"
#include "print.h"

BackendChoice backendFromEnv() {
    const char* v = std::getenv("LUMEN_BACKEND");
    std::string s = v ? v : "auto";
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (s == "auto") return BackendChoice::Auto;
    // ponytail: 1.0's "python" (reference renderer without the native core) has no 2.0 counterpart: CPU.
    if (s == "cpu" || s == "python") return BackendChoice::Cpu;
    if (s == "vulkan") return BackendChoice::Vulkan;
    throw std::invalid_argument("LUMEN_BACKEND must be auto, cpu, vulkan or python");
}

namespace {
const char* cpuLabel = "CPU / C++20";

// filmcore._device: lumen_device(0) picks Vulkan only on a hardware device (vulkan.cpp ranks
// discrete GPUs first by device type), lumen_device(2) any Vulkan device or 1.0's error.
std::string backendLabel(BackendChoice b) {
    if (b == BackendChoice::Cpu) return cpuLabel;
    try {
        std::string name = vulkanDevice();
        if (b == BackendChoice::Auto && name.starts_with("Vulkan software")) return cpuLabel;
        return name;
    } catch (const std::exception&) {
        if (b == BackendChoice::Auto) return cpuLabel;
        throw std::runtime_error("Vulkan compute unavailable. Check the driver and the build.");
    }
}

// The first graph stage that reads each grade key. Stage i's cache key covers the keys whose first
// reader is at or before i, so a change to a later key reuses every earlier stage. A key missing
// here counts as read by the first stage (always safe). test_scheduler checks every entry by
// perturbing the key and comparing the stages before its reader bit for bit.
const std::map<std::string, std::string>& firstReader() {
    static const std::map<std::string, std::string> table = [] {
        std::map<std::string, std::string> t;
        auto put = [&](const char* stage, std::initializer_list<const char*> keys) {
            for (const char* k : keys) t[k] = stage;
        };
        put("optics", {"Acutance", "AH backing", "Bloom", "Broad halo", "Burn", "Burn reach", "Burn warmth",
                       "Clip boost", "Filter", "Filter warmth", "Gauge", "Halation", "Halation threshold", "Leak",
                       "Leak spread", "Leak warmth", "Roll", "Strength", "Vignette", "Vintage Lens",
                       "profile.halation_radius", "profile.halation_red", "profile.halation_green",
                       "profile.halation_blue"});
        put("age", {"Years", "Storage", "Character", "Lab correction", "profile.iso", "profile.is_bw"});
        put("gold", {"Dev temp", "Dev time", "Discrete sites", "Grain", "Illuminant", "Mix", "Push pull", "Size"});
        put("film", {"Chroma", "Crispness", "Dye diffusion", "Grain highlights", "Grain midtones", "Grain shadows",
                     "Grain ISO", "Physical", "profile.category", "profile.cube", "profile.grain_coeff"});
        put("damage", {"Edge Fog", "Mottle", "Texture"});
        put("print", {"Output", "Paper", "Print contrast", "Print exposure", "Grade", "Paper warmth", "Shadow toner",
                      "Highlight toner", "Shadows tone", "Highlights tone", "Black point", "White point", "Sharpen"});
        put("saturation", {"Saturation"});
        put("dust", {"Dust", "Dust life"});
        put("scratches", {"Scratches", "Scratch drift"});
        put("weave", {"Weave", "Jitter", "Breathing"});
        put("frames", {"Frame border", "Frame corners", "Frame style", "Gate flicker", "Gate glow", "Gate leaks",
                       "Gate roughness", "Gate softness", "Hole glow", "Hole warmth", "Instant chemistry",
                       "Instant margin", "Instant scratches", "Instant sheen", "Instant texture"});
        return t;
    }();
    return table;
}

uint64_t mix(uint64_t h, uint64_t v) {  // splitmix64 step over the running hash
    uint64_t z = h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2));
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}
uint64_t bytes(const void* p, size_t n) { return std::hash<std::string_view>{}({static_cast<const char*>(p), n}); }
uint64_t text(const std::string& s) { return bytes(s.data(), s.size()); }

bool same(const Image& a, const Image& b) {
    return a.width == b.width && a.height == b.height && a.data.size() == b.data.size() && a.luma == b.luma &&
           std::memcmp(a.data.data(), b.data.data(), a.data.size() * sizeof(float)) == 0;
}
size_t footprint(const Image& x) { return (x.data.size() + x.luma.size()) * sizeof(float) + sizeof(Image); }

struct Cancelled {};
}  // namespace

std::string deviceLabel(BackendChoice b, const Settings& s) {
    if (int r = s.integer("Renderer")) return r == 2 ? "Tube · CPU" : "Physical · CPU";
    return backendLabel(b);
}

struct Renderer::State {
    BackendChoice choice;
    // Graph and device swap together when Vulkan fails under Auto (1.0 filmcore._failed).
    std::mutex graphLock;
    std::shared_ptr<const Graph> graph;
    std::string label;
    bool vulkan = false;

    // Stage cache: LRU by key, shared images (a stage that changes nothing shares its input).
    std::mutex cacheLock;
    std::list<std::pair<uint64_t, std::shared_ptr<const Image>>> lru;
    std::unordered_map<uint64_t, decltype(lru)::iterator> index;
    size_t used = 0;
    uint64_t hits = 0, misses = 0;

    // Tube (Renderer 2) charge carried between reads of one clip (preview.Preview.process).
    std::mutex tubeLock;
    std::optional<Tube> tube;
    const void* tubeClip = nullptr;
    double stamp = 0;

    // Preview worker (preview.Latest).
    struct Job { uint64_t generation; RenderRequest request; Ready ready; Failed failed; };
    std::mutex jobLock;
    std::condition_variable wake;
    std::optional<Job> pending;
    bool running = false, stopping = false;
    std::atomic<uint64_t> generation{0};
    std::thread worker;

    // Export (main.Writer).
    std::mutex exportLock;
    std::thread exporter;
    bool exporting = false;
    std::atomic<bool> cancel{false};
    uint64_t exports = 0;

    explicit State(BackendChoice b) : choice(b) {
        label = backendLabel(b);
        vulkan = label != cpuLabel;
        graph = std::make_shared<Graph>(vulkan ? Backend::Vulkan : Backend::Cpu);
        worker = std::thread([this] { loop(); });
    }

    std::shared_ptr<const Image> lookup(uint64_t k) {
        std::lock_guard lock(cacheLock);
        auto it = index.find(k);
        if (it == index.end()) return nullptr;
        lru.splice(lru.begin(), lru, it->second);
        return it->second->second;
    }
    void store(uint64_t k, std::shared_ptr<const Image> x) {
        std::lock_guard lock(cacheLock);
        if (index.count(k)) return;
        // ponytail: an image shared by several keys is counted once per key; the limit errs low.
        used += footprint(*x);
        lru.emplace_front(k, std::move(x));
        index[k] = lru.begin();
        while (used > cacheLimit && !lru.empty()) {
            used -= footprint(*lru.back().second);
            index.erase(lru.back().first);
            lru.pop_back();
        }
    }
    void clearCache() {
        std::lock_guard lock(cacheLock);
        lru.clear(), index.clear(), used = 0;
    }

    // Auto on Vulkan: a failed film pass switches to the CPU for good, with 1.0's warning.
    std::shared_ptr<const Graph> fallBack(const std::exception& e) {
        std::lock_guard lock(graphLock);
        if (vulkan) {
            std::fprintf(stderr, "Vulkan failed, switching to native CPU. %s\n", e.what());
            vulkan = false;
            label = cpuLabel;
            graph = std::make_shared<Graph>(Backend::Cpu);
            clearCache();
        }
        return graph;
    }

    // engine.render through the graph's stages. With `cached`, each stage's output is kept under
    // (source, frame info, profile, settings read up to that stage) and the deepest hit resumes.
    // `ticket`: the preview generation this run belongs to; a newer one cancels between stages.
    Image stages(const Image& source, const Settings& s, const FrameInfo& f, bool cached, uint64_t ticket) {
        std::shared_ptr<const Graph> g;
        bool onVulkan;
        {
            std::lock_guard lock(graphLock);
            g = graph, onVulkan = vulkan;
        }
        const auto& list = g->stages();
        const size_t n = list.size();
        std::vector<uint64_t> keys(n);
        std::shared_ptr<const Image> x;
        size_t start = 0;
        if (cached) {
            uint64_t base = mix(bytes(source.data.data(), source.data.size() * sizeof(float)),
                                bytes(source.luma.data(), source.luma.size() * sizeof(float)));
            for (int64_t v : std::initializer_list<int64_t>{source.width, source.height, f.frame, int64_t(f.seed), f.fullWidth, f.fullHeight,
                              f.x, f.y, f.span, int64_t(onVulkan)})
                base = mix(base, uint64_t(v));
            // Profile version: a stock table rewritten in place (same path) must not hit.
            std::error_code ec;
            const std::string cube = s.text("profile.cube");
            if (!cube.empty()) {
                auto t = std::filesystem::last_write_time(cube, ec);
                base = mix(base, ec ? 0 : uint64_t(t.time_since_epoch().count()));
            }
            std::vector<uint64_t> part(n, 0);
            std::map<std::string, size_t> position;
            for (size_t i = 0; i < n; ++i) position.emplace(list[i]->name(), i);
            auto stageOf = [&](const std::string& key) {
                auto r = firstReader().find(key);
                if (r == firstReader().end()) return size_t(0);
                auto p = position.find(r->second);
                return p == position.end() ? size_t(0) : p->second;
            };
            for (const auto& [k, v] : s.numbers()) {
                size_t i = stageOf(k);
                uint64_t bits;
                std::memcpy(&bits, &v, sizeof bits);
                part[i] = mix(mix(part[i], text(k)), bits);
            }
            for (const auto& [k, v] : s.texts()) {
                size_t i = stageOf(k);
                part[i] = mix(mix(part[i], text(k)), text(v) ^ 0x7465787400000000ull);
            }
            for (size_t i = 0; i < n; ++i) keys[i] = base = mix(base, part[i]);
            for (size_t i = n; i-- > 0;)
                if ((x = lookup(keys[i]))) {
                    start = i + 1;
                    break;
                }
            std::lock_guard lock(cacheLock);
            hits += start, misses += n - start;
        }
        if (!x) x = std::make_shared<const Image>(source);
        for (size_t i = start; i < n; ++i) {
            if (ticket && ticket != generation) throw Cancelled{};
            std::shared_ptr<const Image> y;
            try {
                y = std::make_shared<const Image>(list[i]->apply(*x, s, f));
            } catch (const std::exception& e) {
                if (!(onVulkan && choice == BackendChoice::Auto && list[i]->name() == "film")) throw;
                g = fallBack(e);
                onVulkan = false, cached = false;  // keys hold the Vulkan flag; this run stays uncached
                y = std::make_shared<const Image>(g->stages()[i]->apply(*x, s, f));
            }
            if (same(*y, *x)) y = x;
            if (cached) store(keys[i], y);
            x = std::move(y);
        }
        return *x;
    }

    Image run(const RenderRequest& r, bool precise, bool cached, uint64_t ticket) {
        const Settings s = r.grade.effective();
        if (s.isDefault()) return r.source;  // 1.0: if p==defaults: return im.copy()
        std::shared_ptr<const Graph> g;
        {
            std::lock_guard lock(graphLock);
            g = graph;
        }
        if (s.integer("Renderer") == 2) {
            // preview.Preview.process: one Target per clip while time advances by under 0.25 s.
            // colour.to_working is the graph's first stage (1.0 runs it inside Target.read).
            Image x = g->stages().front()->apply(r.source, s, FrameInfo{});
            std::lock_guard lock(tubeLock);
            double dt = tube ? r.seconds - stamp : 0;
            if (!tube || tubeClip != r.clip || !(0 < dt && dt < .25)) tube.emplace(), dt = 1. / 30;
            tubeClip = r.clip, stamp = r.seconds;
            return encode(tube->read(x, s, dt), precise);
        }
        {
            std::lock_guard lock(tubeLock);
            tube.reset(), tubeClip = nullptr, stamp = 0;
        }
        FrameInfo f;
        f.frame = int(temporal::exposure(r.frame, r.fps.num, r.fps.den, s));
        f.span = r.span;
        return encode(stages(r.source, s, f, cached, ticket), precise);
    }

    void loop() {
        for (;;) {
            Job job;
            {
                std::unique_lock lock(jobLock);
                wake.wait(lock, [&] { return stopping || pending; });
                if (stopping) return;
                job = std::move(*pending);
                pending.reset();
                running = true;
            }
            try {
                Image out = run(job.request, false, true, job.generation);
                if (job.generation == generation && job.ready) job.ready(job.generation, std::move(out));
            } catch (const Cancelled&) {
            } catch (const std::exception& e) {
                std::string message = e.what();
                if (message.empty()) message = "Could not render preview";
                if (job.generation == generation && job.failed) job.failed(job.generation, message);
            }
            std::lock_guard lock(jobLock);
            running = false;
        }
    }
};

Renderer::Renderer(BackendChoice backend) : state_(std::make_unique<State>(backend)) {}
Renderer::~Renderer() { shutdown(); }

Image Renderer::render(const RenderRequest& r, bool precise) { return state_->run(r, precise, false, 0); }

uint64_t Renderer::submit(RenderRequest r, Ready ready, Failed failed) {
    std::lock_guard lock(state_->jobLock);
    const uint64_t g = ++state_->generation;
    state_->pending = State::Job{g, std::move(r), std::move(ready), std::move(failed)};
    state_->wake.notify_one();
    return g;
}

void Renderer::invalidate() {
    std::lock_guard lock(state_->jobLock);
    ++state_->generation;
    state_->pending.reset();
}

bool Renderer::busy() const {
    std::lock_guard lock(state_->jobLock);
    return state_->running || state_->pending;
}

uint64_t Renderer::startExport(ExportJob job, std::function<void(int)> progress,
                               std::function<void(ExportResult, std::string)> done) {
    State& st = *state_;
    std::lock_guard lock(st.exportLock);
    if (st.exporting) throw std::runtime_error("An export is already running");
    // The last job has ended or is inside `done`; from `done` itself it cannot join itself.
    if (st.exporter.joinable()) {
        if (st.exporter.get_id() == std::this_thread::get_id()) st.exporter.detach();
        else st.exporter.join();
    }
    st.exporting = true;
    st.cancel = false;
    st.exporter = std::thread([&st, job = std::move(job), progress = std::move(progress), done = std::move(done)] {
        ExportResult result;
        std::string error;
        try {
            result = exportMedia(job, progress ? progress : [](int) {}, [&st] { return st.cancel.load(); });
        } catch (const std::exception& e) {
            error = e.what();
        }
        {
            std::lock_guard lock(st.exportLock);
            st.exporting = false;
        }
        if (done) done(std::move(result), std::move(error));
    });
    return ++st.exports;
}

void Renderer::cancelExport() { state_->cancel = true; }

void Renderer::shutdown() {
    State& st = *state_;
    invalidate();
    cancelExport();
    {
        std::lock_guard lock(st.jobLock);
        st.stopping = true;
        st.wake.notify_all();
    }
    if (st.worker.joinable()) st.worker.join();
    std::thread exporter;
    {
        std::lock_guard lock(st.exportLock);  // the export thread takes this lock as it ends
        exporter = std::move(st.exporter);
    }
    if (exporter.joinable()) exporter.join();
}

std::string Renderer::device() const {
    std::lock_guard lock(state_->graphLock);
    return state_->label;
}

Renderer::CacheStats Renderer::cacheStats() const {
    std::lock_guard lock(state_->cacheLock);
    return {state_->hits, state_->misses, state_->used};
}
