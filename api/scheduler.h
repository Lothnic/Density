#pragma once
// Renderer: the one entry point the UI and CLI use to render (1.0 preview.Preview/Latest,
// engine.render callers, main.Writer). It owns the Graph, picks the backend, renders previews at
// proxy size with the full-resolution span, tiles large renders, caches stage results, coalesces
// preview requests and runs exports in the background.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include "export.h"
#include "film.h"
#include "graph.h"
#include "keyframes.h"
#include "media.h"

// filmcore.device / LUMEN_BACKEND: auto (Vulkan when present, else CPU), cpu, vulkan.
enum class BackendChoice { Auto, Cpu, Vulkan };
BackendChoice backendFromEnv();  // throws on an unknown LUMEN_BACKEND, as 1.0
std::string deviceLabel(BackendChoice b, const Settings& s);  // status text: "Tube · CPU", "Physical · CPU", GPU name

struct RenderRequest {
    Image source;           // proxy or full image (display RGB)
    Settings grade;         // stock resolved (withStock); keyframes already evaluated
    int frame = 0;          // output frame index; mapped to the film exposure with temporal.exposure
    Rational fps;           // clip rate, 0 for stills
    double seconds = 0;     // media time (tube charge carries across 0 < dt < 0.25 s)
    int span = 0;           // full-resolution long side when source is a proxy (grain keeps film scale)
    const void* clip = nullptr;  // identity of the source clip: a new clip resets the tube
};

class Renderer {
public:
    explicit Renderer(BackendChoice backend = BackendChoice::Auto);
    ~Renderer();
    // engine.render(precise) through filmlab.effective; the default grade returns the source.
    // Tiled above `tile` pixels on the long side (tiles equal an untiled render exactly).
    Image render(const RenderRequest& r, bool precise = true);

    // preview.Latest: at most one preview in flight and one pending; a newer submit replaces the
    // pending one and invalidates the running one (its result is dropped). Callbacks run on the
    // render thread; the UI marshals them. A failure reports 1.0's message.
    using Ready = std::function<void(uint64_t generation, Image)>;
    using Failed = std::function<void(uint64_t generation, std::string)>;
    uint64_t submit(RenderRequest r, Ready ready, Failed failed);
    void invalidate();      // drop pending and in-flight results (seek, new media)
    bool busy() const;      // a preview is running (tick backpressure in main.Desk.tick)

    // Background export (main.Writer): one job at a time, progress 0..100, cancellable.
    uint64_t startExport(ExportJob job, std::function<void(int)> progress,
                         std::function<void(ExportResult, std::string error)> done);
    void cancelExport();
    void shutdown();        // cancel and wait (main.Desk.shutdown)

    std::string device() const;
    static constexpr int tile = 512;  // FilmStage tile, also the scheduler's

    // Preview stage cache (submit only; render() never caches): stages reused and run since
    // construction, and bytes held. Least recently used entries go beyond cacheLimit.
    struct CacheStats { uint64_t hits = 0, misses = 0; size_t bytes = 0; };
    CacheStats cacheStats() const;
    static constexpr size_t cacheLimit = size_t(768) << 20;

private:
    struct State;
    std::unique_ptr<State> state_;
};
