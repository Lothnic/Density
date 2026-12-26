// Spreads the light on the graphics card: the scene goes over the bus once, all steps of a LightPlan happen there, and the light stays
// there for the crystals. Every value is the one that carryOut() with the same card's Convolver gives.
#pragma once
#include "light.h"
#include <memory>
#include <vulkan/vulkan.h>

namespace film {
class CardLight {
public:
    // What the card already has. `sets` and `layout`: four storage buffers and at least 64 bytes of push constants.
    struct Place {
        VkInstance instance; VkPhysicalDevice physical; VkDevice device; VkQueue queue; uint32_t family; bool budget;       // budget: the instance can be asked for free memory
        VkDescriptorSetLayout sets; VkPipelineLayout layout; VkPipeline convolve;
    };
    // Throws Error if this card can't do it: too little memory, or it rounds in another way than the processor. Then `blocks` is left.
    CardLight(const Place &, const LightPlan &, int w, int h);
    ~CardLight();

    // The scene's last row becomes row 0, as in a camera. `pulse` is called every few hundredths of a second; what it throws passes through.
    // If `blue` is there, it hears the finished light's blue: first row, rows, values.
    using Blue = std::function<void(int, int, const float *)>;
    void spread(const Field &scene, const LightPlan &, const std::function<void()> &pulse, const Blue &blue = {});
    VkBuffer light() const;                                 // four floats a pixel, row 0 first
    Field read();                                           // for tests
    bool stuck() const;                                     // the card did not answer; nothing on it may be touched any more
    struct Machine;
private:
    std::unique_ptr<Machine> machine;
};
}
