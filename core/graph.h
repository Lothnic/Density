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
    Backend selectedBackend() const { return backend; }
    const std::vector<std::unique_ptr<Stage>>& stages() const { return list; }

private:
    // The stages in order; with `gpu`, those whose gpu() accepts queue on it (Graph::run).
    void pass(Image& x, const Settings& s, const FrameInfo& f, class GpuFrame* gpu) const;
    std::vector<std::unique_ptr<Stage>> list;
    Backend backend;
};
