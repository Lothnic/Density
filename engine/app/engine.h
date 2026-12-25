// The five entries the desktop interface (density_films.cpp) calls.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct Picture { int w = 0, h = 0; std::vector<uint32_t> px; };         // RGBA, 8 bits each, as Android's ARGB_8888 bitmaps

struct Settings {           // the app's own values for an imported RAW
    int stock = 0, seed = 0, cap = 17000000, mode = 0;                  // stock: 0 Neon, 1 Helium, 2 Silver; mode: 0 automatic, 1 Vulkan, 3 processor
    float film = 0, lift = 0, warmth = 0, zoom = 1, restore = 0, gate = 36000;
    bool match = false, classic = false, smoothBlue = true;             // smoothBlue: Helium only
    bool alternate = false;                                             // Helium: not matched to Neon's response; Silver: corrected to TRI-X
};

struct Render {
    Picture picture; std::string error, backend; std::vector<std::string> notes;
};

bool engineLoad();
// `size` hears the picture's size before the first crystal.
Render engineRender(const std::string &raw, const std::string &folder, const Settings &, const std::function<bool(int)> &progress = {}, const std::function<void(int, int)> &size = {});
// The app's editor preview: the light that falls on the film, 640 px, then the look of any exposure of it, without grain.
struct Study { std::vector<float> field; std::string error; int w() const { return (int)field[0]; } int h() const { return (int)field[1]; } };
Study engineStudy(const std::string &raw, const Settings &);
Render engineProof(const Study &, const Settings &);
std::string engineCheckRaw(const std::string &raw, int cap);           // the app's own test of a file: pixel count or the reason it refuses
