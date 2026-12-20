#pragma once
// Keyframes for numeric grade settings (1.0 keyframes.py). A clip stores, per setting, keyframes
// sorted by time; a keyframe's easing shapes the segment that leaves it. Render time t always goes
// through evaluate(), so preview, seek and export agree and frames render in any order.
#include <map>
#include <string>
#include <string_view>
#include <vector>
#include "settings.h"

enum class Easing { Linear, EaseInOut, Hold };  // 1.0 EASINGS order: cycle() steps through it
inline const char* easingName(Easing e) {        // the strings stored in .lumen files
    return e == Easing::Linear ? "linear" : e == Easing::EaseInOut ? "ease-in-out" : "hold";
}

struct Keyframe {
    double time = 0;  // seconds, rounded to 3 decimals (keyframes.clean / put)
    int value = 0;    // integer tick, inside the control's range
    Easing easing = Easing::Linear;
    bool operator==(const Keyframe&) const = default;
};
using Track = std::vector<Keyframe>;            // sorted by time
using Keyframes = std::map<std::string, Track>;  // setting name -> track; no empty tracks

// keyframes.numeric: controls that can be keyed (not menus such as Stock, Renderer, Frame style).
bool keyable(const std::string& key);
// keyframes.clean: same checks and messages ("Invalid keyframes for 'Grain'"); throws std::invalid_argument.
// Times in [0, 1e6), values integer ticks within the control range; tracks sorted, times rounded.
Keyframes cleanKeyframes(Keyframes kf);
int keyValue(const Track& keys, double t);                            // keyframes.value
Settings evaluate(const Settings& p, const Keyframes& kf, double t);  // keyframes.evaluate
int keyAt(const Track& keys, double t);                               // keyframes.at, -1 when none (0.5 ms window)
void putKey(Keyframes& kf, const std::string& k, double t, int v);                // keyframes.put, easing kept
void putKey(Keyframes& kf, const std::string& k, double t, int v, Easing easing);  // keyframes.put with easing
void toggleKey(Keyframes& kf, const std::string& k, double t, int v);  // keyframes.toggle
void cycleEasing(Keyframes& kf, const std::string& k, double t);       // keyframes.cycle
std::vector<double> keyTimes(const Keyframes& kf);                     // keyframes.times
