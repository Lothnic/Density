#include "vulkan.h"
#include "developed.h"
#include "light_card.h"
#include "stage.h"
#include "convolve.spv.h"
#include "crystals.spv.h"
#include "crystals_fast.spv.h"
#include "crystals_shared.spv.h"
#include "scan.spv.h"
#include "scan_cached.spv.h"
#include "statistics.spv.h"
#include "transmit.spv.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <vulkan/vulkan.h>

namespace film {
namespace {
// What the shaders read. tile.glsl and crystals.glsl name the same fields.
struct Pair { int x, y; };
struct TileRecord { Pair pixel, pixels, sampleAt, samples, cell, cells, picture, windowAt; int windowWidth; float pitch; int silver, resultWidth, resultAt, reversal; };
struct CoatingRecord { float radius, thickness, sizeSpread, emptyCell, gain, mass, fog, cloud; uint32_t channel; float speedSpread; uint32_t key[2]; };
struct BlockRecord { int from[2], width, height, stride, start, resultStride, taps; };
struct StatisticsRecord { Pair pixel, pixels, picture, windowAt; float points[4]; int windowWidth, records; uint32_t seed; float rim, thinned; };
static_assert(sizeof(TileRecord) == 88 && sizeof(CoatingRecord) == 48 && sizeof(Tap) == 64 && sizeof(Rgb) == 16 && sizeof(StatisticsRecord) == 68);

constexpr int border = 17, blockWidth = 1024, blockHeight = 32, mostTaps = (2 * border + 1) * (2 * border + 1), mostSamples = 800;
constexpr VkDeviceSize lightBytes = 98304 * sizeof(Rgb), tableBytes = mostTaps * sizeof(Tap), densityBytes = mostSamples * mostSamples * 3 * 4,
                       resultBytes = Card::together * Card::side * Card::side * sizeof(Rgb);
static_assert((blockWidth + 2 * border) * (blockHeight + 2 * border) * sizeof(Rgb) <= lightBytes && blockWidth * blockHeight * sizeof(Rgb) <= resultBytes);

const bool profiling = getenv("DENSITY_ENGINE_PROFILE") != nullptr;
double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void check(VkResult r, const char *what) { if (r != VK_SUCCESS) throw Error(std::string(what) + " (" + std::to_string(r) + ")"); }
template <size_t N> std::span<const uint32_t> code(const uint32_t (&words)[N]) { return words; }

uint64_t mixed(uint64_t v) { v = (v ^ v >> 30) * 0xbf58476d1ce4e5b9; v = (v ^ v >> 27) * 0x94d049bb133111eb; return v ^ v >> 31; }

// Largest distance from a crystal's centre to the end of its cloud.
float reach(const Profile &film) {
    float most = 0;
    for (const auto &l : film.layers) {
        const float r = l.radius * std::exp(std::fma(std::abs(l.sizeSpread), 2.5f, l.sizeSpread * (l.sizeSpread * -.5f)));
        most = std::max(most, std::sqrt(std::fma(l.cloud, l.cloud, r * (r * 1.21f))) * 3.75f);
    }
    return most;
}
int down(float x) { return (int)std::floor(x); }
int up(float x) { return (int)std::ceil(x); }
}

Card::Stages Card::quick() { return {code(convolve_spv), code(crystals_shared_spv), code(transmit_spv), code(scan_cached_spv)}; }
Card::Stages Card::fast() { Stages s = quick(); s.crystals = code(crystals_fast_spv); s.fast = true; return s; }
Card::Stages Card::plain() { return {code(convolve_spv), code(crystals_spv), {}, code(scan_spv)}; }
Card::Stages Card::statistical() { return {code(convolve_spv), {}, {}, code(statistics_spv)}; }

struct Card::Machine {
    struct Buffer { VkBuffer buffer = {}; VkDeviceMemory memory = {}; void *at = nullptr; };
    struct Slot { Buffer light, table, result; VkDescriptorSet set = {}; VkCommandBuffer commands = {}; VkFence done = {}; int w = 0, h = 0; bool busy = false; VkBuffer reads = {}; };

    std::string name; Stages stages; bool openDensity, hung = false;
    VkInstance instance = {}; VkPhysicalDevice physical = {}; VkDevice device = {}; VkQueue queue = {}; uint32_t family = 0; bool budget = false;
    VkPhysicalDeviceMemoryProperties memory = {};
    VkDescriptorSetLayout setLayout = {}; VkPipelineLayout layout = {}; VkDescriptorPool sets = {}; VkCommandPool pool = {};
    VkPipeline convolve = {}, crystals = {}, transmit = {}, scan = {};
    Buffer density, opened; std::array<Slot, ahead> slots; int first = 0, count = 0;        // slots on their way: `count` from `first` on
    double started = 0, ended = 0, waited = 0; int sent = 0; std::unique_ptr<CardLight> whole;       // the light of the whole picture, if it lies here

    Machine(const Stages &s, bool open) : stages(s), openDensity(open) {}
    ~Machine() {
        if (profiling && sent) fprintf(stderr, "card: %d batches, %.2f s from first to last, %.2f s waiting for it\n", sent, ended - started, waited), Stage::say("- wait for the card", waited);
        if (whole && whole->stuck()) hung = true;
        if (hung) { (void)whole.release(); return; }                                // taking a stuck card apart would wait forever
        if (device) {
            vkDeviceWaitIdle(device); whole.reset();                                // not before: the last batches may still read the light
            auto drop = [&](Buffer &b) { vkDestroyBuffer(device, b.buffer, nullptr); vkFreeMemory(device, b.memory, nullptr); };
            for (auto &s : slots) { drop(s.light); drop(s.table); drop(s.result); vkDestroyFence(device, s.done, nullptr); }
            drop(density); drop(opened); for (auto p : {convolve, crystals, transmit, scan}) vkDestroyPipeline(device, p, nullptr);
            vkDestroyCommandPool(device, pool, nullptr); vkDestroyDescriptorPool(device, sets, nullptr); vkDestroyPipelineLayout(device, layout, nullptr);
            vkDestroyDescriptorSetLayout(device, setLayout, nullptr); vkDestroyDevice(device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    bool find() {                                                                   // a card of its own before one inside the processor
        const VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "Density", 1, nullptr, 0, VK_API_VERSION_1_0};
        VkInstanceCreateInfo make{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; make.pApplicationInfo = &app;
        const char *more[] = {VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME}; uint32_t e = 0; vkEnumerateInstanceExtensionProperties(nullptr, &e, nullptr); std::vector<VkExtensionProperties> has(e); vkEnumerateInstanceExtensionProperties(nullptr, &e, has.data());
        for (const auto &x : has) if (!strcmp(x.extensionName, more[0])) budget = true, make.enabledExtensionCount = 1, make.ppEnabledExtensionNames = more;      // to ask for free memory
        check(vkCreateInstance(&make, nullptr, &instance), "Vulkan");
        uint32_t n = 0; check(vkEnumeratePhysicalDevices(instance, &n, nullptr), "graphics cards"); std::vector<VkPhysicalDevice> all(n); vkEnumeratePhysicalDevices(instance, &n, all.data());
        for (auto kind : {VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU}) for (auto d : all) {
            VkPhysicalDeviceProperties about; vkGetPhysicalDeviceProperties(d, &about); if (about.deviceType != kind) continue;
            uint32_t k = 0; vkGetPhysicalDeviceQueueFamilyProperties(d, &k, nullptr); std::vector<VkQueueFamilyProperties> families(k); vkGetPhysicalDeviceQueueFamilyProperties(d, &k, families.data());
            for (family = 0; family < k; family++) if (families[family].queueFlags & VK_QUEUE_COMPUTE_BIT) { physical = d; name = std::string("Vulkan · ") + about.deviceName; return true; }
        }
        return false;
    }

    // The first choice of memory that the card has. Light goes over the bus once, so it lies on the card if the processor can
    // write all of it there; results are read back, which only cached memory makes quick.
    Buffer buffer(VkDeviceSize size, std::initializer_list<VkMemoryPropertyFlags> choices) {
        Buffer b; VkBufferCreateInfo make{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; make.size = size; make.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(vkCreateBuffer(device, &make, nullptr, &b.buffer), "buffer");
        try {
            VkMemoryRequirements need; vkGetBufferMemoryRequirements(device, b.buffer, &need); constexpr VkMemoryPropertyFlags near = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
            for (auto want : choices) for (uint32_t k = 0; k < memory.memoryTypeCount; k++) {
                const auto &type = memory.memoryTypes[k]; if (!(need.memoryTypeBits >> k & 1) || (type.propertyFlags & want) != want) continue;
                if ((want & near) == near && memory.memoryHeaps[type.heapIndex].size <= 1u << 30) continue;       // the small window older PCs have is busy
                const VkMemoryAllocateInfo take{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size, k}; check(vkAllocateMemory(device, &take, nullptr, &b.memory), "memory");
                check(vkBindBufferMemory(device, b.buffer, b.memory, 0), "memory"); if (want & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) check(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.at), "memory");
                if (profiling) fprintf(stderr, "card: %.1f MB of memory type %u, flags %#x\n", (double)size / 1048576, k, type.propertyFlags);
                return b;
            }
            throw Error("unsupported memory type");
        } catch (...) { vkDestroyBuffer(device, b.buffer, nullptr); vkFreeMemory(device, b.memory, nullptr); throw; }
    }
    VkPipeline pipeline(std::span<const uint32_t> words) {
        VkShaderModuleCreateInfo text{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; text.codeSize = words.size_bytes(); text.pCode = words.data(); VkShaderModule module; check(vkCreateShaderModule(device, &text, nullptr, &module), "shader");
        VkComputePipelineCreateInfo make{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; make.layout = layout; make.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
        VkPipeline p = {}; const VkResult r = vkCreateComputePipelines(device, {}, 1, &make, nullptr, &p); vkDestroyShaderModule(device, module, nullptr); check(r, "shader"); return p;
    }

    void open() {
        const float priority = 1; const VkDeviceQueueCreateInfo one{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &priority};
        VkDeviceCreateInfo make{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; make.queueCreateInfoCount = 1; make.pQueueCreateInfos = &one; check(vkCreateDevice(physical, &make, nullptr, &device), "graphics card");
        vkGetDeviceQueue(device, family, 0, &queue); vkGetPhysicalDeviceMemoryProperties(physical, &memory);

        VkDescriptorSetLayoutBinding bindings[4]; for (uint32_t k = 0; k < 4; k++) bindings[k] = {k, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        const VkDescriptorSetLayoutCreateInfo four{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 4, bindings}; check(vkCreateDescriptorSetLayout(device, &four, nullptr, &setLayout), "layout");
        const VkPushConstantRange record{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(TileRecord)}; const VkPipelineLayoutCreateInfo whole{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &setLayout, 1, &record}; check(vkCreatePipelineLayout(device, &whole, nullptr, &layout), "layout");
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * ahead}; const VkDescriptorPoolCreateInfo room{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, ahead, 1, &size}; check(vkCreateDescriptorPool(device, &room, nullptr, &sets), "layout");
        const VkCommandPoolCreateInfo commands{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, family}; check(vkCreateCommandPool(device, &commands, nullptr, &pool), "commands");

        constexpr VkMemoryPropertyFlags near = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, seen = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, cached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        density = buffer(densityBytes, {near, 0}); if (openDensity) opened = buffer(densityBytes, {seen | cached, seen});
        for (auto &s : slots) {
            s.light = buffer(lightBytes, {near | seen, seen}); s.table = buffer(tableBytes, {near | seen, seen}); s.result = buffer(resultBytes, {seen | cached, seen});
            const VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, sets, 1, &setLayout}; check(vkAllocateDescriptorSets(device, &set, &s.set), "layout");
            const VkDescriptorBufferInfo parts[4] = {{s.light.buffer, 0, VK_WHOLE_SIZE}, {s.table.buffer, 0, VK_WHOLE_SIZE}, {density.buffer, 0, VK_WHOLE_SIZE}, {s.result.buffer, 0, VK_WHOLE_SIZE}};
            const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.set, 0, 0, 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, parts, nullptr}; vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            const VkCommandBufferAllocateInfo list{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; check(vkAllocateCommandBuffers(device, &list, &s.commands), "commands");
            const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; check(vkCreateFence(device, &fence, nullptr, &s.done), "fence");
        }
        convolve = pipeline(stages.convolve); if (!stages.crystals.empty()) crystals = pipeline(stages.crystals); scan = pipeline(stages.scan); if (!stages.transmit.empty()) transmit = pipeline(stages.transmit);
    }

    // --- one batch of work ---
    static void barrier(VkCommandBuffer c, VkPipelineStageFlags from, VkPipelineStageFlags to, VkAccessFlags write, VkAccessFlags use) {
        const VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, write, use}; vkCmdPipelineBarrier(c, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    }
    static constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT; static constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    static constexpr VkAccessFlags readWrite = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    void run(VkCommandBuffer c, VkPipeline p, uint32_t x, uint32_t y, uint32_t z) { vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p); vkCmdDispatch(c, x, y, z); }

    void read(Slot &s, VkBuffer from) {                                             // where the shaders find the light; the slot is free
        if (s.reads == from) return;
        const VkDescriptorBufferInfo light{from, 0, VK_WHOLE_SIZE}; const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.set, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &light, nullptr}; vkUpdateDescriptorSets(device, 1, &write, 0, nullptr); s.reads = from;
    }
    Slot &free() { if (count == ahead) throw Error("no free batch"); return slots[(first + count) % ahead]; }
    void begin(Slot &s) {
        const VkCommandBufferBeginInfo once{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr}; check(vkBeginCommandBuffer(s.commands, &once), "commands");
        vkCmdBindDescriptorSets(s.commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &s.set, 0, nullptr);
    }
    void submit(Slot &s) {
        barrier(s.commands, compute, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT); check(vkEndCommandBuffer(s.commands), "commands");
        check(vkResetFences(device, 1, &s.done), "fence"); VkSubmitInfo job{VK_STRUCTURE_TYPE_SUBMIT_INFO}; job.commandBufferCount = 1; job.pCommandBuffers = &s.commands;
        if (!sent++) started = now();
        check(vkQueueSubmit(queue, 1, &job, s.done), "submit"); s.busy = true; count++;
    }
    Slot &wait() {
        if (!count) throw Error("no batch underway");
        Slot &s = slots[first]; const double before = now(); const VkResult r = vkWaitForFences(device, 1, &s.done, VK_TRUE, 20'000'000'000ull); ended = now(); waited += ended - before;
        if (r == VK_TIMEOUT) { hung = true; throw Error("the graphics card does not answer"); }
        check(r, "compute"); s.busy = false; first = (first + 1) % ahead; count--; return s;
    }
    void forget() { while (count) wait(); }                                         // after an interruption
};

Card::Card(const Stages &stages, bool openDensity) {
    // NVIDIA's driver now and then refuses a card that another program is just leaving; a moment later it is there.
    for (int attempt = 0;; attempt++) try {
        machine = std::make_unique<Machine>(stages, openDensity); if (!machine->find()) break; machine->open(); return;
    } catch (const Error &) { if (attempt) throw; machine.reset(); std::this_thread::sleep_for(std::chrono::milliseconds(300)); }
    throw Error("no graphics card");
}
Card::~Card() = default;
const std::string &Card::name() const { return machine->name; }
int Card::underway() const { return machine->count; }
std::span<const uint32_t> Card::density() const { return {(const uint32_t *)machine->opened.at, machine->openDensity ? densityBytes / 4 : 0}; }

bool Card::convolve(const Field &in, std::span<const Tap> taps, Field &out) {
    Machine &m = *machine; if (taps.empty() || taps.size() > (size_t)mostTaps) return false;
    m.forget(); for (auto &s : m.slots) memcpy(s.table.at, taps.data(), taps.size_bytes());
    struct Place { int x, y, w, h; } place[ahead];
    auto store = [&] { const Place p = place[m.first]; const auto *from = (const Rgb *)m.wait().result.at; for (int y = 0; y < p.h; y++) memcpy(&out.px[(size_t)(p.y + y) * out.w + p.x], from + (size_t)y * p.w, p.w * sizeof(Rgb)); };
    for (int y = 0; y < in.h; y += blockHeight) {
        for (int x = 0; x < in.w; x += blockWidth) {
            if (m.count == ahead) store();
            auto &s = m.free(); const Place p{x, y, std::min(blockWidth, in.w - x), std::min(blockHeight, in.h - y)}; place[&s - m.slots.data()] = p;
            const int wide = p.w + 2 * border, from = std::max(0, x - border), to = std::min(in.w, x + p.w + border), left = from - (x - border), right = wide - left - (to - from); auto *light = (Rgb *)s.light.at;
            for (int r = y - border; r < y + p.h + border; r++, light += wide) {
                if (r < 0 || r >= in.h) { memset((void *)light, 0, wide * sizeof(Rgb)); continue; }
                memset((void *)light, 0, left * sizeof(Rgb)); memcpy(light + left, &in.px[(size_t)r * in.w + from], (to - from) * sizeof(Rgb)); memset((void *)(light + wide - right), 0, right * sizeof(Rgb));
            }
            m.read(s, s.light.buffer); m.begin(s); const BlockRecord record{{}, p.w, p.h, wide, border * wide + border, p.w, (int)taps.size()}; vkCmdPushConstants(s.commands, m.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof record, &record);
            m.run(s.commands, m.convolve, (p.w + groupWidth - 1) / groupWidth, (p.h + 7) / 8, 1); m.submit(s);
        }
        if (pulse) pulse();
    }
    while (m.count) store();
    return true;
}

bool Card::spread(const Field &scene, const LightPlan &plan, const std::function<void(int, int, const float *)> &blue) {
    Machine &m = *machine; m.forget(); m.whole.reset(); for (auto &s : m.slots) s.reads = {};
    const char *way = getenv("DENSITY_ENGINE_LIGHT"); if (way && !strcmp(way, "blocks")) return false;      // so the tests can reach the way in blocks
    try { m.whole = std::make_unique<CardLight>(CardLight::Place{m.instance, m.physical, m.device, m.queue, m.family, m.budget, m.setLayout, m.layout, m.convolve}, plan, scene.w, scene.h); }
    catch (const Error &e) { if (profiling) fprintf(stderr, "card: light in blocks, %s\n", e.what()); return false; }
    m.whole->spread(scene, plan, pulse, blue); return true;
}
Field Card::light() { return machine->whole->read(); }

void Card::send(const Field &light, const Profile &film, float pitch, uint32_t seed, const Batch &b) {
    Machine &m = *machine; const int tiles = (b.w + b.tile - 1) / b.tile;
    if (tiles > together || (size_t)b.w * b.h * sizeof(Rgb) > resultBytes || film.layers.size() * sizeof(CoatingRecord) > tableBytes) throw Error("scan window");
    auto &s = m.free(); std::array<TileRecord, together> records;
    const float margin = reach(film) + 4.5f; auto at = [&](int pixel) { return pitch * (float)pixel; };
    // Along one side: density has 5 um to spare around the pixels, the crystals looked at everything that reaches so far.
    struct Along { int sample, samples, cell, cells; };
    auto along = [&](int from, int to) { Along a; a.sample = down((at(from) - 5) * 2); a.samples = up((at(to) + 5) * 2) - a.sample + 1; a.cell = down((at(from) - margin) * .5f); a.cells = up((at(to) + margin) * .5f) - a.cell; return a; };
    const Along v = along(b.y, b.y + b.h);
    for (int k = 0; k < tiles; k++) {
        const int x = b.x + k * b.tile, w = std::min(b.tile, b.x + b.w - x); const Along h = along(x, x + w);
        if ((VkDeviceSize)h.samples * v.samples * (film.silver ? 1 : 3) * 4 > densityBytes) throw Error("density window");
        records[k] = {{x, b.y}, {w, b.h}, {h.sample, v.sample}, {h.samples, v.samples}, {h.cell, v.cell}, {h.cells, v.cells}, {light.w, light.h}, {}, 0, pitch, film.silver, b.w, x - b.x, film.reversal};
    }
    // The light all these crystals can see, with a pixel to spare for reading between pixels.
    auto start = [&](int cell) { return std::max((int)std::floor((float)(2 * cell) / pitch), 2) - 2; };
    auto end = [&](int cell, int size) { return std::min(up((float)(2 * cell) / pitch) + 2, size); };
    const bool lies = light.px.empty(); if (lies && !m.whole) throw Error("no light");
    const TileRecord &last = records[tiles - 1]; const Pair from = lies ? Pair{0, 0} : Pair{start(records[0].cell.x), start(v.cell)}, to{end(last.cell.x + last.cells.x, light.w), end(v.cell + v.cells, light.h)}; const int wide = lies ? light.w : to.x - from.x;
    m.read(s, lies ? m.whole->light() : s.light.buffer);
    if (!lies && (VkDeviceSize)wide * (to.y - from.y) * sizeof(Rgb) > lightBytes) throw Error("field too large");
    if (!lies) for (int y = from.y; y < to.y; y++) memcpy((Rgb *)s.light.at + (size_t)(y - from.y) * wide, &light.px[(size_t)y * light.w + from.x], wide * sizeof(Rgb));
    auto *coating = (CoatingRecord *)s.table.at;
    for (const auto &l : film.layers) {
        if (film.silver && l.channel) throw Error("invalid silver channel");
        const uint64_t key = mixed(seed | (uint64_t)l.salt << 32);
        *coating++ = {l.radius, l.thickness, l.sizeSpread, std::exp(l.perSquareUm * -4), l.gain, l.mass, l.fog, l.cloud, (uint32_t)l.channel, l.speedSpread, {(uint32_t)key, (uint32_t)(key >> 32)}};
    }

    if (m.stages.fast) {                               // behind the room for nine coatings, as crystals.glsl reads it
        static_assert(9 * sizeof(CoatingRecord) + sizeof(Developed) <= tableBytes); if (film.layers.size() > 9) throw Error("too many coatings");
        memcpy((CoatingRecord *)s.table.at + 9, &developed(film), sizeof(Developed));
    }

    m.begin(s); s.w = b.w; s.h = b.h; const auto c = s.commands;
    for (int k = 0; k < tiles; k++) {
        TileRecord &t = records[k]; t.windowAt = from; t.windowWidth = wide; const int samples = t.samples.x * t.samples.y;
        vkCmdPushConstants(c, m.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof t, &t);
        m.barrier(c, m.compute | m.transfer, m.transfer, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);        // the tile before, or the batch before
        vkCmdFillBuffer(c, m.density.buffer, 0, (VkDeviceSize)samples * (film.silver ? 1 : 3) * 4, 0);
        m.barrier(c, m.transfer, m.compute, VK_ACCESS_TRANSFER_WRITE_BIT, m.readWrite);
        m.run(c, m.crystals, (t.cells.x + 7) / 8, (t.cells.y + 7) / 8, (uint32_t)film.layers.size()); m.barrier(c, m.compute, m.compute, VK_ACCESS_SHADER_WRITE_BIT, m.readWrite);
        if (m.transmit) { m.run(c, m.transmit, (samples + 63) / 64, 1, 1); m.barrier(c, m.compute, m.compute, VK_ACCESS_SHADER_WRITE_BIT, m.readWrite); }
        m.run(c, m.scan, t.pixels.x, t.pixels.y, 1);
    }
    if (m.openDensity) {
        m.barrier(c, m.compute, m.transfer, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT); const VkBufferCopy whole{0, 0, densityBytes}; vkCmdCopyBuffer(c, m.density.buffer, m.opened.buffer, 1, &whole);
        m.barrier(c, m.transfer, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    }
    m.submit(s);
}

void Card::sendStatistics(const Field &light, const Profile &film, const Statistics &statistics, uint32_t seed, const Batch &b) {
    Machine &m = *machine; const bool lies = light.px.empty(); if (lies && !m.whole) throw Error("no light");
    const Pair from = lies ? Pair{0, 0} : Pair{std::max(b.x - 1, 0), std::max(b.y - 1, 0)}, to{std::min(b.x + b.w + 1, light.w), std::min(b.y + b.h + 1, light.h)}; const int wide = lies ? light.w : to.x - from.x;
    const size_t table = statistics.levelsOf.size() * sizeof(Statistics::Level);
    if ((size_t)b.w * b.h * sizeof(Rgb) > resultBytes || (!lies && (size_t)wide * (to.y - from.y) * sizeof(Rgb) > lightBytes) || table > tableBytes) throw Error("scan window");
    auto &s = m.free(); m.read(s, lies ? m.whole->light() : s.light.buffer); memcpy(s.table.at, statistics.levelsOf.data(), table);
    if (!lies) for (int y = from.y; y < to.y; y++) memcpy((Rgb *)s.light.at + (size_t)(y - from.y) * wide, &light.px[(size_t)y * light.w + from.x], wide * sizeof(Rgb));
    StatisticsRecord record{{b.x, b.y}, {b.w, b.h}, {light.w, light.h}, from, {}, wide, film.silver ? 1 : 3, seed, statistics.rim, statistics.thinned}; std::copy(statistics.points.begin(), statistics.points.end(), record.points);
    m.begin(s); s.w = b.w; s.h = b.h; vkCmdPushConstants(s.commands, m.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof record, &record);
    m.run(s.commands, m.scan, (b.w + 7) / 8, (b.h + 7) / 8, 1); m.submit(s);
}

std::span<const Rgb> Card::receive() {
    const auto &s = machine->wait(); return {(const Rgb *)s.result.at, (size_t)s.w * s.h};
}
}
