// density-engine: lends this engine's films to Density (CoreDesk/latent/guest.h says what it asks and expects).
//   density-engine films                                         a line for each film: name, tab, what it is for
//   density-engine proof <light> <out> <film>:<stops> ...        all of them, one below the other: RGB, 8 bits
//   density-engine small <photo> <out>                           a small copy of a RAW photo for proofs, to be named instead of <light>. 3: not this photo
//   density-engine develop <film> <stops> <seed> <photo> <out>   RGB, 8 bits; "size W H", then "rows FROM COUNT" as they come. 3: not this photo
// <light> is a picture's light: "LIGHT1 width height kelvin most\n", then linear sRGB as floats.
#include "dng.h"
#include "engine.h"
#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <unistd.h>

namespace fs = std::filesystem;
static volatile std::sig_atomic_t interrupted = 0;
static std::string work;
static int done(int code, const std::string &why = "") { if (!why.empty()) fprintf(stderr, "%s\n", why.c_str()); std::error_code e; if (!work.empty()) fs::remove_all(work, e); return code; }
static std::vector<uint8_t> three(const Picture &p) { std::vector<uint8_t> o(p.px.size() * 3); for (size_t i = 0; i < p.px.size(); i++) memcpy(&o[3 * i], &p.px[i], 3); return o; }
static bool isLight(const std::string &f) { char b[7] = {}; FILE *i = fopen(f.c_str(), "rb"); if (!i) return false; bool ok = fread(b, 1, 6, i) == 6 && !strcmp(b, "LIGHT1"); fclose(i); return ok; }

int main(int n, char **a) {
    const std::string what = n > 1 ? a[1] : "";
    if (what == "films") { puts("Neon 640T\tFor night and lamps, with a red glow\nHelium 640T\tFor night and lamps, with a blue glow\nSilver BW\tBlack and white, hard and deep"); return 0; }
    if (!(what == "proof" && n >= 5) && !(what == "small" && n == 4) && !(what == "develop" && n == 7)) return done(2, "density-engine films | proof LIGHT OUT FILM:STOPS... | small PHOTO OUT | develop FILM STOPS SEED PHOTO OUT");
    if (!engineLoad()) return done(1, "Cannot initialize the film engine.");
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME"); const fs::path base = fs::path(c && *c ? c : home ? std::string(home) + "/.cache" : "/tmp") / "density-engine";
    std::error_code e; fs::create_directories(base, e); std::string dir = (base / "job-XXXXXX").string(); if (!mkdtemp(dir.data())) return done(1, "No room for the engine's working files."); work = dir;
    signal(SIGPIPE, SIG_IGN);
    for (int g : {SIGINT, SIGTERM, SIGHUP}) signal(g, [](int g) { interrupted = 1; signal(g, SIG_DFL); });
    Settings s; s.cap = 52000000; const std::string dng = work + "/original.dng"; std::string t;

    if (what == "small") {
        const Original kind = lookAt(a[2]); if (kind == Original::unreadable) return done(3, "Not a RAW file.");
        if (kind == Original::wrongColour && !(t = repairColour(a[2], dng)).empty()) return done(1, t);
        t = smallDng(kind == Original::wrongColour ? dng : a[2], a[3]); return done(t.empty() ? 0 : 3, t);
    }
    if (what == "proof") {
        std::string from = a[2]; if (isLight(from)) { if (!(t = lightAsDng(from, dng)).empty()) return done(1, t); from = dng; }
        FILE *f = fopen(a[3], "wb"); if (!f) return done(1, std::string("Cannot write ") + a[3]);
        std::map<int, Study> seen; bool ok = true;
        for (int i = 4; i < n && ok; i++) {
            int stock = -1; double ev = 0; if (sscanf(a[i], "%d:%lf", &stock, &ev) != 2 || stock < 0 || stock > 2) { fclose(f); return done(2, "No such film."); }
            s.stock = stock; s.film = ev; if (!seen.count(stock)) seen[stock] = engineStudy(from, s);
            if (!seen[stock].error.empty()) { fclose(f); return done(1, seen[stock].error); }
            Render r = engineProof(seen[stock], s); if (!r.error.empty()) { fclose(f); return done(1, r.error); }
            if (i == 4) printf("size %d %d\n", r.picture.w, r.picture.h);
            auto o = three(r.picture); ok = fwrite(o.data(), 1, o.size(), f) == o.size();
        }
        ok = !fclose(f) && ok; return ok ? done(0) : done(1, "The disk is full.");
    }

    s.stock = atoi(a[2]); s.film = atof(a[3]); s.seed = (int)strtoll(a[4], nullptr, 0); std::string in = fs::absolute(a[5]);
    if (s.stock < 0 || s.stock > 2 || !(s.film >= -4 && s.film <= 2)) return done(2, "No such film.");
    if (isLight(in)) { if (!(t = lightAsDng(in, dng)).empty()) return done(1, t); in = dng; }
    else switch (lookAt(in)) {
        case Original::unreadable: return done(3, "Not a RAW file.");
        case Original::otherRaw: if (!(t = wrapAsDng(in, dng)).empty()) return done(3, t); in = dng; break;
        case Original::wrongColour: if (!(t = repairColour(in, dng)).empty()) return done(1, t); in = dng; break;
        case Original::dng: break;
    }
    t = engineCheckRaw(in, s.cap); if (t.empty() || t.find_first_not_of("0123456789") != std::string::npos) return done(3, t);
    FILE *f = fopen(a[6], "wb"); if (!f) return done(1, std::string("Cannot write ") + a[6]);
    int w = 0, h = 0, seen = 0; bool ok = true;
    // The engine keeps each finished row of tiles in a file of its own, as linear floats and from the bottom row up.
    auto look = [&](int) {
        fs::path kept; for (auto &x : fs::directory_iterator(work)) if (x.path().string().ends_with("raw2.tmp")) kept = x.path();
        if (kept.empty() || !w) return !interrupted;
        const int rows = (int)std::min<uintmax_t>(h, fs::file_size(kept, e) / (12ull * w)); if (rows <= seen) return !interrupted;
        std::vector<float> v((size_t)(rows - seen) * w * 3); FILE *i = fopen(kept.c_str(), "rb"); if (!i) return !interrupted;
        fseeko(i, (off_t)seen * w * 12, SEEK_SET); const bool whole = fread(v.data(), 4, v.size(), i) == v.size(); fclose(i); if (!whole) return !interrupted;
        std::vector<uint8_t> o(v.size());
        for (int r = 0; r < rows - seen; r++) for (int q = 0; q < 3 * w; q++) { const float x = v[(size_t)r * w * 3 + q]; o[(size_t)(rows - seen - 1 - r) * w * 3 + q] = (uint8_t)(std::clamp(x <= .0031308f ? 12.92f * x : 1.055f * std::pow(x, 1 / 2.4f) - .055f, 0.f, 1.f) * 255 + .5f); }
        fseeko(f, (off_t)(h - rows) * w * 3, SEEK_SET); fwrite(o.data(), 1, o.size(), f); fflush(f); printf("rows %d %d\n", h - rows, rows - seen); fflush(stdout); seen = rows;
        return !interrupted;
    };
    Render r = engineRender(in, work, s, look, [&](int x, int y) { if (!w) { w = x, h = y; printf("size %d %d\n", w, h); fflush(stdout); } });
    if (interrupted || !r.error.empty()) { fclose(f); return done(1, interrupted ? "stopped" : r.error); }
    if (r.picture.w != w || r.picture.h != h) { fclose(f); return done(1, "The picture has another size than it said."); }
    auto o = three(r.picture); ok = !fseeko(f, 0, SEEK_SET) && fwrite(o.data(), 1, o.size(), f) == o.size(); ok = !fclose(f) && ok;
    return ok ? done(0) : done(1, "The disk is full.");
}
