// 1.0 tube.py: three photoconductive targets with trapped charge and beam-limited readout.
// float32 arithmetic in NumPy's order; scalars are cast to float as NumPy 2 does.
#include <algorithm>
#include <cmath>
#include "frames.h"
#include "gpu.h"
#ifdef WITH_VULKAN
#include "tube_comp.h"
#endif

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

// The temporal constants are computed once on the host, identically for both backends.
// All fields are 32-bit scalars to match tube.comp's push constant layout.
struct Read {
    int count;
    float fdt, dt30, ev, capture, beam, fatigueDecay, qDecay, fat, rate[3];
};

Read parameters(const Settings& p, double dt) {
    // One full read per source sample. Integrate long frame intervals in substeps.
    const int count = std::max(1, int(std::nearbyint(30 * dt)));
    dt = std::max(.001, std::min(.2, dt / count));
    const double r = p.number("Traps") / 100;
    const float tauBase = float(.028 + r * 1.2), tauMul[3] = {1.18f, .82f, 1.04f};
    Read v{count, float(dt), float(dt * 30), float(std::pow(2.0, p.number("Tube EV") / 10)),
           float(.04 + .47 * r), float((.78 + .015 * p.number("Beam")) * dt * 30),
           float(std::exp(-dt / 3.5)), float(std::exp(-dt / .85)), float(p.number("Fatigue")), {}};
    for (int c = 0; c < 3; ++c) v.rate[c] = 1 - std::exp(-v.fdt / (tauBase * tauMul[c]));
    return v;
}

std::pair<int, int> targetSize(int w, int h) {
    // Constant target sampling density at different video export sizes.
    const double scale = std::min(1.0, 960.0 / std::max(w, h));
    return {std::max(1, int(std::nearbyint(w * scale))), std::max(1, int(std::nearbyint(h * scale)))};
}

#ifdef WITH_VULKAN
// The target is a packed prefix of each RGB buffer. Every pass reads the previous
// pass's width and writes the new one. Two complete resize axes preserve Pillow rounding.
bool queueTube(GpuFrame& g, const Read& read, std::vector<float>* state) {
    const int W = g.width(), H = g.height();
    if (W < 1 || H < 1 || size_t(W) * H > g.range() / 12 || (state && state->size() > g.range() / 4))
        return false;
    const auto [w, h] = targetSize(W, H);
    struct Push {
        int mode, w, h, srcW, stride, carry;
        Read read;
    };
    auto dispatch = [&](Push p, std::vector<float> table = {}, std::vector<float>* feedback = nullptr) {
        g.pass(tube_comp, sizeof(tube_comp), p, (p.w + 15) / 16, (p.h + 15) / 16,
               std::move(table), true, false, feedback);
    };
    auto resize = [&](int iw, int ih, int ow, int oh) {
        if (iw != ow) {
            auto table = pil::bilinearTable(iw, ow);
            const int stride = int(table.size() / ow);
            dispatch({0, ow, ih, iw, stride, 0, {}}, std::move(table));
        }
        if (ih != oh) {
            auto table = pil::bilinearTable(ih, oh);
            const int stride = int(table.size() / oh);
            dispatch({1, ow, oh, ow, stride, 0, {}}, std::move(table));
        }
    };
    resize(W, H, w, h);
    dispatch({2, w, h, w, 0, state != nullptr, read}, {}, state);
    dispatch({3, w, h, w, 0, 0, {}});
    resize(w, h, W, H);
    return true;
}
#endif
}  // namespace

Image Tube::read(const Image& in, const Settings& p, double dt, Backend backend) {
    const int W = in.width, H = in.height;
    if (W <= 0 || H <= 0) return in;
    const auto [w, h] = targetSize(W, H);
    const size_t n = size_t(w) * h;
    if (w != width || h != height) {
        state.assign(n * 7, 0);
        width = w;
        height = h;
    }
    const Read read = parameters(p, dt);
#ifdef WITH_VULKAN
    if (backend == Backend::Vulkan) try {
        Image out;
        GpuFrame frame(out, &in);
        if (queueTube(frame, read, &state)) {
            frame.finish();
            last = Backend::Vulkan;
            return out;
        }
    } catch (const std::exception&) {
        // finish() has not committed the new target. Retry this sample exactly once on the CPU.
    }
#endif
    last = Backend::Cpu;
    const auto& [count, fdt, dt30, ev, capture, beam, fatigueDecay, qDecay, fat, rate] = read;
    const float mdt = -fdt, fatMul[3] = {.06f, .63f, .015f};
    float* q = state.data();
    float* trap = q + n * 3;
    float* fatigue = trap + n * 3;
    Plane src = pil::fromImage(in);
    const bool rescale = w != W || h != H;
    if (rescale) src = pil::resize(src, w, h, pil::Bilinear);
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
    return pil::toImage(rescale ? pil::resize(out, W, H, pil::Bilinear) : out);
}

// A single still has a fresh target. No history upload or readback is needed.
bool TubeStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo&) const {
    if (s.integer("Renderer") != 2) return true;
#ifdef WITH_VULKAN
    return queueTube(g, parameters(s, 1. / 30), nullptr);
#else
    return false;
#endif
}

Image TubeStage::apply(Image in, const Settings& s, const FrameInfo&) const {
    if (s.integer("Renderer") != 2) return in;
    return Tube().read(in, s);
}
