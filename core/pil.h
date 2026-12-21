#pragma once
// The few Pillow 12.1 operations 1.0 uses on 8-bit images (frames, dust, weave, tube), ported
// from libImaging so the 2.0 output matches it to the 8-bit level: box-approximated Gaussian blur,
// two-pass resampling, the integer ellipse/pieslice rasteriser, masked fills and pastes, and
// the bilinear affine transform. Images are 8-bit planes with 1 (L) or 3 (RGB) channels.
#include <cstdint>
#include <vector>
#include "image.h"

struct Plane {
    int w = 0, h = 0, c = 1;
    std::vector<uint8_t> v;
    Plane() = default;
    Plane(int w_, int h_, int c_, uint8_t fill = 0) : w(w_), h(h_), c(c_), v(size_t(w_) * h_ * c_, fill) {}
    uint8_t* at(int x, int y) { return &v[(size_t(y) * w + x) * c]; }
    const uint8_t* at(int x, int y) const { return &v[(size_t(y) * w + x) * c]; }
};

namespace pil {
enum Filter { Bilinear, Bicubic, Lanczos };

Plane fromImage(const Image& x);  // engine.to_image: clip(x*255+.5) truncated
Image toImage(const Plane& p);    // /255
Plane gaussianBlur(const Plane& in, double radius);  // ImageFilter.GaussianBlur
// Image.resize(size, filter, box); box = {x0,y0,x1,y1}, or empty for the whole image.
Plane resize(const Plane& in, int w, int h, Filter f, std::vector<double> box = {});
// 8-bit bilinear coefficients for a device resample. Per destination coordinate:
// first source index, tap count, then padded 22-bit fixed-point weights, all exactly representable.
std::vector<float> bilinearTable(int src, int dst);
// Mode "F" resize of one float channel (lab.resize, tube downscale).
std::vector<float> resize(const std::vector<float>& in, int iw, int ih, int w, int h, Filter f);
// ImageDraw with fill only; coordinates as passed from Python (floats).
void roundedRectangle(Plane& m, double x0, double y0, double x1, double y1, double radius, const uint8_t* ink);
void ellipse(Plane& m, double x0, double y0, double x1, double y1, const uint8_t* ink);
void line(Plane& m, double x0, double y0, double x1, double y1, const uint8_t* ink, int width);
// im.paste(colour, (0,0,w,h), mask) with an L mask of the same size.
void fill(Plane& out, const uint8_t* ink, const Plane& mask);
// Image.transform(size, AFFINE, a, BILINEAR); a maps output to input.
Plane affine(const Plane& in, const double* a);
}  // namespace pil
