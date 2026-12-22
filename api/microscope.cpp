// Microscope (api/microscope.h): crystal engine region renders plus 1.0 inspector.py's grain compare.
#include "microscope.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include "film.h"
#include "graph.h"
#include "resample.h"

CrystalSettings crystalSettings(const Settings& g) {
    CrystalSettings s;
    s.ev = g.number("Exposure") / 10;  // ponytail: no flicker; the microscope looks at one still exposure
    s.kelvin = 100 * g.number("Illuminant");
    s.time = g.number("Dev time");
    s.temp = g.number("Dev temp");
    s.push = g.number("Push pull");
    s.halo = g.number("Halation") / 100 * (1 - g.number("AH backing") / 100);
    const int gauge = g.integer("Gauge");
    if (gauge < 0 || gauge >= int(std::size(gates))) throw std::invalid_argument("Gauge out of range");
    s.gate = gates[gauge];
    return s;
}

const CrystalStock& crystalStockFor(const Settings& grade) {
    static const CrystalStock colour = colourStock(), mono = monoStock();
    return grade.flag("profile.is_bw", false) ? mono : colour;
}

namespace {

// Region plus margin from a full frame, edge pixels repeated outside it.
Image crop(const Image& full, int x0, int y0, int w, int h) {
    Image out(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int sx = std::clamp(x0 + x, 0, full.width - 1), sy = std::clamp(y0 + y, 0, full.height - 1);
            std::copy_n(&full.data[(size_t(sy) * full.width + sx) * 3], 3, &out.data[(size_t(y) * w + x) * 3]);
        }
    return out;
}

// Nearest-neighbour zoom of the margin-free region, as 1.0's Pane (Qt.FastTransformation).
Image zoom(const Image& in, int margin, int w, int h, int scale) {
    Image out(w * scale, h * scale);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x)
            std::copy_n(&in.data[(size_t(margin + y / scale) * in.width + margin + x / scale) * 3], 3,
                        &out.data[(size_t(y) * out.width + x) * 3]);
    return out;
}

float level(float v) { return std::round(std::clamp(v, 0.f, 1.f) * 255); }  // 1.0 to_image

}  // namespace

MicroscopeResult inspect(const MicroscopeRequest& r) {
    const CrystalStock& stock = crystalStockFor(r.grade);
    const CrystalSettings cs = crystalSettings(r.grade);
    const uint32_t seed = r.seed + uint32_t(r.grade.integer("Seed"));
    CrystalRegion region = r.region;
    // A full frame is cropped here with the margin the engine needs; a pre-cropped input brings its own.
    Image cropped;
    if (!r.linear) throw std::invalid_argument("The microscope needs an image");
    const Image* source = r.linear.get();
    if (r.linear->width == r.fullWidth && r.linear->height == r.fullHeight) {
        region.margin = std::max(region.margin, crystalMargin(stock, cs, r.fullWidth, r.fullHeight));
        cropped = crop(*r.linear, region.x - region.margin, region.y - region.margin, region.width + 2 * region.margin,
                     region.height + 2 * region.margin);
        source = &cropped;
    }
    const Image& input = *source;
    const int ow = region.width * region.scale, oh = region.height * region.scale;
    MicroscopeResult out;
    out.device = "CPU";

    if (r.mode == MicroscopeMode::Compare || r.mode == MicroscopeMode::Difference) {
        // 1.0 PairRender: the grade with Physical on, Grain 0 and the grade's Grain, on the source image.
        Image srgb = input;
        for (float& v : srgb.data) v = display(v);
        FrameInfo f;
        f.frame = r.frame;
        f.seed = r.seed;
        f.fullWidth = r.fullWidth;
        f.fullHeight = r.fullHeight;
        f.x = region.x - region.margin;
        f.y = region.y - region.margin;
        const Graph graph;
        const Settings with = r.grade.with("Physical", 1);
        const Image a = zoom(graph.run(srgb, with.with("Grain", 0), f), region.margin, region.width, region.height,
                             region.scale);
        const Image b = zoom(graph.run(srgb, with, f), region.margin, region.width, region.height, region.scale);
        if (r.mode == MicroscopeMode::Difference) {
            out.image = Image(ow, oh);
            for (size_t i = 0; i < a.data.size(); ++i)  // 128 + 8 x delta in 8-bit levels, clipped
                out.image.data[i] = std::clamp(128 + 8 * (level(b.data[i]) - level(a.data[i])), 0.f, 255.f) / 255;
        } else {
            out.image = Image(2 * ow, oh);
            for (int y = 0; y < oh; ++y) {
                std::copy_n(&a.data[size_t(y) * ow * 3], ow * 3, &out.image.data[size_t(y) * 2 * ow * 3]);
                std::copy_n(&b.data[size_t(y) * ow * 3], ow * 3, &out.image.data[(size_t(y) * 2 * ow + ow) * 3]);
            }
        }
        return out;
    }

    if (r.mode == MicroscopeMode::Statistical) {
        out.image = renderStatistical(stock, cs, seed, r.frame, r.fullWidth, r.fullHeight, region, input);
        return out;
    }

    std::copy_n(r.box, 6, out.inspect.box);
    out.inspect.limit = r.limit;
    if (r.mode == MicroscopeMode::Crystals && r.box[3] <= r.box[0]) {
        const double px = cs.gate * 1000 / std::max(r.fullWidth, r.fullHeight);
        const float cx = float((region.x + region.width / 2.) * px), cy = float((region.y + region.height / 2.) * px);
        const float b[6] = {cx - 4, cy - 4, 0, cx + 4, cy + 4, stock.layers.back().top};
        std::copy_n(b, 6, out.inspect.box);
    }
    // Auto: try Vulkan, then the CPU, so the result names the device that ran.
    const Image photo = [&] {
        if (r.device != CrystalDevice::Cpu) try {
                Image x = renderRegion(stock, cs, seed, r.frame, r.fullWidth, r.fullHeight, region, input,
                                       &out.inspect, CrystalDevice::Vulkan);
                out.device = vulkanDevice();
                return x;
            } catch (const std::exception&) {
                if (r.device == CrystalDevice::Vulkan) throw;
            }
        return renderRegion(stock, cs, seed, r.frame, r.fullWidth, r.fullHeight, region, input, &out.inspect,
                            CrystalDevice::Cpu);
    }();
    if ((r.mode == MicroscopeMode::Density || r.mode == MicroscopeMode::Developed) &&
        (r.layer < 0 || r.layer >= int(stock.layers.size())))
        throw std::invalid_argument("Layer out of range");
    const size_t n = size_t(ow) * oh;
    if (r.mode == MicroscopeMode::Density) {
        // Grey: density over the layer's maximum (fully developed) density.
        out.image = Image(ow, oh);
        const float* d = &out.inspect.density[r.layer * n];
        const float dmax = stock.layers[r.layer].dmax;
        for (size_t i = 0; i < n; ++i) std::fill_n(&out.image.data[i * 3], 3, std::clamp(d[i] / dmax, 0.f, 1.f));
    } else if (r.mode == MicroscopeMode::Developed) {
        out.image = Image(ow, oh);
        for (size_t i = 0; i < n; ++i) std::fill_n(&out.image.data[i * 3], 3, float(out.inspect.developed[i] >> r.layer & 1));
    } else {
        out.image = photo;
    }
    return out;
}
