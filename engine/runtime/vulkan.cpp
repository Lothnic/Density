// The few Vulkan calls that need a word between the engine and a PC driver.
#include "host.h"
#include <chrono>
#include <map>
#include <vector>

// DENSITY_ENGINE_PROFILE=1 prints where the time on the card goes.
static const bool profile = getenv("DENSITY_ENGINE_PROFILE") != nullptr;
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static struct Stats { double first = 0, waited = 0, last = 0; int submits = 0, waits = 0; ~Stats() { if (profile && submits) fprintf(stderr, "card: %d batches, %.2f s from first to last, %.2f s waiting for it\n", submits, last - first, waited); } } stats;

// The engine takes the first device with a compute queue: put a real graphics card first.
VkResult my_vkEnumeratePhysicalDevices(VkInstance i, uint32_t *n, VkPhysicalDevice *d) {
    uint32_t all = 0; vkEnumeratePhysicalDevices(i, &all, nullptr); std::vector<VkPhysicalDevice> v(all), o; vkEnumeratePhysicalDevices(i, &all, v.data());
    for (auto want : {VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU}) for (auto p : v) { VkPhysicalDeviceProperties q; vkGetPhysicalDeviceProperties(p, &q); if (q.deviceType == want) o.push_back(p); }
    if (!d) { *n = o.size(); return VK_SUCCESS; }
    uint32_t k = *n < o.size() ? *n : o.size(); for (uint32_t j = 0; j < k; j++) d[j] = o[j];
    VkResult r = k < o.size() ? VK_INCOMPLETE : VK_SUCCESS; *n = k; return r;
}
// The engine takes the first memory that is visible and coherent for the light it uploads. On a phone that is the card's
// own memory; on a PC the first such type is the far side of the bus, so types on the card are listed before it.
static u32 real[VK_MAX_MEMORY_TYPES], types = 0;
void my_vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice p, VkPhysicalDeviceMemoryProperties *m) {
    VkPhysicalDeviceMemoryProperties t; vkGetPhysicalDeviceMemoryProperties(p, &t); *m = t; types = t.memoryTypeCount; u32 n = 0;
    const u32 both = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT; static const bool plain = getenv("DENSITY_ENGINE_PLAIN_MEMORY") != nullptr;
    auto near = [&](u32 k) { return !plain && (t.memoryTypes[k].propertyFlags & both) == both && t.memoryHeaps[t.memoryTypes[k].heapIndex].size > 1ull << 30; };
    for (u32 k = 0; k < types; k++) if (!near(k) && !(t.memoryTypes[k].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) real[n++] = k;
    for (u32 k = 0; k < types; k++) if (near(k)) real[n++] = k;
    for (u32 k = 0; k < types; k++) if (!near(k) && (t.memoryTypes[k].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) real[n++] = k;
    for (u32 k = 0; k < types; k++) m->memoryTypes[k] = t.memoryTypes[real[k]];
    static bool said; if (profile && !said) { said = true; for (uint32_t k = 0; k < m->memoryTypeCount; k++) { u32 f = m->memoryTypes[k].propertyFlags, h = m->memoryTypes[k].heapIndex; fprintf(stderr, "card: type %u:%s%s%s%s heap %u of %.0f MB\n", k, f & 1 ? " device" : "", f & 2 ? " visible" : "", f & 4 ? " coherent" : "", f & 8 ? " cached" : "", h, m->memoryHeaps[h].size / 1048576.); } }
}
VkResult my_vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo *i, const VkAllocationCallbacks *a, VkDeviceMemory *m) {
    VkMemoryAllocateInfo j = *i; j.memoryTypeIndex = real[i->memoryTypeIndex];
    if (profile) fprintf(stderr, "card: %.1f MB of memory type %u\n", i->allocationSize / 1048576., i->memoryTypeIndex);
    return vkAllocateMemory(d, &j, a, m);
}
VkResult my_vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) { if (profile) { if (!stats.submits++) stats.first = now(); } return vkQueueSubmit(q, n, s, f); }
VkResult my_vkWaitForFences(VkDevice d, uint32_t n, const VkFence *f, VkBool32 a, uint64_t t) {
    if (!profile) return vkWaitForFences(d, n, f, a, t);
    double t0 = now(); VkResult r = vkWaitForFences(d, n, f, a, t); stats.last = now(); stats.waited += stats.last - t0; stats.waits++; return r;
}
VkResult my_vkCreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo *i, const VkAllocationCallbacks *a, VkShaderModule *m) { return vkCreateShaderModule(d, i, a, m); }
VkResult my_vkCreateComputePipelines(VkDevice d, VkPipelineCache k, uint32_t n, const VkComputePipelineCreateInfo *i, const VkAllocationCallbacks *a, VkPipeline *p) { return vkCreateComputePipelines(d, k, n, i, a, p); }
VkResult my_vkCreateInstance(const VkInstanceCreateInfo *i, const VkAllocationCallbacks *a, VkInstance *o) { return vkCreateInstance(i, a, o); }
VkResult my_vkCreateDevice(VkPhysicalDevice p, const VkDeviceCreateInfo *i, const VkAllocationCallbacks *a, VkDevice *d) {
    VkPhysicalDeviceMemoryProperties m; my_vkGetPhysicalDeviceMemoryProperties(p, &m);         // sets the order of the memory types
    if (profile) { fprintf(stderr, "card: extensions asked for:"); for (u32 k = 0; k < i->enabledExtensionCount; k++) fprintf(stderr, " %s", i->ppEnabledExtensionNames[k]); fprintf(stderr, "\n"); }
    return vkCreateDevice(p, i, a, d);
}
VkResult my_vkCreateBuffer(VkDevice d, const VkBufferCreateInfo *i, const VkAllocationCallbacks *a, VkBuffer *b) { if (profile) fprintf(stderr, "card: buffer of %.1f MB, use %#x\n", i->size / 1048576., i->usage); return vkCreateBuffer(d, i, a, b); }
void my_vkGetBufferMemoryRequirements(VkDevice d, VkBuffer b, VkMemoryRequirements *r) {
    vkGetBufferMemoryRequirements(d, b, r); u32 all = r->memoryTypeBits; r->memoryTypeBits = 0;
    for (u32 k = 0; k < types; k++) if (all >> real[k] & 1) r->memoryTypeBits |= 1u << k;
}
void w_vkCmdPipelineBarrier(Ctx *c) {
    u64 *x = c->x, s = x[31];
    vkCmdPipelineBarrier((VkCommandBuffer)x[0], (VkPipelineStageFlags)x[1], (VkPipelineStageFlags)x[2], (VkDependencyFlags)x[3], (uint32_t)x[4], P(const VkMemoryBarrier, x[5]), (uint32_t)x[6], P(const VkBufferMemoryBarrier, x[7]),
                         LD(u32, s), P(const VkImageMemoryBarrier, LD(u64, s + 8)));
}
