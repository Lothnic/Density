// The proof without crystals: the light on the film at 640 pixels, and any exposure's look computed from it.
// engineStudy and engineProof (study_entry.cpp) hand these to the command line.
#pragma once
#include "film.h"
namespace film {
// The light the film receives with the exposure slider at 0 (half the scene's), halation included. At most 640 pixels a side.
Field study(const std::string &raw, const Settings &);
Field lightOnFilm(const Field &smallScene, int stock);          // the part after loading and shrinking
// field: width, height, then r, g, b of each pixel, as Study keeps it. Throws Error "Invalid preview" when that does not fit.
Picture proof(const std::vector<float> &field, const Settings &);
}
