#include "closer.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include "exposure.h"
#include "film/crystal.h"

namespace latent {

Image closer(const Image& linear, const Shot& shot, double x, double y, double pitch, int width, int height, bool cpu,
             const gold::Veil* glow, const std::function<void()>& between) {
    gold::RenderOptions o = exposure(shot, true);
    o.device = cpu ? CrystalDevice::Cpu : CrystalDevice::Vulkan;
    return gold::closer(linear, o, x, y, pitch, width, height, glow, between);
}

std::shared_ptr<const gold::Veil> glowOf(const Image& linear, const Shot& shot) {
    if (!(stock(shot.recipe.film).glow.thickness > 0)) return nullptr;
    return std::make_shared<const gold::Veil>(gold::closerVeil(linear, exposure(shot, true)));
}

std::vector<Grain> grains(const Image& linear, const Shot& shot, double x, double y, double width, double height, double slice, const gold::Veil* glow) {
    if (!(x >= 0 && x <= 1 && y >= 0 && y <= 1 && width > 0 && height > 0 && slice > 0 && slice <= 3) || !std::isfinite(width * height))
        throw std::invalid_argument("Invalid view of the crystals");
    const gold::RenderOptions o = exposure(shot, true);
    const double pitch = o.gate * 1000 / std::max(linear.width, linear.height), cx = x * linear.width * pitch, cy = y * linear.height * pitch;
    const double narrow = std::min(1., std::sqrt(30000 / (width * height * slice)));
    const auto bits = [](float v) { return uint64_t(std::bit_cast<uint32_t>(v)); };
    std::vector<Grain> out;
    for (const Crystal& c : gold::crystals(linear, o, cx, cy, width * narrow, height * narrow, slice, glow)) {
        const uint64_t own = gold::key(gold::key(bits(c.x), bits(c.y)), bits(c.z));
        out.push_back({float(c.x - cx + width / 2), float(c.y - cy + height / 2), 1 - c.z / colourDepth, c.diameter, c.thickness, float(6.283185307 * gold::uniform(own, 0)),
                       float(gold::uniform(own, 1)), c.layer, bool(c.tabular), bool(c.latent), true, bool(c.developed)});
    }
    std::sort(out.begin(), out.end(), [](const Grain& a, const Grain& b) { return a.depth > b.depth; });
    return out;
}

}  // namespace latent
