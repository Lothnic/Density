// The develop job. The scene can be loaded a second time: when the graphics card fails late, the processor starts over and the first
// copy has long been given back. `card` hands over the card that was started meanwhile, or throws Error.
#pragma once
#include "film.h"
#include "vulkan.h"

namespace film {
Render develop(const std::function<Field()> &load, const std::function<std::unique_ptr<Card>()> &card, const Settings &, const Watch &);
}
