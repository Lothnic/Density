#pragma once
// Small pictures of JPEG files: the looks and prints that hang in the room, and photos as they came.
#include <filesystem>
#include "image.h"

namespace bridge {

// Upright, at most `side` px on its long side, never enlarged. Throws std::runtime_error with a sentence for the user.
Rgb8 thumbnail(const std::filesystem::path& file, int side);

}  // namespace bridge
