#pragma once
#include <memory>
#include <vector>
#include "film.h"
#include "stage.h"

// The render pipeline: stages in 1.0 engine.render order (see graph.cpp).
class Graph {
public:
    explicit Graph(Backend backend = Backend::Cpu);
    Image run(const Image& in, const Settings& s, const FrameInfo& f) const;
    // The same render from and to 8 bits: run(toImage(in)) rounded as toRgb8, without the float copies.
    Rgb8 run8(const Rgb8& in, const Settings& s, const FrameInfo& f) const;
    Image run(const Rgb8& in, const Settings& s, const FrameInfo& f) const;
    Backend selectedBackend() const { return backend; }
    const std::vector<std::unique_ptr<Stage>>& stages() const { return list; }

private:
    // One of `in` and `bytes` is the source, one of `out` and `out8` takes the result.
    void render(const Image* in, const Rgb8* bytes, const Settings& grade, const FrameInfo& f, Image* out, Rgb8* out8) const;
    // The stages in order; with `gpu`, those whose gpu() accepts queue on it (render).
    void pass(Image& x, const Settings& s, const FrameInfo& f, class GpuFrame* gpu, Rgb8* out8) const;
    std::vector<std::unique_ptr<Stage>> list;
    Backend backend;
};
