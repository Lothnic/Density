// The phone app takes Bayer DNGs only. These two make one it can use; the engine itself is not touched.
#pragma once
#include "engine.h"
#include <algorithm>
#include <cstdint>
#include <string>

enum class Original { unreadable, dng, wrongColour, otherRaw };   // wrongColour: a DNG whose matrices don't fit its numbers
Original lookAt(const std::string &path);

// All return "" or what went wrong. The first three make a DNG in memory.
std::string wrapAsDng(const std::string &raw, film::Bytes &out);            // the sensor's numbers unchanged, with the tags the app reads
// What a sensor pixel that is full at `most` reads for this much light. The app does the same to write a "LIGHT2" (latent/guest.cpp).
inline uint16_t lightNumber(float light, double most) { return (uint16_t)(std::clamp(light / most, 0., 1.) * 65535 + .5); }
// Any other picture: its light on a sensor of its own, see app/density_films.cpp. `unknown` is its white in kelvin if the file doesn't say.
std::string lightAsDng(const std::string &light, film::Bytes &out, double unknown);
std::string repairColour(const std::string &dng, film::Bytes &out);         // a copy with the as-shot white put into the matrices
std::string smallDng(const Raw &, const std::string &out);                  // a file: the same sensor with fewer, larger pixels, about 1300 on the long side: for proofs
