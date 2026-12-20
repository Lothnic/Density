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
    const std::vector<std::unique_ptr<Stage>>& stages() const { return list; }

private:
    std::vector<std::unique_ptr<Stage>> list;
    Backend backend;
};
