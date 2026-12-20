// 1.0 tube.py: three photoconductive targets with trapped charge and beam-limited readout.
// float32 arithmetic in NumPy's order; scalars are cast to float as NumPy 2 does.
#include <algorithm>
#include <cmath>
#include "frames.h"

namespace {
// scipy convolve1d along rows, mode "nearest", symmetric weights centred on the middle tap.
std::vector<float> rows(const std::vector<float>& v, int w, int h, std::initializer_list<double> taps) {
    std::vector<double> k(taps);
    int r = int(k.size()) / 2;
    std::vector<float> out(v.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                double s = 0;
                for (int i = 0; i < int(k.size()); ++i) s += k[i] * v[(size_t(y) * w + std::clamp(x + i - r, 0, w - 1)) * 3 + c];
                out[(size_t(y) * w + x) * 3 + c] = float(s);
            }
    return out;
}
}  // namespace

Image Tube::read(const Image& in, const Settings& p, double dt) {
    Plane src = pil::fromImage(in);
    int W = src.w, H = src.h;
    // Constant target sampling density at different video export sizes.
    double scale = std::min(1.0, 960.0 / std::max(W, H));
    if (scale < 1) src = pil::resize(src, std::max(1, int(std::nearbyint(W * scale))), std::max(1, int(std::nearbyint(H * scale))), pil::Bilinear);
    int w = src.w, h = src.h;
    size_t n = size_t(w) * h;
    if (q.size() != n * 3) q.assign(n * 3, 0), trap.assign(n * 3, 0), fatigue.assign(n, 0);
    // One full read per source sample. Integrate long frame intervals in substeps.
    int count = std::max(1, int(std::nearbyint(30 * dt)));
    dt = std::max(.001, std::min(.2, dt / count));
    double r = p.number("Traps") / 100;
    const float tauMul[3] = {1.18f, .82f, 1.04f}, fatMul[3] = {.06f, .63f, .015f};
    float ev = float(std::pow(2.0, p.number("Tube EV") / 10)), dt30 = float(dt * 30), tauBase = float(.028 + r * 1.2);
    float capture = float(.04 + .47 * r), beam = float((.78 + .015 * p.number("Beam")) * dt * 30);
    float fatigueDecay = float(std::exp(-dt / 3.5)), qDecay = float(std::exp(-dt / .85)), mdt = float(-dt), fdt = float(dt);
    float fat = float(p.number("Fatigue")), rate[3];
    for (int c = 0; c < 3; ++c) rate[c] = 1 - std::exp(mdt / (tauBase * tauMul[c]));
    std::vector<float> v(n * 3);
    for (size_t i = 0; i < n; ++i) {
        float incoming[3], signal[3], dmax = -1e30f;
        for (int c = 0; c < 3; ++c) {
            float x = src.v[i * 3 + c] / 255.0f;
            float light = x * (x * (.305306011f * x + .682171111f) + .012522878f) * ev;
            float drive = light + 3.5f * std::max(light - .70f, 0.f);
            dmax = std::max(dmax, drive);
            incoming[c] = drive * dt30;
        }
        float stress = fdt * std::max(dmax - 1.1f, 0.f) * fat * .0325f;
        for (int step = 0; step < count; ++step) {
            fatigue[i] = std::clamp(fatigue[i] * fatigueDecay + stress, 0.f, 1.f);
            for (int c = 0; c < 3; ++c) {
                float& t = trap[i * 3 + c];
                float released = t * rate[c];
                float captured = std::min(incoming[c] * capture, std::max(0.f, 6 - t + released));
                t += captured - released;
                float qq = q[i * 3 + c] * qDecay + incoming[c] - captured + released;
                float removal = 1 - std::exp(mdt * (55 + 90 * std::min(qq, 1.f)));
                signal[c] = std::min(qq * removal, beam);
                q[i * 3 + c] = std::clamp(qq - signal[c], 0.f, 4.f);
            }
        }
        for (int c = 0; c < 3; ++c) {
            float sg = signal[c] / dt30 * (1 - fatigue[i] * fatMul[c]);
            v[i * 3 + c] = std::sqrt(sg / (sg + .82f));
        }
    }
    std::vector<float> s = rows(v, w, h, {.15, .7, .15}), slow = rows(v, w, h, {.25, 0, .5, 0, .25});
    Plane out(w, h, 3);
    for (size_t i = 0; i < n; ++i) {
        float luma = (s[i * 3] - slow[i * 3]) * .299f + (s[i * 3 + 1] - slow[i * 3 + 1]) * .587f + (s[i * 3 + 2] - slow[i * 3 + 2]) * .114f;
        for (int c = 0; c < 3; ++c)
            out.v[i * 3 + c] = uint8_t(std::clamp(((slow[i * 3 + c] + luma) * 1.22f - .012f) * 255 + .5f, 0.f, 255.f));
    }
    return pil::toImage(scale < 1 ? pil::resize(out, W, H, pil::Bilinear) : out);
}

// Renderer 2 stays on the CPU (docs/gpu.md, renderers): Graph::run ends after the tube's apply(), so a
// queued tube would be followed by the later stages; frames over 960 px need Pillow's resample
// coefficients, private to pil.cpp; export and playback read through a host Tube outside the graph.
// Outside Renderer 2 the device-resident frame is left alone.
bool TubeStage::gpu(GpuFrame&, const Settings& s, const FrameInfo&) const { return s.integer("Renderer") != 2; }

Image TubeStage::apply(Image in, const Settings& s, const FrameInfo&) const {
    if (s.integer("Renderer") != 2) return in;
    return Tube().read(in, s);
}
