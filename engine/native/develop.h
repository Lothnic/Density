// The develop job with a scene that can be loaded a second time: when the graphics card fails late, the processor starts over
// and the first copy has long been given back.
#pragma once
#include "film.h"

namespace film {
Render develop(const std::function<Field()> &load, const std::string &folder, const Settings &, const std::function<bool(int)> &progress, const std::function<void(int, int)> &size);
}
