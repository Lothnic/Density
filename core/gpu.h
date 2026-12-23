#pragma once
// Device-resident frame for Graph::run on Vulkan (docs/gpu.md). Stages queue work with Stage::gpu;
// finish() uploads the host image once, records the queue into one command buffer, submits once and
// downloads once. Buffers, pipelines and the command buffer are kept between frames (core/vulkan.cpp).
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>
#include "film.h"
#include "image.h"

class GpuFrame {
public:
    // Throws when Vulkan is unavailable. `host` is read at finish() and overwritten with the result.
    // With `source`, the first finish() uploads `source` instead and `host` only receives the result,
    // which saves the caller a frame copy (Graph::run, Renderer::stages).
    // `bytes` is such a source at 8 bits.
    explicit GpuFrame(Image& host, const Image* source = nullptr, const Rgb8* bytes = nullptr);
    int width() const { return src8 ? src8->width : (src ? *src : host).width; }
    int height() const { return src8 ? src8->height : (src ? *src : host).height; }
    bool empty() const { return ops.empty(); }
    size_t range() const { return limit; }  // the device's maxStorageBufferRange, bytes
    size_t memory() const { return heap; }  // the device's own memory, bytes
    // Runs the queue: host.data holds the result, host.luma too when a pass wrote it. Empty queue: no-op.
    // With `out`, the last call: the result goes there, packed on the device, and host is left undefined.
    void finish(Rgb8* out = nullptr);

    // One compute dispatch over the frame. Bindings (set 0): 0 the frame's RGB (w*h*3 floats, in place),
    // 1 the other RGB buffer, 2 luma (w*h; uploaded from host.luma when it is set), 3 `tables`.
    // `swap`: the pass wrote binding 1, which becomes the frame. `luma`: the pass wrote binding 2.
    struct Pass {
        const uint32_t* code;  // SPIR-V from a generated <name>_comp.h; the pipeline is cached by this pointer
        size_t bytes;
        std::vector<uint8_t> push;  // push constants, at most 128 bytes
        uint32_t groups[3] = {1, 1, 1};
        std::vector<float> tables;
        bool swap = false, luma = false;
        // For a stateful pass, binding 3 reads and writes this buffer instead of tables.
        // Caller keeps it alive through finish(). It is updated only on successful return.
        std::vector<float>* feedback = nullptr;
        const std::vector<float>& payload() const { return feedback ? *feedback : tables; }
    };
    void pass(Pass p);
    template <class P>
    void pass(const uint32_t* code, size_t bytes, const P& push, uint32_t gx, uint32_t gy, std::vector<float> tables = {},
              bool swap = false, bool luma = false, std::vector<float>* feedback = nullptr) {
        static_assert(sizeof(P) <= 128);
        const auto* b = reinterpret_cast<const uint8_t*>(&push);
        pass(Pass{code, bytes, {b, b + sizeof(P)}, {gx, gy, 1}, std::move(tables), swap, luma, feedback});
    }

    // Film stage (core/film.cpp): `tables` go to scratch offset `off` (floats); each tile copies its
    // W x H window at (x0, y0) into the scratch, runs film.comp's passes, and writes its tw x th
    // interior at (x, y) to the other RGB buffer, which becomes the frame.
    struct Tile {
        std::vector<Params> passes;
        int x0, y0, W, H, x, y, tw, th;
    };
    void film(std::vector<float> tables, int off, std::vector<Tile> tiles);

private:
    struct Op {
        Pass pass;
        std::vector<Tile> tiles;  // non-empty: a film op, pass.tables at scratch offset `off`
        int off = 0;
    };
    Image& host;
    const Image* src = nullptr;
    const Rgb8* src8 = nullptr;
    size_t limit = 0, heap = 0;
    std::vector<Op> ops;
};

#ifndef WITH_VULKAN
inline GpuFrame::GpuFrame(Image& host, const Image*, const Rgb8*) : host(host) { throw std::runtime_error("Vulkan disabled in this build"); }
inline void GpuFrame::finish(Rgb8*) {}
inline void GpuFrame::pass(Pass) {}
inline void GpuFrame::film(std::vector<float>, int, std::vector<Tile>) {}
#endif
