#pragma once
// 1.0 frames.py, temporal.py, tube.py and lab.damage.
// Randomness: 1.0 draws from NumPy generators; 2.0 uses the counter hash below, keyed the way
// 1.0 seeds its generators, so every effect is a pure function of (Seed, exposure) and seeking
// reproduces a frame exactly. The draws differ from 1.0 (see docs/2.0.md, "Random elements").
#include <cstdint>
#include <initializer_list>
#include <vector>
#include "pil.h"
#include "film.h"

namespace rnd {
uint64_t key(std::initializer_list<int64_t> parts);
double uniform(uint64_t k, int64_t i = 0);  // [0, 1)
double normal(uint64_t k, int64_t i = 0);   // unit normal (Box-Muller on two draws)
}  // namespace rnd

namespace temporal {
// Film exposure index for output frame `frame` at fps num/den; Film fps 0 or no clock keeps `frame`.
int64_t exposure(int64_t frame, int64_t fpsNum, int64_t fpsDen, const Settings& s);
double smooth(int64_t seed, int64_t tag, double e, double period);
double flicker(const Settings& s, int64_t e);  // unit-variance value noise; engine scales by Flicker*.0012
void weave(const Settings& s, int64_t e, double m, double& a, double& b);
// engine.render's gate transform for offsets a, b (Weave/Jitter/Breathing), 8-bit like 1.0.
Plane weaveImage(const Plane& in, const Settings& s, int frame, double a, double b);
}  // namespace temporal

// engine.render after to_image. Each converts to 8-bit as to_image does and returns 8-bit levels.
class DustStage : public Stage {
public:
    std::string name() const override { return "dust"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};
class ScratchStage : public Stage {
public:
    std::string name() const override { return "scratches"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};
class WeaveStage : public Stage {
public:
    std::string name() const override { return "weave"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};
class FrameStage : public Stage {  // frames.apply
public:
    std::string name() const override { return "frames"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};

// lab.damage: ageing texture, mottle and edge fog (Years > 0). Float in, float out.
class DamageStage : public Stage {
public:
    std::string name() const override { return "damage"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;  // idle grades only (docs/gpu.md)
};

// tube.Target: three photoconductive targets with charge carried between reads.
// Input is display sRGB (1.0 converts the input space first; the colour stage owns that).
class Tube {
public:
    Image read(const Image& in, const Settings& s, double dt = 1.0 / 30, Backend backend = Backend::Cpu);
    Backend lastBackend() const { return last; }
private:
    Backend last = Backend::Cpu;
    int width = 0, height = 0;
    std::vector<float> state;  // q RGB, traps RGB, fatigue Y, identical layout on CPU and Vulkan
};
// Renderer 2 as engine.render runs it: a fresh target, one read. Graph returns its output.
class TubeStage : public Stage {
public:
    std::string name() const override { return "tube"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;
};
