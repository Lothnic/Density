// Shared types of the source renderer. Units: light is linear sRGB with RAW white = 1; lengths are micrometres on film.
#pragma once
#include "engine.h"          // Settings, Render, Study and the five functions the command line calls
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace film {

struct Rgb { float r = 0, g = 0, b = 0, a = 0; };           // 16 bytes; a is padding on the CPU
struct Field { int w = 0, h = 0; std::vector<Rgb> px; };    // row 0 first

// A thin circle around each point of light. Rows are the emulsion record that receives, columns the colour of the light.
struct Ring { float radius; Rgb row[3]; };
// One coating of crystals.
struct Layer {
    float radius, thickness, sizeSpread, perSquareUm, gain, mass, fog, cloud;
    int channel; uint32_t salt; float speedSpread;
};
struct Profile {
    std::span<const Ring> rings; std::span<const Layer> layers;
    float base[3], norm[3], gamma[3], lift;
    const float (*correction)[3];       // 256 entries, 0.01 density apart
    const float *match;                 // 73 entries, kept for reference: the desktop never asks for matched brightness
    bool silver;
    bool reversal = false;              // a slide: the dye comes from the crystals that light did not reach
};
const Profile &profile(int stock);      // 0 Neon, 1 Helium, 3 Copper, 4 Xenon, every other number Silver

struct Error : std::runtime_error { using runtime_error::runtime_error; };       // try the next backend, or tell the user
struct Interrupted : std::runtime_error { Interrupted() : runtime_error("Interrupted") {} };

// raw.cpp: a DNG's light, upright, developed for 3200 K (tungsten) or 5500 K. Throws Error.
struct Opened;                                              // a DNG that the test below has opened and unpacked; loadScene takes it over and gives its memory back
Field loadScene(const Raw &, bool tungsten, int cap, std::shared_ptr<Opened> = {});
std::string checkRaw(const Raw &, int cap, std::shared_ptr<Opened> &keep);      // number of pixels, or why the file is refused
Field shrink(const Field &, int longSide);                  // the reference's 0x910e0

// transport.cpp: exposure x (direct + returned light). `rows` replaces the plain weighted sum with a graphics card's. 
struct Tap { int dx, dy, unused[2]; Rgb row[3]; };          // 64 bytes, as the shader reads it
struct Convolver { virtual ~Convolver() = default; virtual bool convolve(const Field &in, std::span<const Tap>, Field &out) = 0; };   // out has in's size plus/minus nothing; false: use the processor
Field transport(const Field &scene, const Profile &, float pitch, float exposure, const std::function<void()> &pulse, Convolver * = nullptr);
}
