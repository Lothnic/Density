// The entries the desktop interface (density_films.cpp) calls.
#pragma once
#include <cstdint>
#include "memory.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

// A photo for the engine: a DNG, either a file or, if it had to be made from something else, here.
struct Raw { std::string path; film::Bytes made; };

struct Picture { int w = 0, h = 0; std::vector<uint32_t> px; };         // RGBA, 8 bits each, as Android's ARGB_8888 bitmaps

enum class Grain { exact, fast, statistics };       // every crystal; only those that develop; none, but their averages and matching noise
struct Settings {           // the app's own values for an imported RAW
    int stock = 0, seed = 0, cap = 17000000, mode = 0;                  // stock: 0 Neon, 1 Helium, 2 Silver, 3 Copper, 4 Xenon; mode: 0 automatic, 1 Vulkan, 3 processor
    float film = 0, lift = 0, warmth = 0, zoom = 1, restore = 0, gate = 36000;
    bool match = false, classic = false, smoothBlue = true;             // smoothBlue: Helium only
    Grain grain = Grain::exact;
    bool alternate = false;                                             // Helium: not matched to Neon's response; Silver: corrected to TRI-X
};

struct Render {
    Picture picture; std::string error, backend; std::vector<std::string> notes;
};

bool engineLoad();
// Seconds this graphics card needs for the crystals of a 36 x 24 mm frame, estimated from a small piece. `error` says why there is no answer.
double enginePace(std::string &error);
// What the caller hears of a picture on its way.
struct Watch {
    std::function<bool(int percent)> progress;                          // false ends the work
    std::function<void(int w, int h)> size;                             // before the first crystal
    // Finished rows, RGB, 8 bits, from the bottom row up. They come from a thread of their own, one call after the other, and are the final ones:
    // only if the card fails half way does the processor start again from the bottom, and then the rows before are of no use.
    std::function<void(int from, int count, const uint8_t *rgb)> rows;
};
// Develops photos. What takes long and does not depend on a photo, starting the graphics card, begins at once on a thread of its own.
class Engine {
public:
    explicit Engine(Grain = Grain::exact); ~Engine();                   // the grain it will be asked for: each has its own programs on the card
    std::string open(Raw, int cap);                                     // the app's own test of a file: pixel count or the reason it refuses. The photo stays open for `render`
    std::string prepare(const Settings &, bool light);                  // does now what `render` can do before it knows exposure and seed: a card that waits and, with `light`, the light of the scene in memory. Or says why the card doesn't start
    Render render(const Settings &, const Watch &);                     // once; the picture itself goes to watch.rows only
private:
    struct Inside; std::unique_ptr<Inside> inside;
};
// The app's editor preview: the light that falls on the film, 640 px, then the look of any exposure of it, without grain.
struct Study { std::vector<float> field; std::string error; int w() const { return (int)field[0]; } int h() const { return (int)field[1]; } };
Study engineStudy(const Raw &, const Settings &);
Render engineProof(const Study &, const Settings &);
