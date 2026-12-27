// density-engine: lends this engine's films to Density (CoreDesk/latent/guest.h says what it asks and expects).
//   density-engine films                                         a line for each film: name, tab, what it is for
//   density-engine proof <light> <out> <film>:<stops> ...        all of them, one below the other: RGB, 8 bits
//   density-engine small <photo> <out>                           a small copy of a RAW photo for proofs, to be named instead of <light>. 3: not this photo
//   density-engine pace                                          "pace SECONDS": an estimate for the crystals of a 36 x 24 mm frame on this card. 1: no card
//   density-engine develop <film> <stops> <seed> <photo> <out>   RGB, 8 bits; "size W H", then "rows FROM COUNT" as they come. 3: not this photo
//   density-engine ready <film> <photo>                          opens the photo and starts the card, prints "ready" and waits a minute for a line on stdin,
//                                                                "FILM STOPS SEED OUT"; then as develop. 0 without a picture: nobody asked, or memory is short
//                                                                If the card fails after the first rows, "again" and then rows from the bottom
// <light> is a picture's light: "LIGHT1 width height kelvin most\n", then linear sRGB as floats. Or, a sixth of that and quicker, what
// is made from it here anyway: "LIGHT2 ...\n", then one 16-bit number for each pixel, as lightNumber() in dng.h has them.
#include "dng.h"
#include "engine.h"
#include "stage.h"
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
static volatile std::sig_atomic_t interrupted = 0;
static std::string work;
static int done(int code, const std::string &why = "") { if (!why.empty()) fprintf(stderr, "%s\n", why.c_str()); std::error_code e; if (!work.empty()) fs::remove_all(work, e); return code; }
static std::vector<uint8_t> three(const Picture &p) { std::vector<uint8_t> o(p.px.size() * 3); for (size_t i = 0; i < p.px.size(); i++) memcpy(&o[3 * i], &p.px[i], 3); return o; }
static bool isLight(const std::string &f) { char b[7] = {}; FILE *i = fopen(f.c_str(), "rb"); if (!i) return false; bool ok = fread(b, 1, 6, i) == 6 && (!strcmp(b, "LIGHT1") || !strcmp(b, "LIGHT2")); fclose(i); return ok; }

#ifdef _WIN32
static double freeMegabytes() { MEMORYSTATUSEX m{}; m.dwLength = sizeof m; return GlobalMemoryStatusEx(&m) ? (double)std::min(m.ullAvailPhys, m.ullAvailPageFile) / (1 << 20) : 1e9; }
struct Expendable { Expendable() {} };                  // Windows has no such order
static std::string order() {
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE); std::string line; char c; DWORD n = 0;
    for (const ULONGLONG until = GetTickCount64() + 60000; GetTickCount64() < until;) {
        if (!PeekNamedPipe(in, nullptr, 0, nullptr, &n, nullptr)) break;
        if (!n) { Sleep(5); continue; }
        if (!ReadFile(in, &c, 1, &n, nullptr) || !n) break;
        if (c == '\n') return line;
        line += c;
    }
    return "";
}
#else
static double freeMegabytes() { std::ifstream in("/proc/meminfo"); std::string word; for (double kB; in >> word;) if (word == "MemAvailable:") return in >> kB ? kB / 1024 : 0; return 1e9; }
// Nobody has asked for this photo yet, so while it waits the kernel may take this program before any other when memory runs out.
// The app then develops the usual way.
class Expendable {
    static constexpr const char *file = "/proc/self/oom_score_adj"; std::string before;
public:
    Expendable() { std::ifstream(file) >> before; std::ofstream(file) << 1000; }
    ~Expendable() { std::ofstream(file) << before; }
};
// The first line on stdin. Empty: it ended, a minute went by, or the program is to stop.
static std::string order() {
    std::string line; char c; pollfd in{0, POLLIN, 0};
    while (!interrupted && poll(&in, 1, 60000) > 0 && read(0, &c, 1) == 1) { if (c == '\n') return line; line += c; }
    return "";
}
#endif

// The white of a picture that doesn't say its own. 4300 K lies between lamps and daylight, as the films of 0.2.0 have it. On the two colour
// films for daylight that would be a yellow cast on every such picture: there it is what they are made for.
static double unknownWhite(int stock) { return stock >= 3 ? 5500 : 4300; }

int main(int n, char **a) {
#ifdef _WIN32
    _setmode(1, _O_BINARY);                             // the app reads the same lines everywhere
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);       // no window about a crash: the app says it
#endif
    const std::string what = n > 1 ? a[1] : "";
    if (what == "films") { puts("Neon 640T\tFor night and lamps, with a red glow\nHelium 640T\tFor night and lamps, with a blue glow\nSilver BW\tBlack and white, hard and deep\nCopper 200D\tFor sun and open shade, warm and natural\nXenon 100D\tFor sun and open shade, with deep colours"); return 0; }
    if (what == "pace") { std::string e; const double seconds = enginePace(e); if (!e.empty()) return done(1, e); printf("pace %.2f\n", seconds); return 0; }
    if (!(what == "proof" && n >= 5) && !(what == "small" && n == 4) && !(what == "develop" && n == 7) && !(what == "ready" && n == 4)) return done(2, "density-engine films | proof LIGHT OUT FILM:STOPS... | small PHOTO OUT | develop FILM STOPS SEED PHOTO OUT");
    if (!engineLoad()) return done(1, "Cannot initialize the film engine.");
#ifndef _WIN32
    // Nothing of the engine's is kept in this folder any more; it is still made because the renderers before refuse to work without one (compare.py, no-room-to-work).
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME"); const fs::path base = fs::path(c && *c ? c : home ? std::string(home) + "/.cache" : "/tmp") / "density-engine";
    std::error_code e; fs::create_directories(base, e); std::string dir = (base / "job-XXXXXX").string(); if (!mkdtemp(dir.data())) return done(1, "No room for the engine's working files."); work = dir;
    signal(SIGPIPE, SIG_IGN);
    for (int g : {SIGINT, SIGTERM, SIGHUP}) signal(g, [](int g) { interrupted = 1; signal(g, SIG_DFL); });
#endif
    Settings s; s.cap = 52000000; std::string t;

    if (what == "small") {
        const Original kind = lookAt(a[2]); if (kind == Original::unreadable) return done(3, "Not a RAW file.");
        Raw from{a[2], {}}; if (kind == Original::wrongColour && !(t = repairColour(a[2], from.made)).empty()) return done(1, t);
        t = smallDng(from, a[3]); return done(t.empty() ? 0 : 3, t);
    }
    if (what == "proof") {
        const bool light = isLight(a[2]); std::map<double, Raw> wrapped;            // one for each white the films take it for
        const auto from = [&](int stock) -> const Raw & {
            const auto [at, fresh] = wrapped.try_emplace(light ? unknownWhite(stock) : 0, Raw{a[2], {}});
            if (light && fresh) t = lightAsDng(a[2], at->second.made, at->first);
            return at->second;
        };
        if (from(atoi(a[4])); !t.empty()) return done(1, t);                        // before there is a file to write to
        FILE *f = fopen(a[3], "wb"); if (!f) return done(1, std::string("Cannot write ") + a[3]);
        std::map<int, Study> seen; bool ok = true;
        for (int i = 4; i < n && ok; i++) {
            int stock = -1; double ev = 0; if (sscanf(a[i], "%d:%lf", &stock, &ev) != 2 || stock < 0 || stock > 4) { fclose(f); return done(2, "No such film."); }
            const Raw &photo = from(stock); if (!t.empty()) { fclose(f); return done(1, t); }
            s.stock = stock; s.film = ev; if (!seen.count(stock)) seen[stock] = engineStudy(photo, s);
            if (!seen[stock].error.empty()) { fclose(f); return done(1, seen[stock].error); }
            Render r = engineProof(seen[stock], s); if (!r.error.empty()) { fclose(f); return done(1, r.error); }
            if (i == 4) printf("size %d %d\n", r.picture.w, r.picture.h);
            auto o = three(r.picture); ok = fwrite(o.data(), 1, o.size(), f) == o.size();
        }
        ok = !fclose(f) && ok; return ok ? done(0) : done(1, "The disk is full.");
    }

    const bool early = what == "ready"; std::string in = fs::absolute(a[early ? 3 : 5]).string(), out = early ? "" : a[6];
    const auto choose = [&](const char *film, const char *stops, const char *seed) { s.stock = atoi(film); s.film = atof(stops); s.seed = (int)strtoll(seed, nullptr, 0); return s.stock >= 0 && s.stock <= 4 && s.film >= -4 && s.film <= 2; };
    if (!(early ? choose(a[2], "0", "0") : choose(a[2], a[3], a[4]))) return done(2, "No such film.");
    if (const char *g = getenv("DENSITY_ENGINE_GRAIN"); g && *g) {
        const std::string grain = g; if (grain == "fast") s.grain = Grain::fast; else if (grain == "statistics") s.grain = Grain::statistics; else if (grain != "exact") return done(2, "DENSITY_ENGINE_GRAIN is exact, fast or statistics, not " + grain);
    }
    Stage preparing("prepare the photo"); Raw photo{in, {}}; const bool light = isLight(in); const Original kind = light ? Original::dng : lookAt(in);
    if (kind == Original::unreadable) return done(3, "Not a RAW file.");
    auto engine = std::make_unique<Engine>(s.grain); double white = unknownWhite(s.stock);
    if (light) { if (!(t = lightAsDng(in, photo.made, white)).empty()) return done(1, t); }
    else if (kind == Original::otherRaw) { if (!(t = wrapAsDng(in, photo.made)).empty()) return done(3, t); }
    else if (kind == Original::wrongColour) { if (!(t = repairColour(in, photo.made)).empty()) return done(1, t); }
    t = engine->open(std::move(photo), s.cap); if (t.empty() || t.find_first_not_of("0123456789") != std::string::npos) return done(3, t);
    preparing.end();
    if (early) {
        // The light of the scene takes 16 bytes a pixel, 370 MB for 24 MP. If that is too much, only the opened file and the card wait, and that light is made when it is asked for.
        const double room = freeMegabytes() - 600; if (room < 0) return done(0);
        const Expendable first; if (!(t = engine->prepare(s, room > 300 + std::stod(t) * 16 / (1 << 20))).empty()) return done(1, t);
        puts("ready"); fflush(stdout); const std::string line = order(); if (line.empty()) return done(0);
        char film[16], stops[32], seed[32]; int at = 0; if (sscanf(line.c_str(), "%15s %31s %31s %n", film, stops, seed, &at) != 3 || !at || !choose(film, stops, seed)) return done(2, "No such film.");
        out = line.substr(at);
        if (light && unknownWhite(s.stock) != white) {     // opened for a film that takes its white for another
            Raw again{in, {}}; if (!(t = lightAsDng(in, again.made, unknownWhite(s.stock))).empty()) return done(1, t);
            engine = std::make_unique<Engine>(s.grain); t = engine->open(std::move(again), s.cap); if (t.empty() || t.find_first_not_of("0123456789") != std::string::npos) return done(3, t);
        }
    }
    FILE *f = fopen(out.c_str(), "wb"); if (!f) return done(1, "Cannot write " + out);
    int w = 0, h = 0, seen = 0; std::atomic<bool> full = false;
    // Finished rows go straight to their place in the file, and are announced once they are there. After a change to the processor in the
    // middle they come from the bottom again and take the place of the card's; "again" says so.
    const auto rows = [&](int from, int count, const uint8_t *rgb) {
        const Stage stage("- write finished rows"); const size_t size = (size_t)count * w * 3;
        if (full || fseeko(f, (off_t)from * w * 3, SEEK_SET) || fwrite(rgb, 1, size, f) != size || fflush(f)) { full = true; return; }
        if (from + count == h && seen) { puts("again"); seen = 0; }
        if (h - from > seen) { printf("rows %d %d\n", from, h - from - seen); fflush(stdout); seen = h - from; }
    };
    const Render r = engine->render(s, {[&](int) { return !interrupted && !full; }, [&](int x, int y) { w = x; h = y; printf("size %d %d\n", w, h); fflush(stdout); }, rows});
    const bool closed = !fclose(f); if (interrupted) return done(1, "stopped");
    if (full) return done(1, "The disk is full.");
    if (!r.error.empty()) return done(1, r.error);
    return closed ? done(0) : done(1, "The disk is full.");
}
