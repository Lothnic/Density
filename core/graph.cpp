#include "graph.h"
#include <algorithm>
#include <iterator>
#include "colour.h"
#include "gpu.h"
#include "tone.h"
#include "optics.h"
#include "grain.h"
#include "frames.h"
#include "film/gold.h"
#include "print.h"

// One ordered list mirroring 1.0 engine.render. Lines marked "todo" are not ported yet:
// a lane replaces its line with list.push_back(...) in place, keeping the order.
Graph::Graph(Backend backend) : backend(backend) {
    // filmlab.effective and the identity for a default grade: run() below
    // rawdev.apply: run() below, from Image::redevelop
    // colour.to_working. 1.0 calls it inside tube.Target.read too, so it sits ahead of the tube.
    list.push_back(std::make_unique<InputSpaceStage>());
    list.push_back(std::make_unique<TubeStage>());  // tube (Renderer 2): run() returns its output
    list.push_back(std::make_unique<ToneStage>());  // exposure .. analogize, contrast, fade, curves.apply, hsl.apply
    list.push_back(std::make_unique<OpticsStage>());  // vintage lens, lab.diffuse, straylight, bloom (+ Python halation), vignette, acutance
    list.push_back(std::make_unique<AgeStage>());  // lab.age: expired stock response
    list.push_back(std::make_unique<GoldStage>());  // gold_physics.render (Renderer 1)
    list.push_back(std::make_unique<FilmStage>(backend));  // filmcore.process: halation, physical grain, stock cube
    // stocks.apply (Pillow 8-bit cube) only ran when the native core was off; 2.0 always has it, so
    // FilmStage applies the stock table (lut.h stockTable). Callers resolve "Stock" with withStock first.
    list.push_back(std::make_unique<DamageStage>());  // lab.damage
    list.push_back(std::make_unique<PrintStage>());   // lab.finish: prints and viewing modes
    list.push_back(std::make_unique<GrainStage>());  // Python classic grain (non-physical)
    list.push_back(std::make_unique<SaturationStage>());
    list.push_back(std::make_unique<DustStage>());
    list.push_back(std::make_unique<ScratchStage>());
    list.push_back(std::make_unique<WeaveStage>());  // weave, jitter, breathing
    list.push_back(std::make_unique<FrameStage>());  // frames.apply
}

Image Graph::run(const Image& in, const Settings& grade, const FrameInfo& f) const {
    Image out;
    render(&in, nullptr, grade, f, &out, nullptr);
    return out;
}
Image Graph::run(const Rgb8& in, const Settings& grade, const FrameInfo& f) const {
    Image out;
    render(nullptr, &in, grade, f, &out, nullptr);
    return out;
}
Rgb8 Graph::run8(const Rgb8& in, const Settings& grade, const FrameInfo& f) const {
    Rgb8 out;
    render(nullptr, &in, grade, f, nullptr, &out);
    return out;
}

void Graph::render(const Image* in, const Rgb8* bytes, const Settings& grade, const FrameInfo& f, Image* out, Rgb8* out8) const {
    const Settings s = grade.effective();
    if (s.isDefault()) {  // 1.0: if p==defaults: return im.copy()
        if (out8) *out8 = bytes ? *bytes : toRgb8(*in);
        else *out = in ? *in : toImage(*bytes);
        return;
    }
    static const char* const raw[] = {"RAW exposure", "RAW temp", "RAW tint"};  // rawdev.KEYS
    Image developed;
    const auto& redevelop = in ? in->redevelop : bytes->redevelop;
    if (redevelop && std::any_of(std::begin(raw), std::end(raw), [&](const char* k) { return s.number(k) != 0; })) {
        developed = in ? redevelop(in->width, in->height, s) : redevelop(bytes->width, bytes->height, s);
        in = &developed, bytes = nullptr;
    }
    // Vulkan (docs/gpu.md): consecutive GPU stages queue on one device-resident frame; the frame is
    // downloaded before the next CPU stage and at the end. No device, or any failure on the device
    // (storage range, memory, device lost): the whole graph runs again with apply().
    if (backend == Backend::Vulkan) try {
        Image y;
        GpuFrame gpu(y, in, bytes);  // uploads the source at the first finish(), then works on y in place
        pass(y, s, f, &gpu, out8);
        if (out) *out = std::move(y);
        return;
    } catch (const std::exception&) {
    }
    Image y = in ? *in : toImage(*bytes);
    pass(y, s, f, nullptr, nullptr);
    if (out8) *out8 = toRgb8(y);
    else *out = std::move(y);
}

void Graph::pass(Image& x, const Settings& s, const FrameInfo& f, GpuFrame* gpu, Rgb8* out8) const {
    for (const auto& stage : list) {
        if (!gpu || !stage->gpu(*gpu, s, f)) {
            if (gpu) gpu->finish();
            x = stage->apply(std::move(x), s, f);
        }
        if (stage->name() == "tube" && s.integer("Renderer") == 2) break;  // 1.0 returns the tube read
    }
    if (gpu) gpu->finish(out8);
}
