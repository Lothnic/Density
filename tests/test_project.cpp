// api/project.h and api/keyframes.h against 1.0 projects.py, keyframes.py and main.Desk
// (test_projects.py, test_keyframes.py; references from tools/ref_project.py).
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include "check.h"
#include "project.h"

using nlohmann::json;

static std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}
static void spill(const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; }
static std::string replaced(std::string s, const std::string& from, const std::string& to) {
    for (size_t i = 0; (i = s.find(from, i)) != std::string::npos; i += to.size()) s.replace(i, from.size(), to);
    return s;
}
static std::string error(const std::function<void()>& f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}
static unsigned mode(const fs::path& p) {
    struct stat st;
    CHECK(stat(p.c_str(), &st) == 0);
    return st.st_mode & 0777;
}

// What 1.0 Desk.load shows for a project: grade at the trim start, keyframes, trim.
struct Loaded {
    Settings settings;
    Keyframes keyframes;
    std::array<double, 2> range;
};
static Loaded load(const fs::path& path, const std::vector<Stock>& stocks, double duration) {
    Project p = readProject(path);
    CHECK(locate(p, path));
    auto r = resolveRange(p, duration);
    return {evaluate(resolveGrade(p, stocks), p.keyframes, r[0]), p.keyframes, r};
}

static void keyframeTests(const json& ref) {
    std::puts("keyframes");
    Keyframes kf{{"Exposure", {{0, 0, Easing::Linear}, {2, 20, Easing::EaseInOut}, {4, 0, Easing::Hold}, {5, 30, Easing::Linear}}}};
    auto v = [&](double t) { return keyValue(kf["Exposure"], t); };
    CHECK(v(-1) == 0 && v(0) == 0 && v(1) == 10 && v(2) == 20 && v(3) == 10 && v(3.5) == int(std::nearbyint(20 * (1 - .84375))) &&
          v(4.5) == 0 && v(5) == 30 && v(9) == 30);
    CHECK(v(2.5) > 15 && v(2.5) == int(std::nearbyint(20 - 20 * (.25 * .25 * (3 - .5)))));
    Settings base;
    Settings snap = evaluate(base, kf, 1);
    CHECK(snap.integer("Exposure") == 10 && base.integer("Exposure") == 0 && evaluate(base, {}, 3).numbers() == base.numbers());

    Keyframes k;
    toggleKey(k, "Grain", 1.5, 10);
    putKey(k, "Grain", .5, 40);
    putKey(k, "Grain", 1.5004, 20);
    CHECK((k == Keyframes{{"Grain", {{.5, 40, Easing::Linear}, {1.5, 20, Easing::Linear}}}}));
    cycleEasing(k, "Grain", .5);
    cycleEasing(k, "Grain", .5);
    CHECK(k["Grain"][0].easing == Easing::Hold);
    putKey(k, "Grain", .5, 41, Easing::EaseInOut);
    CHECK(k["Grain"][0].easing == Easing::EaseInOut && k["Grain"][0].value == 41 && keyTimes(k) == std::vector<double>({.5, 1.5}));
    putKey(k, "Grain", 1.5, 21);  // easing kept
    CHECK(k["Grain"][1].easing == Easing::Linear && k["Grain"][1].value == 21 && keyAt(k["Grain"], 1.2) == -1);
    toggleKey(k, "Grain", .5, 0);
    toggleKey(k, "Grain", 1.5, 0);
    CHECK(k.empty());
    cycleEasing(k, "Grain", 0);  // no track: nothing
    CHECK(k.empty() && keyTimes(k).empty());

    CHECK(cleanKeyframes({}).empty());
    CHECK((cleanKeyframes({{"Grain", {{3, 5, Easing::Hold}, {1, 9, Easing::Linear}}}}) ==
           Keyframes{{"Grain", {{1, 9, Easing::Linear}, {3, 5, Easing::Hold}}}}));
    for (Keyframes bad : {Keyframes{{"Stock", {{0, 1, Easing::Linear}}}}, Keyframes{{"Grain", {{0, 500, Easing::Linear}}}},
                          Keyframes{{"Grain", {{-1, 1, Easing::Linear}}}}, Keyframes{{"Grain", {{1e6, 1, Easing::Linear}}}}})
        CHECK(!error([&] { cleanKeyframes(bad); }).empty());
    CHECK(error([&] { cleanKeyframes({{"Stock", {}}}); }) == "Invalid keyframes for 'Stock'");

    // keyframes.numeric
    std::vector<std::string> numeric;
    for (const Control& c : controls())
        if (keyable(c.name)) numeric.push_back(c.name);
    std::sort(numeric.begin(), numeric.end());
    CHECK(numeric == ref["numeric"].get<std::vector<std::string>>());

    // keyframes.value on a dense grid, every easing and segment.
    Track track;
    for (const json& r : ref["track"])
        track.push_back({r[0], r[1], r[2] == "linear" ? Easing::Linear : r[2] == "hold" ? Easing::Hold : Easing::EaseInOut});
    for (size_t i = 0; i < ref["times"].size(); ++i) CHECK(keyValue(track, ref["times"][i]) == ref["values"][i].get<int>());

    // keyframes.clean: rounding (999999.9999 passes the check, then rounds to 1e6, as 1.0), order, empty tracks.
    Keyframes in;
    for (const auto& [name, rows] : ref["clean_in"].items())
        for (const json& r : rows)
            in[name].push_back({r[0], r[1], r[2] == "linear" ? Easing::Linear : r[2] == "hold" ? Easing::Hold : Easing::EaseInOut});
    Keyframes out = cleanKeyframes(in);
    CHECK(out.size() == ref["clean_out"].size());
    for (const auto& [name, rows] : ref["clean_out"].items()) {
        CHECK(out[name].size() == rows.size());
        for (size_t i = 0; i < rows.size(); ++i)
            CHECK(out[name][i].time == rows[i][0].get<double>() && out[name][i].value == rows[i][1].get<int>() &&
                  easingName(out[name][i].easing) == rows[i][2].get<std::string>());
    }
}

int main() {
    const json ref = json::parse(slurp("tests/ref/project/loads.json"));
    keyframeTests(ref["keyframes"]);
    const auto stocks = loadStocks(".", "/nonexistent");
    const fs::path tmp = fs::canonical(fs::temp_directory_path()) / ("lumen_project_" + std::to_string(getpid()));
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    setenv("LUMEN_RECOVERY_DIR", (tmp / "recovery").c_str(), 1);

    std::puts("fingerprint");
    {
        const fs::path big = tmp / "big.bin";
        std::string bytes(3 << 20, 0);
        std::mt19937 rng(5);
        for (char& c : bytes) c = char(rng());
        spill(big, bytes);
        const Fingerprint f = fingerprint(big);
        bytes[(1 << 20) + 5] ^= 1;  // middle bytes are not hashed
        spill(big, bytes);
        CHECK(fingerprint(big) == f && f.size == 3 << 20 && f.sha256.size() == 64);
        bytes.back() ^= 1;
        spill(big, bytes);
        CHECK(!(fingerprint(big) == f));
        spill(big, "abc");  // below 2 MiB the windows overlap: one hash of the whole file
        CHECK(fingerprint(big).sha256 == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    std::puts("1.0 projects: read, resolve, byte round trip");
    for (const char* c : {"photo", "video"}) {
        fs::copy("tests/ref/project/" + std::string(c), tmp / c);
        for (const auto& e : fs::directory_iterator(tmp / c))
            if (e.path().extension() == ".lumen") spill(e.path(), replaced(slurp(e.path()), "@DIR@", (tmp / c).string()));
    }
    for (const auto& [name, want] : ref["expect"].items()) {
        const fs::path path = tmp / name;
        Loaded got = load(path, stocks, name.starts_with("video") ? 1.0 : 0.0);
        std::printf("  %s\n", name.c_str());
        for (const auto& [k, v] : want["settings"].items()) CHECK(got.settings.number(k) == v.get<double>());
        CHECK(got.settings.numbers().size() == want["settings"].size());
        CHECK(got.range[0] == want["range"][0].get<double>() && got.range[1] == want["range"][1].get<double>());
        CHECK(got.keyframes.size() == want["keyframes"].size());
        for (const auto& [k, rows] : want["keyframes"].items())
            for (size_t i = 0; i < rows.size(); ++i)
                CHECK(got.keyframes[k][i].time == rows[i][0].get<double>() && got.keyframes[k][i].value == rows[i][1].get<int>() &&
                      easingName(got.keyframes[k][i].easing) == rows[i][2].get<std::string>());
    }
    // v5 files 1.0 wrote come back byte for byte (keys.lumen holds a fresh clip's int time 0, which
    // 1.0 itself rewrites as 0.0 once loaded: resaved.lumen).
    for (const char* name : {"photo/edit.lumen", "photo/unicode.lumen", "video/resaved.lumen"}) {
        const fs::path path = tmp / name;
        const std::string before = slurp(path);
        saveProject(path, readProject(path));
        CHECK(slurp(path) == before);
    }
    for (const char* name : {"photo/snapshot-unsaved.lumen", "photo/snapshot-saved.lumen"}) {
        const Project p = readProject(tmp / name);
        CHECK(std::string(name).ends_with("unsaved.lumen") ? !p.project : p.project == (tmp / "photo/edit.lumen").string());
        const fs::path out = writeSnapshot([&](const fs::path& at) {
            Project q = p;
            q.media = mediaRef(*p.media.absolute, at);
            return q;
        });
        CHECK(slurp(out) == slurp(tmp / name));
    }
    fs::remove_all(tmp / "recovery");
    {
        const Project v4 = readProject(tmp / "photo/v4.lumen");
        CHECK(!v4.media.relative && v4.media.absolute == (tmp / "photo/in.png").string() && !v4.media.print && v4.version == 5);
        CHECK(v4.keyframes.empty() && v4.range && !v4.project);
        const Project keys = readProject(tmp / "video/keys.lumen");
        CHECK(keys.keyframes == readProject(tmp / "video/resaved.lumen").keyframes);
        // A save of the migrated project is a v5 that records the media both ways.
        saveProject(tmp / "photo/v4-saved.lumen", v4);
        const json d = json::parse(slurp(tmp / "photo/v4-saved.lumen"));
        CHECK(d["version"] == 5 && d["media"]["relative"] == "in.png" && d["media"]["sha256"].get<std::string>().size() == 64);
        CHECK(error([&] { saveProject(tmp / "photo/in.png", v4); }) == "Choose a separate edit file");
    }

    std::puts("1.0 load errors");
    fs::create_directories(tmp / "errors");
    fs::copy(tmp / "photo/in.png", tmp / "errors/in.png");
    for (const json& c : ref["errors"]) {
        const fs::path path = tmp / "errors/bad.lumen";
        spill(path, c["project"].dump());
        const std::string got = error([&] {
            Project p = readProject(path);
            CHECK(locate(p, path));
            resolveGrade(p, stocks);
            resolveRange(p, 0);
        });
        std::printf("  %s\n", got.c_str());
        CHECK(got == c["error"].get<std::string>());
    }
    {  // No stock_id: 1-8 are the first films; 9 was a user's film, never one added since.
        Project p = readProject(tmp / "photo/edit.lumen");
        p.stockId.clear();
        p.settings["Renderer"] = 0;
        p.settings["Stock"] = 8;
        CHECK(resolveGrade(p, stocks).integer("Stock") == 8 && stocks[7].key == "REEL_8" && stocks.size() > 8);
        p.settings["Stock"] = 9;
        CHECK(error([&] { resolveGrade(p, stocks); }) == "Missing custom film identity");
        p.stockId = stocks[8].key;
        CHECK(resolveGrade(p, stocks).integer("Stock") == 9);
    }
    {
        Project p = readProject(tmp / "photo/edit.lumen");
        p.range = std::array<double, 2>{.5, .2};
        CHECK(error([&] { resolveRange(p, 1); }) == "Invalid trim range");
        p.range = std::array<double, 2>{0, 1.0009};
        CHECK(resolveRange(p, 1)[1] == 1.0009 && resolveRange(p, 0)[1] == 1.0009);  // photos: no check
    }

    std::puts("relative/absolute resolve, relink check");
    {
        fs::copy(tmp / "photo", tmp / "moved", fs::copy_options::recursive);
        Project p = readProject(tmp / "photo/edit.lumen");
        CHECK(locate(p, tmp / "moved/edit.lumen") == tmp / "moved/in.png");  // moved together: relative wins
        fs::copy(tmp / "photo/edit.lumen", tmp / "alone.lumen");
        CHECK(locate(p, tmp / "alone.lumen") == tmp / "photo/in.png");  // project alone: absolute
        fs::rename(tmp / "photo/in.png", tmp / "photo/renamed.png");
        CHECK(!locate(p, tmp / "alone.lumen"));
        CHECK(matches(p.media, tmp / "photo/renamed.png") && !matches(p.media, tmp / "photo/edit.lumen"));
        CHECK(matches(MediaRef{}, tmp / "photo/edit.lumen"));  // no fingerprint: no check
        // Relinked: the next save records the new file.
        p.media = mediaRef(tmp / "photo/renamed.png", tmp / "photo/edit.lumen");
        CHECK(p.media.relative == "renamed.png" && p.media.print);
        CHECK(!mediaRef(tmp / "gone.png", tmp / "perm.lumen").print);  // unreachable media still saves
        CHECK(mediaRef(tmp / "photo/renamed.png", tmp / "recovery/x.lumen").relative == "../photo/renamed.png");
        // An unreadable media folder (EACCES, or a share returning EIO) must not throw: autosave
        // runs from a timer, and 1.0's Path.resolve() is non-strict.
        fs::permissions(tmp / "photo", fs::perms::none);
        CHECK(mediaRef(tmp / "photo/renamed.png", tmp / "perm.lumen").absolute == (tmp / "photo/renamed.png").string());
        fs::permissions(tmp / "photo", fs::perms::owner_all);
        fs::rename(tmp / "photo/renamed.png", tmp / "photo/in.png");
    }

    std::puts("atomic write");
    {
        const fs::path t = tmp / "perm.lumen";
        spill(t, "{}");
        chmod(t.c_str(), 0664);
        writeAtomic(t, "{\"a\": 1}");
        CHECK(mode(t) == 0664 && slurp(t) == "{\"a\": 1}");
        writeAtomic(tmp / "new.lumen", "x");
        CHECK(mode(tmp / "new.lumen") == 0600);  // NamedTemporaryFile's mode, as 1.0
        fs::create_symlink("perm.lumen", tmp / "link.lumen");
        writeAtomic(tmp / "link.lumen", "via link");
        CHECK(fs::is_symlink(tmp / "link.lumen") && slurp(t) == "via link" && mode(t) == 0664);
        for (const auto& e : fs::directory_iterator(tmp)) CHECK(!e.path().filename().string().starts_with("."));
        CHECK(!error([&] { writeAtomic(tmp / "nodir/x.lumen", "x"); }).empty());
    }

    std::puts("autosave and recovery");
    {
        setenv("LUMEN_AUTOSAVE", "0", 1);
        CHECK(Autosave::interval() == 0);
        unsetenv("LUMEN_AUTOSAVE");
        CHECK(Autosave::interval() == 60);
        Project now = readProject(tmp / "photo/edit.lumen");
        now.project = (tmp / "photo/edit.lumen").string();
        Autosave a;
        CHECK(a.dirty(now));  // nothing marked yet
        a.mark(&now);
        CHECK(!a.dirty(now) && !a.tick(now) && snapshots().empty() && !pendingSnapshot());
        for (int i = 0; i < 7; ++i) {
            now.settings["Exposure"] = i + 1;
            CHECK(a.dirty(now) && a.tick(now));
            CHECK(!a.tick(now));  // same state twice: one snapshot
        }
        auto snaps = snapshots();
        CHECK(snaps.size() == recoveryKeep && pendingSnapshot() == snaps.back());
        const Project rec = readProject(snaps.back());
        CHECK(rec.project == now.project && rec.settings["Exposure"] == 7 && rec.media.relative == "../photo/in.png");
        CHECK(resolveGrade(rec, stocks).integer("Exposure") == 7);
        // Keyframed values follow the playhead: scrubbing is not an edit, a keyframe change is.
        now.keyframes = {{"Exposure", {{0, 7, Easing::Linear}, {1, 9, Easing::Linear}}}};
        a.mark(&now);
        now.settings["Exposure"] = 8;
        CHECK(!a.dirty(now));
        putKey(now.keyframes, "Exposure", .5, 3);
        CHECK(a.dirty(now));
        a.mark(nullptr);  // restored or relinked edit
        CHECK(a.dirty(readProject(tmp / "photo/edit.lumen")));
        // Restore prompt handled: nothing pending until the next snapshot; saving marks handled too.
        markHandled(std::stoll(snaps.back().stem().string()));
        CHECK(!pendingSnapshot() && handledStamp() == std::stoll(snaps.back().stem().string()));
        CHECK(a.tick(now) && pendingSnapshot());
        markHandled();
        CHECK(!pendingSnapshot() && snapshots().size() == recoveryKeep);
        // A failed restore sets the snapshot aside, out of pruning.
        now.settings["Exposure"] = 5;
        a.mark(nullptr);
        const fs::path snap = *a.tick(now);
        CHECK(pendingSnapshot() == snap);
        const fs::path kept = keepSnapshot(snap);
        CHECK(kept.filename() == "kept-" + snap.filename().string() && fs::exists(kept) && pendingSnapshot() != snap);
        for (int i = 0; i < 6; ++i) now.settings["Grain"] = 20 + i, a.tick(now);  // Exposure is keyframed
        CHECK(fs::exists(kept) && snapshots().size() == recoveryKeep);
        spill(recoveryDir() / "handled", "junk");
        CHECK(handledStamp() == 0);
        unsetenv("LUMEN_RECOVERY_DIR");
        setenv("XDG_DATA_HOME", "/data", 1);
        CHECK(recoveryDir() == fs::path("/data/LumenDesk/recovery"));
    }

    std::puts("undo/redo of settings and keyframes");
    {
        History h;
        Edit e{Settings().with("Exposure", 15), {{"Exposure", {{0, 15, Easing::Linear}}}}};
        h.remember(e);
        Edit cur{Settings().with("Exposure", -10), {{"Exposure", {{0, -10, Easing::Linear}}}}};
        auto back = h.undo(cur);
        CHECK(back && back->settings.integer("Exposure") == 15 && back->keyframes == e.keyframes && h.canRedo() && !h.canUndo());
        auto fwd = h.redo(*back);
        CHECK(fwd && fwd->keyframes == cur.keyframes && h.canUndo() && !h.canRedo() && !h.redo(*fwd));
        h.undo(*fwd);
        h.remember(*back);  // a new edit clears redo
        CHECK(!h.canRedo());
        h.clear();
        CHECK(!h.undo(cur));
        for (int i = 0; i < 100; ++i) h.remember({Settings().with("Grain", i), {}});
        int steps = 0;
        Edit last = cur;
        while (auto u = h.undo(last)) last = *u, ++steps;
        CHECK(steps == 80 && last.settings.integer("Grain") == 20);
    }
    // A document nested 200000 deep is a parse error, not a stack overflow (1.0: RecursionError).
    {
        const fs::path deep = tmp / "deep.lumen";
        spill(deep, R"({"version": 5, "settings": {"x": )" + std::string(200000, '[') + std::string(200000, ']') + "}}");
        bool threw = false;
        try {
            readProject(deep);
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("nested too deeply") != std::string::npos;
        }
        CHECK(threw);
    }
    fs::remove_all(tmp);
    std::puts("PASS project");
}
