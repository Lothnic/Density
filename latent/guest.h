#pragma once
// Films from another program on this computer: their look is that program's, Density only asks. Without it they are not
// offered, and what was developed with them stays, prints and can be saved.
//
// $DENSITY_GUEST overrides the bundled Linux density-engine (empty disables it). Without either,
// try ~/.config/density/guest, a link to a renderer. On Windows it is density-engine.exe beside the bridge and nothing else. It answers
//   films                                        a line for each film, five at most (filmCount in recipe.h): name, tab, what it is for. If that
//                                                begins with "Black and white", its negatives have a grey base
//   small <photo> <out>                          a small copy of a RAW photo, for proofs. Exit code 3: not this photo
//   proof <light or small copy> <out> <film>:<stops> ..   the pictures without grain, one below the other; prints "size W H"
//   develop <film> <stops> <seed> <photo or light> <out>  prints "size W H", then "rows FROM COUNT" as they are there. 3: not this photo
//   ready <film> <photo>                         optional: opens the photo, prints "ready" and waits for a line on stdin, "FILM STOPS SEED OUT",
//                                                then goes on as develop. It may leave whenever it has waited long enough
// Rows come from the bottom up. "again" takes back those that were announced; they follow once more.
// Pictures are RGB, 8 bits, display sRGB, from the top. A light is "LIGHT1 width height kelvin most\n" and Density's linear
// sRGB as floats: `most` is where it is cut off. To develop, "LIGHT2" is tried first, for a sixth of the size: one 16-bit number
// a pixel, 65535 for `most`, of red in even rows and columns, blue in odd ones and green elsewhere. 3: LIGHT1, please.
// Any other exit code is a failure; its last line on stderr says why.
//
// Such a film gives a finished picture and no density. It is kept in a negative file all the same, exactly: v / 256 for
// every 8-bit value v. A straight print is the picture itself.
#include <array>
#include <cmath>
#include <functional>
#include <vector>
#include "photo.h"
#include "recipe.h"

namespace latent {

// What a stored value lets through where pixels are averaged, and back.
inline float through(Film film, float d) {
    if (!guest(film)) return std::pow(10.f, -d);
    const auto light = [](float d) {
        const float v = d <= 0 ? 0 : std::fmin(d * (256.f / 255), 1.f);
        return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
    };
    static const auto whole = [&] {  // of the 256 values a finished picture has
        std::array<float, 256> t;
        for (int v = 0; v < 256; ++v) t[size_t(v)] = light(float(v) / 256);
        return t;
    }();
    const float v = d * 256;
    return v >= 0 && v < 256 && float(int(v)) == v ? whole[size_t(int(v))] : light(d);
}
inline float stored(Film film, float light) {
    if (!guest(film)) return -std::log10(std::fmax(light, 1e-9f));
    return (light <= .0031308f ? 12.92f * light : 1.055f * std::pow(std::fmin(light, 1.f), 1 / 2.4f) - .055f) * (255.f / 256);
}

// Every film by its number, Density's own and the guests. Those not `offered` only stand under what was made with them.
const std::vector<FilmLabel>& films();

// Seconds the program may take for one step of a proof before it counts as hanging. Three times that without news of a film.
extern int guestPatience;

// Throws std::runtime_error with a sentence for the user.
Image guestProof(const std::filesystem::path& photo, const std::function<std::shared_ptr<const Photo>()>& light, const Shot& shot, int side);

struct GuestWatch {
    std::function<void(int width, int height)> size;               // before the first rows. A second time: it begins again, forget the rows until then
    std::function<void(int y, int rows, const Image& part)> rows;  // finished ones, as a negative keeps them; from the bottom up, in the end all of them
    std::function<bool()> stop;                                    // asked ten times a second; true ends it
};
// This photo is likely to be developed next: it is opened now, on a thread of its own. Returns at once. `open` is for photos the
// program can't read itself; it may throw, and must not need anything that is gone before guestForget().
void guestExpect(const std::filesystem::path& photo, Film film, std::function<Photo()> open);
void guestForget();  // whatever was opened that way; waits until that thread is done with it
// False when it was stopped.
bool guestDevelop(const std::filesystem::path& photo, const std::function<Photo()>& open, const Shot& shot, const GuestWatch& watch);

}  // namespace latent
