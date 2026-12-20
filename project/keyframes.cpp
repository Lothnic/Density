// 1.0 keyframes.py.
#include "keyframes.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <tuple>

// Python round(t, 3): correctly rounded decimal, as printf's %.3f.
static double round3(double t) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.3f", t);
    return std::strtod(buf, nullptr);
}

// Python list.sort on [time, value, easing] rows.
static bool before(const Keyframe& a, const Keyframe& b) {
    return std::make_tuple(a.time, a.value, std::string_view(easingName(a.easing))) <
           std::make_tuple(b.time, b.value, std::string_view(easingName(b.easing)));
}

// ponytail: {k!r} for plain names; a name holding a quote would differ from Python's repr.
static std::string repr(const std::string& k) { return "'" + k + "'"; }

bool keyable(const std::string& key) {
    const Control* c = findControl(key);
    return c && !*c->choices && key != "Roll" && key != "Stock";  // lab.other and Frame style
}

Keyframes cleanKeyframes(Keyframes kf) {
    Keyframes out;
    for (auto& [k, keys] : kf) {
        if (!keyable(k)) throw std::invalid_argument("Invalid keyframes for " + repr(k));
        const Control* c = findControl(k);
        for (Keyframe& row : keys) {
            if (!(row.time >= 0 && row.time < 1e6) || row.value < c->min || row.value > c->max)
                throw std::invalid_argument("Invalid keyframe for " + repr(k));
            row.time = round3(row.time);
        }
        std::sort(keys.begin(), keys.end(), before);
        if (!keys.empty()) out[k] = std::move(keys);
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
            return int(std::nearbyint(a.value + (b.value - a.value) * s));  // round half to even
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
        if (std::fabs(keys[i].time - t) < .0005) return int(i);
    return -1;
}

static void put(Keyframes& kf, const std::string& k, double t, int v, const Easing* easing) {
    Track& keys = kf[k];
    int i = keyAt(keys, t);
    if (i < 0) {
        keys.push_back({round3(t), v, easing ? *easing : Easing::Linear});
        std::sort(keys.begin(), keys.end(), before);
    } else {
        keys[i].value = v;
        if (easing) keys[i].easing = *easing;
    }
}
void putKey(Keyframes& kf, const std::string& k, double t, int v) { put(kf, k, t, v, nullptr); }
void putKey(Keyframes& kf, const std::string& k, double t, int v, Easing easing) { put(kf, k, t, v, &easing); }

void toggleKey(Keyframes& kf, const std::string& k, double t, int v) {
    auto it = kf.find(k);
    int i = it == kf.end() ? -1 : keyAt(it->second, t);
    if (i < 0) return putKey(kf, k, t, v);
    it->second.erase(it->second.begin() + i);
    if (it->second.empty()) kf.erase(it);
}

void cycleEasing(Keyframes& kf, const std::string& k, double t) {
    auto it = kf.find(k);
    if (it == kf.end()) return;
    int i = keyAt(it->second, t);
    if (i >= 0) it->second[i].easing = Easing((int(it->second[i].easing) + 1) % 3);
}

std::vector<double> keyTimes(const Keyframes& kf) {
    std::set<double> s;
    for (const auto& [k, keys] : kf)
        for (const Keyframe& row : keys) s.insert(row.time);
    return {s.begin(), s.end()};
}
