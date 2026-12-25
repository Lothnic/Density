// The phone app takes Bayer DNGs only. These two make one it can use; the engine itself is not touched.
#pragma once
#include <string>

enum class Original { unreadable, dng, wrongColour, otherRaw };   // wrongColour: a DNG whose matrices don't fit its numbers
Original lookAt(const std::string &path);

// Both write a new file and return "" or what went wrong.
std::string wrapAsDng(const std::string &raw, const std::string &out);      // the sensor's numbers unchanged, with the tags the app reads
std::string lightAsDng(const std::string &light, const std::string &out);   // any other picture: its light on a sensor of its own, see app/density_films.cpp
std::string smallDng(const std::string &raw, const std::string &out);      // the same sensor with fewer, larger pixels, about 1300 on the long side: for proofs
std::string repairColour(const std::string &dng, const std::string &out);   // a copy with the as-shot white put into the matrices
