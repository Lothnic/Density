#include "settings.h"
#include <cmath>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace {
struct Parser {
    const std::string& s;
    size_t i = 0;
    [[noreturn]] void fail(const char* what) {
        throw std::runtime_error(std::string("JSON: ") + what + " at offset " + std::to_string(i));
    }
    void space() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
    }
    bool take(char c) {
        space();
        if (i < s.size() && s[i] == c) { ++i; return true; }
        return false;
    }
    bool word(const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    std::string string() {
        if (!take('"')) fail("expected string");
        std::string out;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) fail("bad escape");
            c = s[i++];
            if (c == 'n') out += '\n';
            else if (c == 't') out += '\t';
            else if (c == 'r') out += '\r';
            else if (c == 'b') out += '\b';
            else if (c == 'f') out += '\f';
            else if (c == 'u') {
                if (i + 4 > s.size()) fail("bad \\u escape");
                unsigned code = std::stoul(s.substr(i, 4), nullptr, 16);
                i += 4;
                // ponytail: BMP only, no surrogate pairs. Sidecar keys are ASCII.
                if (code < 0x80) out += char(code);
                else if (code < 0x800) { out += char(0xc0 | code >> 6); out += char(0x80 | (code & 63)); }
                else { out += char(0xe0 | code >> 12); out += char(0x80 | (code >> 6 & 63)); out += char(0x80 | (code & 63)); }
            } else out += c;  // \" \\ \/
        }
        if (i >= s.size()) fail("unterminated string");
        ++i;
        return out;
    }
    Json value() {
        space();
        Json v;
        if (i >= s.size()) fail("unexpected end");
        if (s[i] == '{') {
            ++i;
            v.kind = Json::Object;
            if (take('}')) return v;
            do {
                std::string key = string();
                if (!take(':')) fail("expected ':'");
                v.members.emplace_back(std::move(key), value());
            } while (take(','));
            if (!take('}')) fail("expected '}'");
        } else if (s[i] == '"') {
            v.kind = Json::String;
            v.text = string();
        } else if (word("true")) { v.kind = Json::Number; v.number = 1; }
        else if (word("false")) { v.kind = Json::Number; v.number = 0; }
        else if (word("null")) {}
        else {
            const char* start = s.c_str() + i;
            char* end = nullptr;
            v.number = std::strtod(start, &end);
            if (end == start || !std::isfinite(v.number)) fail("expected value");
            v.kind = Json::Number;
            i += size_t(end - start);
        }
        return v;
    }
};
}  // namespace

const Json* Json::get(const std::string& key) const {
    for (const auto& [k, v] : members)
        if (k == key) return &v;
    return nullptr;
}

Json Json::parse(const std::string& source) {
    Parser p{source};
    Json v = p.value();
    p.space();
    if (p.i != source.size()) p.fail("trailing data");
    return v;
}

Settings::Settings(std::map<std::string, double> numbers, std::map<std::string, std::string> texts)
    : numbers_(std::move(numbers)), texts_(std::move(texts)) {}

Settings::Settings(const Json& object) {
    if (object.kind != Json::Object) throw std::runtime_error("Settings: expected a JSON object");
    for (const auto& [k, v] : object.members) {
        if (v.kind == Json::Number) numbers_[k] = v.number;
        else if (v.kind == Json::String) texts_[k] = v.text;
        else if (v.kind == Json::Object) throw std::runtime_error("Settings: nested value for " + k);
    }
}

const std::vector<Control>& controls() {
    static const std::vector<Control> table = {
#include "controls.inc"
    };
    return table;
}

const Control* findControl(const std::string& name) {
    static const std::unordered_map<std::string, const Control*> index = [] {
        std::unordered_map<std::string, const Control*> m;
        for (const Control& c : controls()) m[c.name] = &c;
        return m;
    }();
    auto it = index.find(name);
    return it == index.end() ? nullptr : it->second;
}

double defaultValue(const std::string& key) {
    static const std::unordered_map<std::string, double> table = {
#include "defaults.inc"
    };
    auto it = table.find(key);
    return it == table.end() ? 0 : it->second;
}

double Settings::number(const std::string& key) const {
    auto it = numbers_.find(key);
    return it == numbers_.end() ? defaultValue(key) : it->second;
}

double Settings::number(const std::string& key, double fallback) const {
    auto it = numbers_.find(key);
    return it == numbers_.end() ? fallback : it->second;
}

int Settings::integer(const std::string& key) const { return int(std::lround(number(key))); }
int Settings::integer(const std::string& key, int fallback) const { return int(std::lround(number(key, fallback))); }
bool Settings::flag(const std::string& key) const { return number(key) != 0; }
bool Settings::flag(const std::string& key, bool fallback) const { return number(key, fallback ? 1 : 0) != 0; }

Settings Settings::with(const std::string& key, double value) const {
    Settings out = *this;
    out.numbers_[key] = value;
    return out;
}

Settings Settings::effective() const {
    std::set<std::string> off;
    for (const Control& c : controls())
        if (std::string(c.name).starts_with("Bypass ") && flag(c.name)) off.insert(c.name + 7);
    if (off.empty()) return *this;
    Settings out = *this;
    for (const Control& c : controls())
        if (off.count(c.module) || std::string(c.name).starts_with("Bypass ")) out.numbers_[c.name] = c.initial;
    if (off.count("Stock")) {  // Stock 0: 1.0 reads an empty profile, so the resolved profile.* keys go too
        std::erase_if(out.numbers_, [](const auto& kv) { return kv.first.starts_with("profile."); });
        std::erase_if(out.texts_, [](const auto& kv) { return kv.first.starts_with("profile."); });
    }
    return out;
}

bool Settings::isDefault() const {
    for (const auto& [k, v] : numbers_)
        if (findControl(k) && v != defaultValue(k)) return false;
    return true;
}

std::string Settings::text(const std::string& key, const std::string& fallback) const {
    auto it = texts_.find(key);
    return it == texts_.end() ? fallback : it->second;
}
