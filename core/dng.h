#pragma once
// RAW photos from the phone's camera: the DNG files Android's DngCreator writes (uncompressed 16-bit Bayer data).
#include <cstdint>
#include <string>
#include "image.h"

// The photo as the sensor lies, its long side along the width, in linear sRGB: black level, lens shading, white
// balance and the camera's colour matrices applied, nothing denoised or sharpened. 1 is the sensor's full scale
// in green; shaded corners and saturated colours go above it.
// zoom: keeps the middle 1/zoom, as Android never crops RAW. The result is width x height pixels.
// Throws std::exception for a file it cannot read, such as a compressed DNG.
Image readDng(const std::string& path, double zoom, int width, int height);

// Turns the picture as an EXIF orientation (1 to 8) says.
Image orient(Image in, int orientation);

// Brings linear light to display sRGB, as bright on average as `like` (RGBA, the camera's own JPEG of the same
// size), then `stops` brighter. What that pushes past white is rolled off, not clipped.
void toneLike(Image& linear, const uint8_t* like, size_t stride, double stops);
