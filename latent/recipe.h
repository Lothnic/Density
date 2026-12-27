#pragma once
// The four choices, and nothing else. Every part of the backend speaks in these.
#include <array>
#include <cstdint>
#include <stdexcept>

namespace latent {

enum class Film { Gold, Silver, Guest1, Guest2, Guest3, Guest4, Guest5 };  // Helium, Neon, and another program's (guest.h). Saved as a number: new films go at the end
constexpr int filmCount = 7;
constexpr bool guest(Film f) { return f >= Film::Guest1; }
enum class Format { Super8, ThirtyFive, Medium };  // film size
constexpr double gate(Format f) { return f == Format::Super8 ? 5.8 : f == Format::Medium ? 56 : 36; }  // long side on film, mm

// Density's own films as people know them: the name, and the line to show under it. films() in guest.h has all of them.
struct FilmLabel { Film film; const char* name; const char* line; bool offered = true, grey = false; };  // grey: black and white, without an orange base
constexpr FilmLabel filmLabels[] = {{Film::Gold, "Helium", "For sun and open shade"},
                                    {Film::Silver, "Neon", "For night and lamps, with a red glow"}};

struct Recipe {
    Film film = Film::Gold;
    double exposure = 0;  // stops from automatic, -2..2
    Format format = Format::ThirtyFive;
    int push = 0;         // 0..2
    bool operator==(const Recipe&) const = default;
};
inline void check(const Recipe& r) {
    if (!(r.exposure >= -2 && r.exposure <= 2)) throw std::invalid_argument("Exposure must be within 2 stops of automatic");
    if (r.push < 0 || r.push > 2) throw std::invalid_argument("Push must be 0, 1 or 2");
    if (guest(r.film) && (r.push || r.format != Format::ThirtyFive)) throw std::invalid_argument("This film comes in 35 mm and can't be pushed");
}

// One frame of film in the camera: with the photo, everything that decides the negative, crystal for crystal.
struct Shot {
    Recipe recipe;
    double meter = 0;   // automatic exposure of this photo, stops (photo.h); recipe.exposure is added to it
    double kelvin = 0;  // colour of the light the scene was lit by (photo.h), 0: unknown. Film doesn't adapt as a camera
                        // does: Gold is made for daylight and turns warm under lamps, Silver for lamps and turns blue by day
    uint32_t seed = 1;  // which piece of film: another seed has other crystals
    double white = 0;   // Photo::white of the picture this comes with; not kept with a negative, as the picture isn't
};

using Vec3 = std::array<float, 3>;

}  // namespace latent
