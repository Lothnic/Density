#include "grade.h"
#include "json.h"
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <nlohmann/json.hpp>
#include "image.h"
#include "stocks_user.h"
#include "workspaces.h"
#include "tone.h"

using std::string;
using Look = std::map<string, double>;

// engine.looks after 'Clean' (the stock labels follow from the registry).
static const std::vector<std::pair<const char*, Look>> looks = {
    {"Amber 200", {{"Warmth", 26}, {"Contrast", 14}, {"Shadows", 12}, {"Saturation", 12}, {"Grain", 26}, {"Size", 3}, {"Chroma", 15}, {"Halation", 24}, {"Fade", 9}}},
    {"Blue hour 800", {{"Warmth", -32}, {"Contrast", 25}, {"Shadows", 15}, {"Highlights", -18}, {"Grain", 45}, {"Size", 5}, {"Chroma", 32}, {"Halation", 60}, {"Bloom", 22}, {"Vignette", 24}}},
    {"Soft portrait", {{"Warmth", 13}, {"Saturation", -17}, {"Contrast", -8}, {"Fade", 15}, {"Bloom", 27}, {"Grain", 17}, {"Size", 2}}},
    {"Ink 400", {{"Saturation", -100}, {"Contrast", 42}, {"Grain", 39}, {"Size", 4}, {"Shadows", -9}, {"Vignette", 22}}},
    {"Coastal slide", {{"Saturation", 40}, {"Contrast", 32}, {"Warmth", -8}, {"Grain", 12}, {"Highlights", -15}}},
    {"Home movie", {{"Warmth", 32}, {"Fade", 28}, {"Grain", 50}, {"Size", 6}, {"Chroma", 27}, {"Weave", 37}, {"Flicker", 44}, {"Dust", 40}, {"Bloom", 27}, {"Vignette", 48}}},
};
static const char* curveChannels[] = {"Master", "Red", "Green", "Blue"};
static const int anchors[] = {64, 128, 192};
static const char* hslBands[] = {"Red", "Orange", "Yellow", "Green", "Aqua", "Blue", "Purple", "Magenta"};
// frames._specs: the frame styles each control applies to.
static const std::map<string, string> frameModes = {
    {"Frame border", "1234"}, {"Frame corners", "1234"}, {"Gate softness", "123"}, {"Gate roughness", "123"},
    {"Gate glow", "123"}, {"Hole glow", "23"}, {"Hole warmth", "23"}, {"Gate flicker", "3"}, {"Gate leaks", "3"},
    {"Instant texture", "4"}, {"Instant sheen", "4"}, {"Instant chemistry", "4"}, {"Instant scratches", "4"},
    {"Instant margin", "4"}};

static string curveKey(int channel, int point) {
    return string("Curve ") + curveChannels[channel] + " " + std::to_string(anchors[point]);
}

static string fixed(double v, int decimals) {  // Python f'{v:.Nf}', independent of the C locale
    char buf[64];
    return string(buf, std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, decimals).ptr);
}

static std::vector<string> split(const char* items) {
    std::vector<string> out;
    if (!*items) return out;
    string s = items;
    for (size_t at = 0;;) {
        const size_t bar = s.find('|', at);
        out.push_back(s.substr(at, bar - at));
        if (bar == string::npos) return out;
        at = bar + 1;
    }
}

std::optional<int> parseEntry(const string& key, const string& text) {
    const Control* c = findControl(key);
    if (!c) return std::nullopt;
    string t = text;
    const auto strip = [&] {
        t.erase(0, t.find_first_not_of(" \t\n\r\f\v"));
        t.erase(t.find_last_not_of(" \t\n\r\f\v") + 1);
    };
    strip();
    for (char& ch : t) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    for (;;) {  // rstrip('%×x')
        if (!t.empty() && (t.back() == '%' || t.back() == 'x')) t.pop_back();
        else if (t.ends_with("\xC3\x97")) t.resize(t.size() - 2);
        else break;
    }
    strip();
    if (key == "Grain ISO" && t == "auto") return 0;
    if (!t.empty() && t[0] == '+') t.erase(0, 1);  // float() takes a sign; from_chars only '-'
    double f = 0;
    const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), f);
    if (t.empty() || ec != std::errc() || end != t.data() + t.size() || !std::isfinite(f)) return std::nullopt;
    const double v = key == "Frame border" ? (f - 1) * 100 : f / c->scale;
    return int(std::clamp(std::nearbyint(v), double(c->min), double(c->max)));  // round(): half to even
}

string displayValue(const string& key, int tick) {
    const Control* c = findControl(key);
    if (!c) return std::to_string(tick);
    if (key == "Grain ISO") return tick ? std::to_string(50 * tick) : "Auto";
    if (key == "Exposure" || key == "RAW exposure") return (tick >= 0 ? "+" : "") + fixed(tick / 10., 1);
    if (key == "Mix") return std::to_string(tick) + "%";
    if (key == "Push pull") return tick > 0 ? "+" + std::to_string(tick) : std::to_string(tick);
    if (key == "Frame border") return fixed(1 + tick / 100., 2) + "×";
    if (!c->decimals) return std::to_string(int(tick * c->scale));
    return fixed(tick * c->scale, c->decimals);
}

// 1.0 `p == defaults | look`: every control at the look's value or its default.
static bool same(const Settings& p, const Look& look) {
    for (const Control& c : controls()) {
        const auto it = look.find(c.name);
        if (p.number(c.name) != (it == look.end() ? c.initial : it->second)) return false;
    }
    return true;
}

static Settings withLook(const Look& look) {
    std::map<string, double> n(look.begin(), look.end());
    return Settings(n);
}

std::vector<Stock>& appStocks() {
    static std::vector<Stock> stocks = loadStocks(shareDir(), profileDir());
    return stocks;
}

GradeModel::GradeModel(QObject* parent) : QObject(parent), stocks_(appStocks()) {
    // main.Desk.demo: Clean, then the Harvest 200 stock, then physical grain.
    preset("Clean");
    preset("Harvest 200");
    for (auto [k, v] : {std::pair{"Physical", 1}, {"Chroma", 35}, {"Size", 4}, {"Seed", 42}}) set(k, v);
    history_.clear();
    sync();
}

Settings GradeModel::graded() const {
    std::lock_guard g(lock_);
    return graded_;
}

QVariantMap GradeModel::map() const { return toVariant(p_); }

void GradeModel::applyMap(const QVariantMap& m) {
    const Settings in = fromVariant(m);
    Settings g;
    for (const Control& c : controls()) g = g.with(c.name, in.integer(c.name));  // controls only, not profile.*
    apply(g);
}

Settings GradeModel::gradedAt(double t) const {
    std::lock_guard g(lock_);
    return evaluate(graded_, keysShared_, t);  // menus (Stock) are never keyed, so profile.* stay valid
}

void GradeModel::load(const Settings& p, const Keyframes& kf) {
    kf_ = kf;
    p_ = evaluate(p, kf_, now());
    history_.clear();
    sync();
}

void GradeModel::sync() {
    // Any edit of a keyframed setting keys it at the playhead (main.Desk.sync).
    const double t = now();
    for (auto& [k, keys] : kf_)
        if (value(QString::fromStdString(k)) != keyValue(keys, t)) putKey(kf_, k, t, value(QString::fromStdString(k)));
    {
        std::lock_guard g(lock_);
        graded_ = withStock(p_, stocks_);
        keysShared_ = kf_;
    }
    ++revision_;
    emit changed();
}

void GradeModel::setTime(double t) {
    time_ = t;
    p_ = evaluate(p_, kf_, now());
    sync();
}
void GradeModel::setVideo(bool v) {
    video_ = v;
    p_ = evaluate(p_, kf_, now());
    sync();
}
void GradeModel::setRaw(bool v) {
    raw_ = v;
    sync();
}

const Stock* GradeModel::stock() const {
    const int i = p_.integer("Stock");
    return i > 0 && i <= int(stocks_.size()) ? &stocks_[size_t(i) - 1] : nullptr;
}

int GradeModel::stockIndex(const string& key) const {
    for (size_t i = 0; i < stocks_.size(); ++i)
        if (stocks_[i].key == key) return int(i) + 1;
    return 0;
}

QVariantMap GradeModel::control(const QString& k) const {
    const Control* c = findControl(k.toStdString());
    if (!c) return {};
    QStringList choices;
    for (const auto& s : split(c->choices)) choices << QString::fromStdString(s);
    return {{"name", c->name}, {"label", QString::fromUtf8(c->label)}, {"min", c->min}, {"max", c->max}, {"initial", c->initial},
            {"scale", c->scale}, {"unit", QString::fromUtf8(c->unit)}, {"decimals", c->decimals}, {"choices", choices}};
}

QStringList GradeModel::names(const QString& panel, const QString& module) const {
    QStringList out;
    for (const Control& c : controls())
        if (panel == c.panel && (module == "*" || module == c.module)) out << c.name;
    return out;
}

int GradeModel::menuIndex(const QString& k) const {
    if (k == "Physical" && p_.integer("Renderer") == 1) return 1;  // the physical renderer always has physical grain
    return value(k);
}

QString GradeModel::display(const QString& k) const { return QString::fromStdString(displayValue(k.toStdString(), value(k))); }

bool GradeModel::shown(const QString& k) const {
    const int r = p_.integer("Renderer"), output = p_.integer("Output");
    if (k == "group:tube") return r == 2;
    if (k == "group:filmcontrols") return r != 2;
    if (k == "group:gold") return r == 1;
    if (k == "group:instant") return r != 1;
    if (k == "group:cinema") return output == 1;
    if (k == "group:darkroom") return output == 2;
    if (k == "group:scan") return output >= 3;
    if (k == "group:diffusion") return p_.integer("Filter") > 0;
    if (k == "group:raw") return raw_;
    if (k == "group:frameHint") return p_.integer("Frame style") > 0;
    const auto it = frameModes.find(k.toStdString());
    return it == frameModes.end() || it->second.find(char('0' + p_.integer("Frame style"))) != string::npos;
}

bool GradeModel::enabled(const QString& k) const {
    const bool sim = p_.integer("Renderer") == 1;
    const Stock* r = stock();
    if (k.startsWith("module:")) return p_.integer("Renderer") != 2 || k == "module:Stock";
    if (k == "Size" && sim && p_.integer("Discrete sites") >= 2) return false;
    if (k == "Physical" || k == "Grain ISO" || k == "Chroma") return !sim;
    if (k == "Camera") return !(r && r->custom);
    if (k == "Mix") return r;
    if (k == "Character") return !(r && r->bw);
    return true;
}

QString GradeModel::info(const QString& which) const {
    const Control* filter = findControl("Filter");
    const Control* outputs = findControl("Output");
    const int f = p_.integer("Filter"), mode = p_.integer("Output"), years = p_.integer("Years");
    if (which == "stock") {
        if (p_.integer("Renderer") == 1) return "Gold 200  ·  31 wavelengths  ·  16 grain classes per layer";
        const Stock* r = stock();
        if (!r) return "No film yet. Pick one from Films on the left.";
        return QString::fromStdString(r->category + "  ·  ISO " + std::to_string(r->iso));
    }
    if (which == "stockSource") return stock() ? QString::fromStdString(stock()->source) : QString();
    if (which == "summary")
        return QString::fromStdString("Age       " + std::to_string(years) + " yr\nDiffuse   " + split(filter->choices)[size_t(f)] +
                                      "\nPrint     " + split(outputs->choices)[size_t(mode)]);
    if (which == "age") {
        if (!years) return "FRESH   /   Drag right to age the roll";
        const double damage = (p_.number("Texture") + p_.number("Mottle") + p_.number("Edge Fog")) / 60;
        return QString::fromStdString(std::to_string(years) + " YEARS    /    DAMAGE " + fixed(damage * 100, 0) +
                                      "%    /    ROLL " + std::to_string(p_.integer("Roll") + 1));
    }
    if (which == "correction") return QString("Lab correction   ·   ") + (p_.integer("Lab correction") ? "On" : "Off");
    if (which == "filter") {
        static const char* text[] = {"No diffusion filter.", "Soft scatter and a broad glow.",
                                     "Highlight-weighted glow preserves darker areas.", "Fine glints with three scatter scales.",
                                     "Broad, low-contrast diffusion.", "Three scales of subtle highlight scatter."};
        return text[f];
    }
    if (which == "output") {
        static const char* text[] = {"No additional print or scanner treatment.", "Use a colour negative for a conventional print.",
                                     "Grade, paper colour and split toning.", "Minilab scan with cool shadows.",
                                     "Warm optical paper response.", "Cool illumination in highlights.",
                                     "Projection colour and highlight flare."};
        return text[mode];
    }
    return {};
}

void GradeModel::remember() { history_.remember({p_, kf_}); }
void GradeModel::apply(const Settings& p) {
    remember();
    p_ = p;
    sync();
}

void GradeModel::adjust(const QString& k, int v, bool dragging) {
    if (v == value(k)) return;
    if (!dragging) remember();
    set(k.toStdString(), v);
    sync();
}

bool GradeModel::goldStock() const {
    const Stock* r = stock();
    return r && r->key == "GOLD_200";
}

void GradeModel::toGold() {
    if (goldStock()) return;
    set("Stock", stockIndex("GOLD_200"));
    for (auto [key, x] : {std::pair{"Grain", 32}, {"Size", 4}, {"Halation", 15}, {"Mix", 100}}) set(key, x);
}

void GradeModel::choice(const QString& k, int v) {
    remember();
    if (k == "Renderer" && v == 1) toGold();
    set(k.toStdString(), v);
    sync();
}

void GradeModel::toEveryCrystal() {
    if (goldStock() && value("Renderer") == 1 && value("Discrete sites") == 3 && value("Grain") > 0 && !value("Bypass Stock")) return;
    remember();
    toGold();
    set("Renderer", 1);
    set("Discrete sites", 3);
    set("Bypass Stock", 0);
    if (!value("Grain")) set("Grain", 100);
    sync();
}

void GradeModel::entry(const QString& k, const QString& text) {
    const int now = value(k), v = parseEntry(k.toStdString(), text.toStdString()).value_or(now);
    if (v != now) {
        remember();
        set(k.toStdString(), v);
    }
    sync();
}

bool GradeModel::edited(const QString& module) const {
    for (const Control& c : controls())
        if (module == c.module && !string(c.name).starts_with("Bypass ") && p_.integer(c.name) != c.initial) return true;
    return false;
}

void GradeModel::reset(const QString& module) {
    remember();
    for (const Control& c : controls())
        if (module == c.module && !string(c.name).starts_with("Bypass ")) set(c.name, c.initial);
    set("Bypass " + module.toStdString(), 0);
    sync();
    emit notice("Section reset. Ctrl+Z brings it back.");
}

// engine.stock_recipe
static Look stockRecipe(const Stock& r, int index) {
    if (r.custom)
        return {{"Stock", double(index)}, {"Camera", 0}, {"Grain", r.kind == "creative" ? 0. : 32.}, {"Size", 4}, {"Chroma", 0},
                {"Halation", 0}, {"Bloom", 0}, {"Physical", double(r.kind != "creative")}};
    return {{"Stock", double(index)}, {"Grain", 32}, {"Size", 4}, {"Chroma", 0},
            {"Halation", std::nearbyint(std::min(100., r.strength * 60))}, {"Bloom", std::nearbyint(100 * r.bloom)}};
}

Settings GradeModel::picked(int index) const {
    Settings p = p_;
    const auto put = [&](const string& k, double v) { p = p.with(k, v); };
    const Stock& r = stocks_[size_t(index) - 1];
    const Look recipe = stockRecipe(r, index);
    if (r.key != "GOLD_200") put("Renderer", 0);
    if (same(p, {}) || same(p, {{"Stock", p.number("Stock")}, {"Camera", 0}})) return withLook(recipe);
    // Preserve independent Film modules, light and colour adjustments.
    if (!p.integer("Stock") && p.integer("Grain") == 0 && p.integer("Size") == 1) {
        put("Grain", 32);
        put("Size", 4);
    }
    const bool oldCustom = stock() && stock()->key.starts_with("USER_");
    for (const char* k : {"Stock", "Bloom", "Halation"})
        if (recipe.count(k)) put(k, recipe.at(k));
    if (recipe.count("Camera")) put("Camera", 0);
    else if (oldCustom) put("Camera", defaultValue("Camera"));
    return p;
}

Settings GradeModel::withFilm(int index) const {
    const bool film = index > 0 && index <= int(stocks_.size());
    Settings p = film ? picked(index) : p_;
    if (film) {  // a film chosen by eye must show: leave the tube process and turn the module on
        if (p.integer("Renderer") == 2) p = p.with("Renderer", 0);
        return p.with("Bypass Stock", 0);
    }
    // No film: take back what picking one brings (stockRecipe), keep every other adjustment.
    p = p.with("Renderer", 0);
    if (!p.integer("Stock")) return p;
    for (const char* k : {"Stock", "Bloom", "Halation"}) p = p.with(k, defaultValue(k));
    if (p.integer("Grain") == 32 && p.integer("Size") == 4)
        p = p.with("Grain", defaultValue("Grain")).with("Size", defaultValue("Size"));
    return p;
}

void GradeModel::film(int index) {
    const Settings p = withFilm(index);
    if (std::ranges::any_of(controls(), [&](const Control& c) { return p.integer(c.name) != p_.integer(c.name); })) apply(p);
}

void GradeModel::preset(const QString& name) {
    const string n = name.toStdString() == "Kodak Gold 200" ? "Harvest 200" : name.toStdString();  // stocks.aliases
    int index = 0;
    for (size_t i = 0; i < stocks_.size(); ++i)
        if (stocks_[i].name == n) index = int(i) + 1;
    if (index) {
        remember();
        p_ = picked(index);
    } else if (n == "Clean") {
        remember();
        p_ = Settings();
        emit notice("Everything reset. Ctrl+Z brings it back.");
    } else {
        const auto it = std::find_if(looks.begin(), looks.end(), [&](const auto& l) { return n == l.first; });
        if (it == looks.end()) return sync();
        remember();
        p_ = withLook(it->second);
    }
    sync();
}

QVariantList GradeModel::presets() const {
    QVariantList out;
    const auto item = [&](const string& name, const string& status = {}, bool enabled = true) {
        out << QVariantMap{{"name", QString::fromStdString(name)}, {"status", QString::fromStdString(status)},
                           {"separator", false}, {"enabled", enabled}};
    };
    const auto separator = [&] { out << QVariantMap{{"name", ""}, {"status", ""}, {"separator", true}, {"enabled", false}}; };
    item("Clean");
    for (bool custom : {false, true}) {
        bool first = true;
        for (const auto& s : stocks_)
            if (s.custom == custom) {
                if (std::exchange(first, false)) separator();
                item(s.name, s.status);  // formats.status
            }
    }
    separator();
    for (const auto& [name, look] : looks) item(name);
    item("Custom", {}, false);
    return out;
}

QString GradeModel::presetName() const {
    if (const Stock* r = stock()) return QString::fromStdString(r->name);
    if (same(p_, {})) return "Clean";
    for (const auto& [name, look] : looks)
        if (same(p_, look)) return name;
    return "Custom";
}

void GradeModel::isolate() {
    if (!p_.integer("Stock")) return emit message("Choose a named stock first");
    remember();
    p_ = Settings({{"Stock", p_.number("Stock")}, {"Camera", 0}});
    sync();
}

void GradeModel::agePad(int years, int damage, bool record) {
    if (record) remember();
    set("Years", std::clamp(years, 0, 50));
    for (const char* k : {"Texture", "Mottle", "Edge Fog"}) set(k, std::clamp(damage, 0, 20));
    sync();
}

QString GradeModel::difference(const Settings& from, const Settings& to) const {
    std::vector<const Control*> d;
    for (const Control& c : controls())
        if (from.integer(c.name) != to.integer(c.name)) d.push_back(&c);
    const auto film = [&](const Settings& s) {
        const int i = s.integer("Stock");
        return i > 0 && i <= int(stocks_.size()) ? QString::fromStdString(stocks_[size_t(i) - 1].name) : QStringLiteral("No film");
    };
    if (from.integer("Stock") != to.integer("Stock")) return QStringLiteral("film: %1 → %2").arg(film(from), film(to));
    if (d.empty()) return QStringLiteral("keyframe change");
    if (d.size() > 1) return QStringLiteral("%1 settings").arg(d.size());
    const string k = d[0]->name;
    if (k.starts_with("Bypass ")) return QString::fromStdString(k.substr(7)) + (to.integer(k) ? " turned off" : " turned on");
    const QString label = k == "Renderer" ? "Process" : QString::fromUtf8(d[0]->label);  // ControlRow's plainer name
    if (*d[0]->choices) return label;
    return QStringLiteral("%1: %2 → %3").arg(label, QString::fromStdString(displayValue(k, from.integer(k))),
                                             QString::fromStdString(displayValue(k, to.integer(k))));
}

void GradeModel::undo() {
    if (auto e = history_.undo({p_, kf_})) {
        const Settings before = p_;
        kf_ = e->keyframes;
        p_ = evaluate(e->settings, kf_, now());
        sync();
        emit notice("Undid " + difference(before, p_));
    }
}

void GradeModel::redo() {
    if (auto e = history_.redo({p_, kf_})) {
        const Settings before = p_;
        kf_ = e->keyframes;
        p_ = evaluate(e->settings, kf_, now());
        sync();
        emit notice("Redid " + difference(before, p_));
    }
}

QVariantList GradeModel::curve(int channel) const {
    // curves._table of the channel's own offsets, sampled at the 256 levels (core curves() on a ramp).
    Image ramp(256, 1);
    for (int i = 0; i < 256; ++i) ramp.data[size_t(i) * 3] = ramp.data[size_t(i) * 3 + 1] = ramp.data[size_t(i) * 3 + 2] = i / 255.f;
    std::map<string, double> n;
    for (int point = 0; point < 3; ++point) n[curveKey(0, point)] = p_.number(curveKey(channel, point));
    curves(ramp, Settings(n));
    QVariantList out;
    for (int i = 0; i < 256; ++i) out << double(ramp.data[size_t(i) * 3]);
    return out;
}

int GradeModel::curveLevel(int channel, int point) const { return anchors[point] + p_.integer(curveKey(channel, point)); }

bool GradeModel::setCurve(int channel, int point, int level, bool record) {
    const int v = std::clamp(level, 0, 255) - anchors[point];
    if (v == p_.integer(curveKey(channel, point))) return false;
    if (record) remember();
    set(curveKey(channel, point), v);
    sync();
    return true;
}

void GradeModel::curveReset(int channel) {
    bool any = false;
    for (int point = 0; point < 3; ++point) any |= p_.integer(curveKey(channel, point)) != 0;
    if (!any) return;
    remember();
    for (int point = 0; point < 3; ++point) set(curveKey(channel, point), 0);
    sync();
}

QString GradeModel::curveDetail(int channel, int point) const {
    // f'In {x:3d}   Out {x+v:3d}   /   Drag or use arrows'
    return QString("In %1   Out %2   /   Drag or use arrows").arg(anchors[point], 3).arg(curveLevel(channel, point), 3);
}

void GradeModel::hslReset(int band) {
    const string b = hslBands[band];
    bool any = false;
    for (const char* axis : {" Hue", " Saturation", " Lightness"}) any |= p_.integer(b + axis) != 0;
    if (!any) return;
    remember();
    for (const char* axis : {" Hue", " Saturation", " Lightness"}) set(b + axis, 0);
    sync();
}

int GradeModel::keyState(const QString& k) const {
    const auto it = kf_.find(k.toStdString());
    if (it == kf_.end()) return 0;
    return keyAt(it->second, time_) >= 0 ? 2 : 1;
}

QString GradeModel::keyEasing(const QString& k) const {
    const auto it = kf_.find(k.toStdString());
    const int i = it == kf_.end() ? -1 : keyAt(it->second, time_);
    return i < 0 ? QString() : easingName(it->second[size_t(i)].easing);
}

void GradeModel::keyToggle(const QString& k) {
    remember();
    toggleKey(kf_, k.toStdString(), time_, value(k));
    p_ = evaluate(p_, kf_, now());
    sync();
}

void GradeModel::keyEase(const QString& k) {
    remember();
    cycleEasing(kf_, k.toStdString(), time_);
    sync();
}

QString GradeModel::addProfile(const QString& path, const QString& name, int iso, const QString& kind, double grain,
                               const QString& source) {
    UserStockMeta m;
    m.name = name.trimmed().toStdString();
    m.iso = iso;
    m.kind = kind.toStdString();
    m.grain = grain;
    m.source = source.trimmed().isEmpty() ? "User import" : source.trimmed().toStdString();
    try {
        const auto [key, r] = installStock(path.toStdString(), m, stocks_);
        if (!stockIndex(key)) stocks_.push_back(r);
        preset(QString::fromStdString(r.name));
        emit message("Added local film profile");
        return {};
    } catch (const std::exception& e) {
        const QString text = QString::fromUtf8(e.what()).isEmpty() ? "Unsupported media" : QString::fromUtf8(e.what());
        emit message(text);
        return text;
    }
}

QVariantMap GradeModel::profileFields(const QString& path) const {
    // ' '.join(stem.replace('_', ' ').split())
    QVariantMap out{{"name", QFileInfo(path).completeBaseName().replace('_', ' ').simplified()}, {"kind", "creative"},
                    {"iso", 200}, {"grain", 1.0}, {"source", ""}};
    if (!path.endsWith(".lstock", Qt::CaseInsensitive)) return out;
    QFile f(path);
    if (f.size() > qint64(8 << 20) || !f.open(QIODevice::ReadOnly)) return out;
    // A .lstock carries its own details; its table and status are read again on install.
    nlohmann::json doc;
    try {
        doc = parseJson(f.readAll().toStdString());
    } catch (const nlohmann::json::exception&) {
        return out;
    }
    if (!doc.is_object() || !doc.contains("content") || !doc["content"].is_object()) return out;
    const auto& c = doc["content"];
    if (c.value("name", nlohmann::json()).is_string()) out["name"] = QString::fromStdString(c["name"].get<string>());
    if (c.value("kind", nlohmann::json()).is_string()) out["kind"] = QString::fromStdString(c["kind"].get<string>());
    if (c.value("iso", nlohmann::json()).is_number_integer()) out["iso"] = c["iso"].get<int>();
    if (c.value("grain", nlohmann::json()).is_number()) out["grain"] = c["grain"].get<double>();
    if (c.value("source", nlohmann::json()).is_string()) out["source"] = QString::fromStdString(c["source"].get<string>());
    return out;
}
