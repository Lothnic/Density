#pragma once
// The phone app's entry points into the core (mobile/modules/lumen-core): plain C++, tested on the desktop.
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "lut.h"

// Develops 8-bit sRGB RGBA in place (alpha untouched). stride: bytes per row. films: folder with the
// built-in .cube tables. film: a stock key ("" = none). grade: 1.0 control ticks (core/controls.inc).
// Throws std::exception; the pixels are then unchanged.
void developRgba(uint8_t* pixels, int width, int height, size_t stride, const std::string& films,
                 const std::string& film, const std::map<std::string, double>& grade);

// Turns width x height RGBA pixels clockwise by 1 to 3 quarters into out (height x width for 1 and 3).
// Strides in pixels.
void turnRgba(const uint32_t* pixels, int width, int height, size_t stride, int quarters, uint32_t* out, size_t outStride);

// A film's table as a 33 x 1089 opaque RGBA image, blue slices top to bottom: film/instant.ts's `cube`.
std::vector<uint8_t> tableRgba(const std::string& films, const std::string& film);
