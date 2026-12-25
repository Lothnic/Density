// The graphics card: weighted sums for the light transport, crystals and scan for the picture. Vulkan 1.0 without optional features.
// Reference: 0xa2554 (blocks), 0xa2970 (windows), 0xa4034 and 0xa64ec (Vulkan).
#pragma once
#include "film.h"
#include <memory>

namespace film {
class Card : public Convolver {
public:
    // The compute stages. Without `transmit` the scan reads density, with it light. The tests exchange single stages.
    struct Stages { std::span<const uint32_t> convolve, crystals, transmit, scan; };
    static Stages quick(), plain();                             // same bytes, `quick` is faster
    static constexpr int side = 96, together = 4, ahead = 2;    // largest tile in pixels, tiles in a batch, batches on their way
    static bool takes(float pitch) { return pitch >= 1 && pitch <= 384; }

    explicit Card(const Stages & = quick(), bool openDensity = false);      // throws Error. openDensity: let density() look
    ~Card() override;
    const std::string &name() const;

    // After every row of blocks `pulse` is called; what it throws passes through.
    bool convolve(const Field &in, std::span<const Tap>, Field &out) override;
    std::function<void()> pulse;

    // Tiles of `tile` pixels side by side from (x, y), w x h pixels in all. At most `ahead` batches may be on their way.
    struct Batch { int x, y, w, h, tile; };
    void send(const Field &light, const Profile &, float pitch, uint32_t seed, const Batch &);
    // Scan densities of the oldest batch, w x h, valid until the next send.
    std::span<const Rgb> receive();
    int underway() const;
    std::span<const uint32_t> density() const;                  // of the last tile received
private:
    struct Machine; std::unique_ptr<Machine> machine;
};
}
