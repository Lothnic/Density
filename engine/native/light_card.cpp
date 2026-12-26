// The scene lies in `scene`, with darkness around it. Halving writes the sums of rows to `spare`, then the smaller copy over the scene, which
// nobody needs any more; the weighted sum of each copy goes behind it and waits there. In the end one step enlarges and adds them
// all. So everything takes 2.5 times the scene (960 MB for 24 MP), and once the light is finished only the light (384 MB).
//
// The rounding. Processor and card must give the same bits. Vulkan ("Precision and Operation of SPIR-V Instructions") promises less than that:
//  - `precise` (NoContraction) forbids to regroup or fuse; single sums and products are correctly rounded, but in a direction the
//    card may choose; fma() need only be as good as a * b + c; numbers below 1.2e-38 (denormals) may become 0.
// So a card is tried first: tryOut() lets it halve and enlarge a small picture and compares every bit with the processor. A card that
// fails keeps the old way. Denormals are left out there: whether 1e-38 or 0 falls on a crystal changes nothing.
// The weighted sum is not `precise` and never was the processor's: it is the same shader as in blocks.
#include "light_card.h"
#include "rows.h"
#include "enlarge.spv.h"
#include "halve.spv.h"
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <utility>

namespace film {
namespace {
constexpr int dark = 24;                                    // pixels of darkness around a picture: 17 for the taps, 22 for halving. What convolve.comp loads beyond is never used
constexpr VkDeviceSize pixel = sizeof(Rgb), stageBytes = 16 << 20, aligned = 256;      // no card asks for more than 256 (minStorageBufferOffsetAlignment)
constexpr uint32_t mostSteps = 64;                          // three for each copy
constexpr double goal = .008;                               // seconds of work in one submission
double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void check(VkResult r, const char *what) { if (r != VK_SUCCESS) throw Error(std::string(what) + " (" + std::to_string(r) + ")"); }
constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT; constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
constexpr VkMemoryPropertyFlags near = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, seen = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
struct Size { int w, h; VkDeviceSize pixels() const { return (VkDeviceSize)w * h; } Size framed() const { return {w + 2 * dark, h + 2 * dark}; } };
}

struct CardLight::Machine {
    struct Buffer { VkBuffer buffer = {}; VkDeviceMemory memory = {}; char *at = nullptr; VkDeviceSize size = 0; };
    struct Turn { VkCommandBuffer commands = {}; VkFence done = {}; Buffer stage; std::function<void()> then; double sent = 0, work = 0; bool busy = false; };

    const Place on; Size full{}; std::vector<Size> sizes; std::vector<VkDeviceSize> sumsAt;       // of all copies, their margins included; the first is the scene
    Buffer scene, spare, light, table; std::array<Turn, 2> turns; int next = 0; bool hung = false;
    VkPipeline halve = {}, enlarge = {}; VkCommandPool commands = {}; VkDescriptorPool places = {};
    std::vector<VkDeviceSize> tapsAt; VkDeviceSize mixesAt = 0; int enlarged = 0;        // in the table; the weights for halving come first
    double budget = 2e7, last = 0, longest = 0; int sent = 0; std::function<void()> pulse;       // budget: work for one submission, in taps times pixels

    explicit Machine(const Place &p) : on(p) {}
    ~Machine() {
        for (auto &t : turns) if (t.busy && !hung) hung = vkWaitForFences(on.device, 1, &t.done, VK_TRUE, 20'000'000'000ull) == VK_TIMEOUT;
        if (hung) return;
        for (auto &t : turns) { drop(t.stage); vkDestroyFence(on.device, t.done, nullptr); }
        for (auto *b : {&scene, &spare, &light, &table}) drop(*b);
        for (auto p : {halve, enlarge}) vkDestroyPipeline(on.device, p, nullptr);
        vkDestroyCommandPool(on.device, commands, nullptr); vkDestroyDescriptorPool(on.device, places, nullptr);
    }

    // --- memory ---
    void drop(Buffer &b) { vkDestroyBuffer(on.device, b.buffer, nullptr); vkFreeMemory(on.device, b.memory, nullptr); b = {}; }
    // What the card has left, as far as it says; else half of it all.
    VkDeviceSize unused() const {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT left{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT}; VkPhysicalDeviceMemoryProperties2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &left};
        const auto ask = on.budget ? (PFN_vkGetPhysicalDeviceMemoryProperties2KHR)vkGetInstanceProcAddr(on.instance, "vkGetPhysicalDeviceMemoryProperties2KHR") : nullptr; bool told = false;
        if (ask) {
            uint32_t n = 0; vkEnumerateDeviceExtensionProperties(on.physical, nullptr, &n, nullptr); std::vector<VkExtensionProperties> has(n); vkEnumerateDeviceExtensionProperties(on.physical, nullptr, &n, has.data());
            for (const auto &e : has) told |= !strcmp(e.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        }
        if (told) ask(on.physical, &all); else vkGetPhysicalDeviceMemoryProperties(on.physical, &all.memoryProperties);
        const auto &m = all.memoryProperties; VkDeviceSize most = 0;
        for (uint32_t h = 0; h < m.memoryHeapCount; h++) if (m.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            most = std::max(most, told ? left.heapBudget[h] - std::min(left.heapBudget[h], left.heapUsage[h]) : m.memoryHeaps[h].size / 2);
        return most;
    }
    Buffer buffer(VkDeviceSize size, std::initializer_list<VkMemoryPropertyFlags> choices) {
        Buffer b; b.size = size; bool refused = false; VkBufferCreateInfo make{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; make.size = size; make.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(vkCreateBuffer(on.device, &make, nullptr, &b.buffer), "buffer");
        try {
            VkMemoryRequirements need; vkGetBufferMemoryRequirements(on.device, b.buffer, &need); VkPhysicalDeviceMemoryProperties memory; vkGetPhysicalDeviceMemoryProperties(on.physical, &memory);
            for (auto want : choices) for (uint32_t k = 0; k < memory.memoryTypeCount; k++) {
                if (!(need.memoryTypeBits >> k & 1) || (memory.memoryTypes[k].propertyFlags & want) != want) continue;
                const VkMemoryAllocateInfo take{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size, k}; if (vkAllocateMemory(on.device, &take, nullptr, &b.memory) != VK_SUCCESS) { b.memory = {}; refused = true; continue; }
                check(vkBindBufferMemory(on.device, b.buffer, b.memory, 0), "memory"); if (want & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) check(vkMapMemory(on.device, b.memory, 0, VK_WHOLE_SIZE, 0, (void **)&b.at), "memory");
                return b;
            }
            throw Error(refused ? "too little memory on the card" : "unsupported memory type");
        } catch (...) { drop(b); throw; }
    }
    VkPipeline pipeline(std::span<const uint32_t> words) {
        VkShaderModuleCreateInfo text{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; text.codeSize = words.size_bytes(); text.pCode = words.data(); VkShaderModule module; check(vkCreateShaderModule(on.device, &text, nullptr, &module), "shader");
        VkComputePipelineCreateInfo make{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; make.layout = on.layout; make.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
        VkPipeline p = {}; const VkResult r = vkCreateComputePipelines(on.device, {}, 1, &make, nullptr, &p); vkDestroyShaderModule(on.device, module, nullptr); check(r, "shader"); return p;
    }

    void open() {
        const VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, on.family}; check(vkCreateCommandPool(on.device, &pool, nullptr, &commands), "commands");
        const VkDescriptorPoolSize four{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * mostSteps};
        const VkDescriptorPoolCreateInfo sets{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, mostSteps, 1, &four}; check(vkCreateDescriptorPool(on.device, &sets, nullptr, &places), "layout");
        for (auto &t : turns) {
            t.stage = buffer(stageBytes, {seen | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, seen});
            const VkCommandBufferAllocateInfo list{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, commands, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; check(vkAllocateCommandBuffers(on.device, &list, &t.commands), "commands");
            const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; check(vkCreateFence(on.device, &fence, nullptr, &t.done), "fence");
        }
        halve = pipeline(halve_spv); enlarge = pipeline(enlarge_spv);
    }
    // Room for a picture of this size, and the plan's numbers where the shaders find them.
    void fit(const LightPlan &plan, int w, int h) {
        full = {w, h}; if (plan.levels.size() > (mostSteps - 2) / 3 || full.framed().w * pixel > stageBytes) throw Error("picture too wide");
        sizes = {full}; sumsAt = {0}; tapsAt.clear(); VkDeviceSize copies = 0, sums = 0, across = 0;
        for (size_t i = 1, had = 0; i < plan.levels.size(); i++, had = margin) {
            const Size from = sizes.back(), to{half(from.w, had), half(from.h, had)}; sizes.push_back(to);
            copies = std::max(copies, to.framed().pixels()); across = std::max(across, (VkDeviceSize)to.w * from.framed().h);
        }
        copies = (copies * pixel + aligned - 1) / aligned * aligned;
        for (size_t i = 1; i < sizes.size(); i++) sumsAt.push_back(copies + sums), sums += (sizes[i].pixels() * pixel + aligned - 1) / aligned * aligned;

        std::vector<char> numbers(aligned); memcpy(numbers.data(), halving, sizeof halving);
        auto put = [&](const auto &v) { const size_t at = numbers.size(), bytes = v.size() * sizeof v[0]; numbers.resize(at + bytes); if (bytes) memcpy(&numbers[at], v.data(), bytes); return at; };
        auto align = [&] { numbers.resize((numbers.size() + aligned - 1) / aligned * aligned); };
        for (const auto &l : plan.levels) tapsAt.push_back(put(l.taps)), align();
        mixesAt = numbers.size(); std::vector<uint32_t> list; for (const auto &l : plan.levels) if (!l.columns.empty() && !l.taps.empty()) list.resize(list.size() + 4);
        put(list); enlarged = 0; static_assert(sizeof(Mix) == 20);
        for (size_t i = 1; i < plan.levels.size(); i++) if (const auto &l = plan.levels[i]; !l.taps.empty())       // places counted in the units of enlarge.comp
            list[4 * enlarged] = (uint32_t)(sumsAt[i] / pixel), list[4 * enlarged + 1] = sizes[i].w, list[4 * enlarged + 2] = (uint32_t)((put(l.columns) - mixesAt) / 4), list[4 * enlarged + 3] = (uint32_t)((put(l.rows) - mixesAt) / 4), enlarged++;
        if (enlarged) memcpy(&numbers[mixesAt], list.data(), list.size() * 4); else numbers.resize(numbers.size() + 16);

        const VkDeviceSize sceneBytes = std::max(full.framed().pixels() * pixel, copies + sums), spareBytes = std::max(across * pixel, full.pixels() * sizeof(float)), lightBytes = full.pixels() * pixel;      // the blue light also uses `spare`
        VkPhysicalDeviceProperties about; vkGetPhysicalDeviceProperties(on.physical, &about);
        if (std::max<VkDeviceSize>({sceneBytes, spareBytes, lightBytes, numbers.size()}) > about.limits.maxStorageBufferRange) throw Error("picture too large for one buffer");
        if (sceneBytes + spareBytes + lightBytes > unused()) throw Error("too little memory on the card");
        for (auto *b : {&scene, &spare, &light, &table}) drop(*b);
        scene = buffer(sceneBytes, {near}); spare = buffer(spareBytes, {near}); light = buffer(lightBytes, {near}); table = buffer(numbers.size(), {near | seen, seen});     // the table is small enough for any window
        memcpy(table.at, numbers.data(), numbers.size());
    }

    // --- submissions: two take turns ---
    // Waits until this one is through and learns from it how much work is right.
    void finish(Turn &t) {
        if (!t.busy) return;
        const VkResult r = vkWaitForFences(on.device, 1, &t.done, VK_TRUE, 20'000'000'000ull); if (r == VK_TIMEOUT) { hung = true; throw Error("the graphics card does not answer"); }
        check(r, "compute"); t.busy = false; const double end = now(), took = end - std::max(t.sent, last); last = end;
        if (t.work > budget / 2) { longest = std::max(longest, took); budget *= std::clamp(goal / std::max(took, 1e-6), .25, 2.); }
        if (t.then) std::exchange(t.then, nullptr)();
        if (pulse) pulse();
    }
    Turn *recording = nullptr;
    Turn &turn() {                                          // the one that is being written, or a new one
        if (recording) return *recording;
        Turn &t = turns[next]; finish(t);
        const VkCommandBufferBeginInfo once{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr}; check(vkBeginCommandBuffer(t.commands, &once), "commands");
        t.work = 0; recording = &t; return t;
    }
    void submit() {
        if (!recording) return;
        Turn &t = *std::exchange(recording, nullptr); check(vkEndCommandBuffer(t.commands), "commands"); check(vkResetFences(on.device, 1, &t.done), "fence");
        VkSubmitInfo job{VK_STRUCTURE_TYPE_SUBMIT_INFO}; job.commandBufferCount = 1; job.pCommandBuffers = &t.commands; t.sent = now(); check(vkQueueSubmit(on.queue, 1, &job, t.done), "submit"); t.busy = true; next = 1 - next; sent++;
    }
    void finishAll() { submit(); finish(turns[next]); finish(turns[1 - next]); }
    void barrier(VkPipelineStageFlags from, VkPipelineStageFlags to, VkAccessFlags write, VkAccessFlags use) {       // also for what earlier submissions did
        const VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, write, use}; vkCmdPipelineBarrier(turn().commands, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    }

    // --- one step over a picture of w x h, tile by tile and in as many submissions as it needs ---
    struct Part { VkBuffer buffer; VkDeviceSize at = 0; };
    template <class Record> void step(VkPipeline pipeline, std::array<Part, 4> parts, Size s, int tileHeight, Size group, double workPerPixel, const Record &record) {
        VkDescriptorSet set; const VkDescriptorSetAllocateInfo one{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, places, 1, &on.sets}; check(vkAllocateDescriptorSets(on.device, &one, &set), "layout");
        VkDescriptorBufferInfo info[4]; for (int k = 0; k < 4; k++) info[k] = {parts[k].buffer, parts[k].at, VK_WHOLE_SIZE};
        const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, info, nullptr}; vkUpdateDescriptorSets(on.device, 1, &write, 0, nullptr);
        barrier(compute | transfer, compute, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        const Turn *bound = nullptr; constexpr int tileWidth = 1024;
        for (int y = 0; y < s.h; y += tileHeight) for (int x = 0; x < s.w; x += tileWidth) {
            const Turn &t = turn(); const auto c = t.commands;
            if (bound != &t) {
                vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline); vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, on.layout, 0, 1, &set, 0, nullptr);
                static_assert(sizeof(Record) <= 48); vkCmdPushConstants(c, on.layout, VK_SHADER_STAGE_COMPUTE_BIT, 16, sizeof record, &record); bound = &t;
            }
            const int tile[4] = {x, y, std::min(tileWidth, s.w - x), std::min(tileHeight, s.h - y)}; vkCmdPushConstants(c, on.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof tile, tile);
            vkCmdDispatch(c, (tile[2] + group.w - 1) / group.w, (tile[3] + group.h - 1) / group.h, 1);
            if ((turns[next].work += (double)tile[2] * tile[3] * workPerPixel) >= budget) submit(), bound = nullptr;
        }
    }

    void upload(const Field &from) {                        // upside down, with darkness around it
        const Size s = full.framed(); const VkDeviceSize row = s.w * pixel; const int most = (int)std::min<VkDeviceSize>(turns[0].stage.size / row, s.h);
        for (int y = 0; y < s.h; y += most) {
            Turn &t = turn(); const int n = std::min(most, s.h - y);
            eachRow(n, [&](int k, int) {
                const int r = full.h - 1 - (y + k - dark); char *to = t.stage.at + k * row; if (r < 0 || r >= full.h) { memset(to, 0, row); return; }
                constexpr VkDeviceSize side = dark * pixel; memset(to, 0, side); memcpy(to + side, &from.px[(size_t)r * full.w], full.w * pixel); memset(to + row - side, 0, side);
            });
            const VkBufferCopy part{0, y * row, n * row}; vkCmdCopyBuffer(t.commands, t.stage.buffer, scene.buffer, 1, &part); submit();
        }
    }
    // Brings a buffer back in parts of whole rows.
    void download(VkBuffer from, VkDeviceSize row, const std::function<void(int, int, const char *)> &hear) {
        const int most = (int)std::min<VkDeviceSize>(turns[0].stage.size / row, full.h);
        barrier(compute, transfer, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        for (int y = 0; y < full.h; y += most) {
            Turn &t = turn(); const int n = std::min(most, full.h - y); const VkBufferCopy part{y * row, 0, n * row}; vkCmdCopyBuffer(t.commands, from, t.stage.buffer, 1, &part);
            barrier(transfer, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT); t.then = [&hear, &t, y, n] { hear(y, n, t.stage.at); }; submit();
        }
        finishAll();
    }

    void run(const Field &from, const LightPlan &plan, const Blue &blue) {
        upload(from);
        auto gather = [&](size_t i, Part to) {
            const Size s = sizes[i]; const int stride = s.framed().w, taps = (int)plan.levels[i].taps.size(); const struct { int stride, start, resultStride, taps; } record{stride, dark * stride + dark, s.w, taps};
            step(on.convolve, {{{scene.buffer}, {table.buffer, tapsAt[i]}, {light.buffer}, to}}, s, 32, {128, 8}, taps, record);     // flat tiles: neighbours in them share light
        };
        gather(0, {light.buffer});
        for (size_t i = 1; i < plan.levels.size(); i++) {
            const int had = i == 1 ? 0 : margin, first = dark + firstOfTwelve(0, had); const Size was = sizes[i - 1], s = sizes[i], rows{s.w, was.framed().h};
            struct Halve { Size inner; int border, resultStride, start, right, down, step; };
            step(halve, {{{scene.buffer}, {table.buffer}, {light.buffer}, {spare.buffer}}}, rows, 256, {8, 8}, 1, Halve{rows, 0, s.w, first, 2, was.framed().w, 1});
            step(halve, {{{spare.buffer}, {table.buffer}, {light.buffer}, {scene.buffer}}}, s.framed(), 256, {8, 8}, 1, Halve{s, dark, s.framed().w, first * s.w, 1, 2 * s.w, s.w});
            if (!plan.levels[i].taps.empty()) gather(i, {scene.buffer, sumsAt[i]});
        }
        const struct { int stride, levels, neverBelowZero, wantBlue; float exposure; } record{full.w, enlarged, plan.neverBelowZero, (bool)blue, plan.exposure};
        step(enlarge, {{{scene.buffer}, {table.buffer, mixesAt}, {spare.buffer}, {light.buffer}}}, full, 256, {64, 1}, 1 + 3 * enlarged, record);
        barrier(compute, compute, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);                      // the crystals read the light in later submissions
        if (blue) download(spare.buffer, full.w * sizeof(float), [&](int y, int n, const char *p) { blue(y, n, (const float *)p); }); else finishAll();
        check(vkResetDescriptorPool(on.device, places, 0), "layout");
    }
    void done() {                                           // only the light stays
        for (auto *b : {&scene, &spare, &table}) drop(*b);
        if (getenv("DENSITY_ENGINE_PROFILE")) fprintf(stderr, "card: light of the whole picture, %d submissions, longest %.1f ms\n", sent, longest * 1000);
    }
    Field read() {
        Field f{full.w, full.h, std::vector<Rgb>(full.pixels())}; const VkDeviceSize row = full.w * pixel;
        download(light.buffer, row, [&](int y, int n, const char *p) { memcpy((void *)&f.px[(size_t)y * full.w], p, n * row); }); return f;
    }
};

// Does this card halve and enlarge as the processor does? A small picture of numbers from 2^-20 to 2^4, both signs, with one tap that changes nothing.
static void tryOut(CardLight::Machine &card, bool neverBelowZero) {
    constexpr int w = 90, h = 61; Tap same{}; same.row[0].r = same.row[1].g = same.row[2].b = 1;
    static constexpr Ring wide[1] = {{40, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}}; Profile film{}; film.rings = wide; film.silver = neverBelowZero;
    LightPlan plan = planLight(w, h, film, 1, 1.3f); for (auto &l : plan.levels) l.taps = {same};      // two halvings: one without a margin, one with it
    Field scene{w, h, std::vector<Rgb>(w * h)}; uint32_t dice = 1; auto number = [&] { dice = dice * 1664525 + 1013904223; return std::ldexp((float)(int32_t)dice, -51 + (int)(dice >> 7 & 31) % 25); };
    for (auto &p : scene.px) p = {number(), number(), number(), 0};
    card.fit(plan, w, h); card.run(scene, plan, {}); const Field got = card.read();
    for (int a = 0, b = h - 1; a < b; a++, b--) std::swap_ranges(&scene.px[a * w], &scene.px[a * w] + w, &scene.px[b * w]);
    const Field want = carryOut(plan, scene, [] {});
    for (size_t i = 0; i < want.px.size(); i++) if (memcmp(&want.px[i], &got.px[i], 3 * sizeof(float))) throw Error("the card rounds in its own way");
}

CardLight::CardLight(const Place &on, const LightPlan &plan, int w, int h) : machine(std::make_unique<Machine>(on)) {
    machine->open(); tryOut(*machine, plan.neverBelowZero); machine->fit(plan, w, h); machine->sent = 0;
}
CardLight::~CardLight() = default;
void CardLight::spread(const Field &scene, const LightPlan &plan, const std::function<void()> &pulse, const Blue &blue) { machine->pulse = pulse; machine->run(scene, plan, blue); machine->pulse = {}; machine->done(); }
VkBuffer CardLight::light() const { return machine->light.buffer; }
Field CardLight::read() { return machine->read(); }
bool CardLight::stuck() const { return machine->hung; }
}
