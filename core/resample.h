#pragma once
// The 1.0 image primitives the Python stages lean on, reproduced bit for bit where 1.0 is integer
// (Pillow 8-bit) and to float rounding where it is float (Pillow mode F, SciPy, NumPy float32).
#include <cstdint>
#include <vector>
#include "image.h"

// 8-bit RGB as Pillow holds it after engine.to_image: interleaved, width*height*3.
struct Bytes {
    int width = 0, height = 0;
    std::vector<uint8_t> data;
};

// engine.to_image: clip(x*255+.5, 0, 255) truncated to uint8, in float32.
Bytes toBytes(const Image& x);
// Pillow Image.resize: BICUBIC on 8-bit RGB (the default filter), BILINEAR on float (mode F per
// channel, as lab.resize). Same size returns a copy, as Pillow does.
Bytes resizeBicubic(const Bytes& in, int w, int h);
Image resizeBilinear(const Image& in, int w, int h);
// Pillow ImageFilter.GaussianBlur(radius): three extended box passes on 8-bit.
Bytes gaussianBlur(const Bytes& in, float radius);
// scipy.ndimage.gaussian_filter(x, (sigma, sigma, 0), mode='nearest'), truncate 4.
Image gaussianFilter(const Image& in, double sigma);
// lab.blur: Gaussian on a downscaled copy when sigma > 3.
Image labBlur(const Image& in, double sigma);
// lab.linear / lab.display (sRGB transfer, input clipped to [0,1]), float32.
float linear(float v);
float display(float v);
