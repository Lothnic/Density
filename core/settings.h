#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

// Minimal JSON reader for reference sidecars: objects, strings, numbers, booleans, null.
// ponytail: no arrays; add them when a sidecar needs one.
struct Json {
    enum Kind { Null, Number, String, Object } kind = Null;
    double number = 0;
    std::string text;
    std::vector<std::pair<std::string, Json>> members;
    const Json* get(const std::string& key) const;
    static Json parse(const std::string& source);
};

// Immutable snapshot of one grade: the 1.0 Python grade dict, flattened.
// Numbers (bools become 0/1) and strings are kept apart; missing keys return the default.
class Settings {
public:
    Settings() = default;
    Settings(std::map<std::string, double> numbers, std::map<std::string, std::string> texts);
    explicit Settings(const Json& object);  // a sidecar's "settings" object
    double number(const std::string& key, double fallback = 0) const;
    int integer(const std::string& key, int fallback = 0) const;
    bool flag(const std::string& key, bool fallback = false) const;
    std::string text(const std::string& key, const std::string& fallback = {}) const;
    const std::map<std::string, double>& numbers() const { return numbers_; }
    const std::map<std::string, std::string>& texts() const { return texts_; }

private:
    std::map<std::string, double> numbers_;
    std::map<std::string, std::string> texts_;
};
