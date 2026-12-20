// 1.0 keyframes.py.
#include "keyframes.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <tuple>

static double round3(double t) { return std::nearbyint(t * 1000) / 1000; }  // round(t, 3), half to even

bool keyable(const std::string& key) {
    const Control* c = findControl(key);
    return c && !*c->choices && key != "Roll" && key != "Stock";  // limits - lab.other - Frame style
}

static void sortTrack(Track& t) {  // Python sorts [t, v, easing] rows lexicographically
    std::sort(t.begin(), t.end(), [](const Keyframe& a, const Keyframe& b) {
        return std::make_tuple(a.time, a.value, std::string(easingName(a.easing))) <
               std::make_tuple(b.time, b.value, std::string(easingName(b.easing)));
    });
}

Keyframes cleanKeyframes(Keyframes kf) {
    Keyframes out;
    for (auto& [k, keys] : kf) {
        if (!keyable(k)) throw std::invalid_argument("Invalid keyframes for '" + k + "'");
        const Control* c = findControl(k);
        for (auto& row : keys) {
            if (!(row.time >= 0 && row.time < 1e6) || row.value < c->min || row.value > c->max)
                throw std::invalid_argument("Invalid keyframe for '" + k + "'");
            row.time = round3(row.time);
        }
        if (keys.empty()) continue;
        sortTrack(keys);
        out[k] = keys;
    }
    return out;
}

int keyValue(const Track& keys, double t) {
    if (t <= keys[0].time) return keys[0].value;
    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        const Keyframe &a = keys[i], &b = keys[i + 1];
        if (t < b.time) {
            double s = (t - a.time) / (b.time - a.time);
            if (a.easing == Easing::Hold) return a.value;
            if (a.easing == Easing::EaseInOut) s = s * s * (3 - 2 * s);
            return int(std::nearbyint(a.value + (b.value - a.value) * s));
        }
    }
    return keys.back().value;
}

Settings evaluate(const Settings& p, const Keyframes& kf, double t) {
    Settings out = p;
    for (const auto& [k, keys] : kf) out = out.with(k, keyValue(keys, t));
    return out;
}

int keyAt(const Track& keys, double t) {
    for (size_t i = 0; i < keys.size(); ++i)
        if (std::abs(keys[i].time - t) < .0005) return int(i);
    return -1;
}

static void put(Keyframes& kf, const std::string& k, double t, int v, const Easing* easing) {
    Track& keys = kf[k];
    const int i = keyAt(keys, t);
    if (i < 0) {
        keys.push_back({round3(t), v, easing ? *easing : Easing::Linear});
        sortTrack(keys);
    } else {
        keys[size_t(i)].value = v;
        if (easing) keys[size_t(i)].easing = *easing;
    }
}
void putKey(Keyframes& kf, const std::string& k, double t, int v) { put(kf, k, t, v, nullptr); }
void putKey(Keyframes& kf, const std::string& k, double t, int v, Easing easing) { put(kf, k, t, v, &easing); }

void toggleKey(Keyframes& kf, const std::string& k, double t, int v) {
    auto it = kf.find(k);
    const int i = it == kf.end() ? -1 : keyAt(it->second, t);
    if (i < 0) return putKey(kf, k, t, v);
    it->second.erase(it->second.begin() + i);
    if (it->second.empty()) kf.erase(it);
}

void cycleEasing(Keyframes& kf, const std::string& k, double t) {
    auto it = kf.find(k);
    if (it == kf.end()) return;
    const int i = keyAt(it->second, t);
    if (i >= 0) it->second[size_t(i)].easing = Easing((int(it->second[size_t(i)].easing) + 1) % 3);
}

std::vector<double> keyTimes(const Keyframes& kf) {
    std::vector<double> out;
    for (const auto& [k, keys] : kf)
        for (const auto& row : keys) out.push_back(row.time);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}
