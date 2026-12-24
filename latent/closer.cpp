#include "closer.h"
#include "exposure.h"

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

}  // namespace latent
