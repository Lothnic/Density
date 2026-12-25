#pragma once
// Printing: a negative and four adjustments in, a picture out. Reprinting never touches the negative.
#include <filesystem>
#include "recipe.h"
#include "image.h"

namespace latent {

struct Crop {  // of the whole picture, 0..1
    double x = 0, y = 0, width = 1, height = 1;
    bool operator==(const Crop&) const = default;
};
// All 0 is the negative printed straight: paper(printLight(density)), within half an 8-bit level (test_printing).
struct Adjust {
    double brightness = 0;  // -1..1: 1.5 stops of printing light
    double contrast = 0;    // -1..1: the paper's grade. Grey stays, the ends roll off
    double warmth = 0;      // -1 cool .. 1 warm: filters. Grey keeps its brightness
    Crop crop;
    bool operator==(const Adjust&) const = default;
};
void check(const Adjust& a);  // throws std::invalid_argument

// Display sRGB. `density` is the whole negative or any level or region of it; the crop is not applied.
// 1600 px on the long side in under 16 ms on 8 cores, so it can follow a slider. The first print of a film takes .2 s.
Rgb8 printPicture(const Image& density, Film film, const Adjust& a);
Image printPicture16(const Image& density, Film film, const Adjust& a);  // before rounding: display sRGB, 0..1
// The same for a close-up of the negative (closer.h) drawn at `points` points to each of its pixels. Paper answers a
// crystal differently from the pixel it is part of, so the picture would get brighter on the way in: here every spot is
// as bright, over one pixel's width, as the print shows it. `seen`: 0 where there is no film, else anything; or empty.
Rgb8 printCloseUp(const Image& density, Film film, const Adjust& a, double points, const std::vector<uint8_t>& seen = {});
// The negative on a light table.
Rgb8 negativePicture(const Image& density, Film film, bool grey = false);  // grey: lightTable()

struct Pixels { int x = 0, y = 0, width = 0, height = 0; };
Pixels cropped(const Crop& c, int width, int height);  // whole pixels, never empty

enum class SaveAs { Jpeg, Tiff };  // JPEG quality 96 4:4:4; TIFF 16-bit. sRGB profile embedded in both.
// Prints negative file -> picture file at full size, cropped. Atomic; throws if the file exists, unless `replace`. Nothing about the
// photographer or place is written.
void savePrint(const std::filesystem::path& negative, const Adjust& a, SaveAs as, const std::filesystem::path& target, bool replace = false);
void writeJpeg(const std::filesystem::path& target, const Rgb8& picture, int quality = 90);  // looks and thumbnails

}  // namespace latent
