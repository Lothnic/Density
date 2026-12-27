#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

// Minimal JSON reader for reference sidecars: objects, strings, numbers, booleans, null.
// ponytail: no arrays; add them when a sidecar needs one.
struct Json {
    Json() {}  // written out: Clang with libstdc++ can't make one up while `members` is still incomplete
    enum Kind { Null, Number, String, Object } kind = Null;
    double number = 0;
    std::string text;
    std::vector<std::pair<std::string, Json>> members;
    const Json* get(const std::string& key) const;
    static Json parse(const std::string& source);
};

// One grade control of 1.0 (core/controls.inc). Values are
// integer ticks as 1.0 stores them; the UI shows tick x scale with `decimals` places and `unit`.
// panel: 1.0 control group (engine.controls key or recipes module). module: the filmlab bypass/reset
// group ("" for Input/Output space and RAW). choices: menu items joined by '|', "" for a slider.
// ponytail: "Stock" lists no choices; its items come from the stock registry (lut.h loadStocks).
struct Control {
    const char *name, *label, *panel, *module;
    int min, max, initial;
    double scale;
    const char *unit;
    int decimals;
    const char *choices;
};
const std::vector<Control>& controls();          // 1.0 engine.defaults order
const Control* findControl(const std::string& name);  // nullptr when not a control
double defaultValue(const std::string& key);     // 1.0 engine.defaults (core/defaults.inc), 0 when unknown

// Immutable snapshot of one grade: the 1.0 Python grade dict, flattened.
// Numbers (bools become 0/1) and strings are kept apart. A missing grade key reads as its 1.0
// default (defaultValue); pass a fallback only for keys outside the grade (profile.*).
class Settings {
public:
    Settings() = default;
    Settings(std::map<std::string, double> numbers, std::map<std::string, std::string> texts = {});
    explicit Settings(const Json& object);  // a sidecar's "settings" object
    double number(const std::string& key) const;
    double number(const std::string& key, double fallback) const;
    int integer(const std::string& key) const;
    int integer(const std::string& key, int fallback) const;
    bool flag(const std::string& key) const;
    bool flag(const std::string& key, bool fallback) const;
    std::string text(const std::string& key, const std::string& fallback = {}) const;
    const std::map<std::string, double>& numbers() const { return numbers_; }
    const std::map<std::string, std::string>& texts() const { return texts_; }

    Settings with(const std::string& key, double value) const;
    // 1.0 filmlab.effective: bypassed modules at their defaults, bypass flags cleared.
    Settings effective() const;
    // 1.0 `p == defaults`: every control at its default (other keys, such as profile.*, ignored).
    bool isDefault() const;

private:
    std::map<std::string, double> numbers_;
    std::map<std::string, std::string> texts_;
};
