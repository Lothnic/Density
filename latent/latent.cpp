// density: the darkroom without a room to look at. For testers (`density check`) and for trying the backend by hand.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include "darkroom.h"
#include "guest.h"

namespace fs = std::filesystem;
using namespace latent;

static std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string films(const char* between) {
    std::string all;
    for (const FilmLabel& f : latent::films())
        if (f.offered) all += (all.empty() ? "" : between) + lower(f.name);
    return all;
}

static const std::string usage = [] {
    std::string about;
    for (const FilmLabel& f : latent::films())
        if (f.offered) about += "    " + lower(f.name) + ": " + f.line + "\n";
    return "density check                                can this computer develop film, and how fast\n"
           "density <room> hang <picture>...             hang pictures on today's line\n"
           "density <room> line [YYYY-MM-DD]             what hangs there (all lines without a date)\n"
           "density <room> choose <clip> [film=" + films("|") + "] [exposure=-2..2] [size=super8|35mm|medium] [push=0..2]\n" + about +
           "density <room> beside <clip> [...]           the same photo on another piece of film\n"
           "density <room> develop [clip]...             every waiting film without a clip\n"
           "density <room> print <clip> [brightness=-1..1] [contrast=] [warmth=] [crop=x,y,w,h]\n"
           "density <room> save <clip> <picture.jpg|.tif>\n"
           "density <room> down|back <clip>              take down, put back\n";
}();

static std::string value(const std::vector<std::string>& args, const char* key, std::string otherwise) {
    for (const auto& a : args)
        if (a.starts_with(std::string(key) + "=")) return a.substr(std::strlen(key) + 1);
    return otherwise;
}

static void change(Recipe& r, const std::vector<std::string>& args) {
    const std::string film = lower(value(args, "film", "")), size = value(args, "size", "");
    if (!film.empty()) {
        const auto& all = latent::films();
        const auto f = std::ranges::find_if(all, [&](const FilmLabel& l) { return lower(l.name) == film; });
        if (f == all.end()) throw std::runtime_error("film is " + films(" or "));
        r.film = f->film;
    }
    if (size == "super8") r.format = Format::Super8;
    else if (size == "35mm") r.format = Format::ThirtyFive;
    else if (size == "medium") r.format = Format::Medium;
    else if (!size.empty()) throw std::runtime_error("size is super8, 35mm or medium");
    r.exposure = std::stod(value(args, "exposure", std::to_string(r.exposure)));
    r.push = std::stoi(value(args, "push", std::to_string(r.push)));
}

static void show(const Clip& c) {
    const auto look = c.look.u8string();
    std::printf("%6lld  %s  %-9s  %5d x %-5d  %s\n", (long long)c.id, c.day.c_str(),
                c.print ? "print" : c.stage == latent::Stage::Ready ? "negative" : "blank", c.width, c.height, reinterpret_cast<const char*>(look.c_str()));
}

static void develop(Darkroom& d, const std::vector<Id>& film) {
    for (Id n : film) d.develop(n);
    for (std::vector<Work> w; !(w = d.work()).empty(); std::this_thread::sleep_for(std::chrono::milliseconds(200))) {
        const Work& now = w.front();
        std::fprintf(stderr, "\r%zu left  %3.0f%%  %.1f billion crystals  %.0f s   ", w.size(), now.done * 100, now.crystals / 1e9,
                     std::max(now.secondsLeft, 0.));
    }
    std::fputc('\n', stderr);
    bool failed = false;
    for (const Ended& e : d.ended())
        if (e.how == Ended::Failed) std::fprintf(stderr, "%s\n", e.text.c_str()), failed = true;
    if (failed) throw std::runtime_error("Some film stayed undeveloped.");
}

static int run(const std::vector<std::string>& all, const std::vector<fs::path>& paths) {
    if (all.size() == 1 && all[0] == "check") {
        const Checkup c = checkup();
        if (!c.ok) return std::printf("%s\n", c.reason.c_str()), 1;
        std::printf("%s can develop film. About %.0f s for Super 8, %.0f s for 35 mm, %.0f s for medium format.\n", c.card.c_str(),
                    std::ceil(c.seconds[0]), std::ceil(c.seconds[1]), std::ceil(c.seconds[2]));
        return 0;
    }
    if (all.size() < 2) return std::fputs(usage.c_str(), stderr), 2;
    const std::string verb = all[1];
    const std::vector<std::string> args(all.begin() + 2, all.end());
    Darkroom d(paths[0]);
    const auto clip = [&](size_t i) {
        if (i >= args.size()) throw std::runtime_error("Which clip?");
        const auto c = d.room().clip(std::stoll(args[i]));
        if (!c) throw std::runtime_error("No such clip.");
        return *c;
    };
    if (verb == "hang") {
        bool failed = false;
        for (size_t i = 2; i < paths.size(); ++i) {
            const auto h = d.hang(paths[i]);
            if (h.clip) show(*h.clip);
            else std::fprintf(stderr, "%s: %s\n", all[i].c_str(), h.trouble.c_str()), failed = true;
        }
        return failed;
    }
    if (verb == "line") {
        for (const Line& l : d.room().lines())
            if (args.empty() || l.day == args[0])
                for (const Clip& c : d.room().line(l.day)) show(c);
    } else if (verb == "choose" || verb == "beside") {
        const Clip c = clip(0);
        Recipe r = d.room().negative(c.negative)->shot.recipe;
        change(r, args);
        if (verb == "beside") show(d.hangBeside(c.id, r));
        else d.choose(c.negative, r);
    } else if (verb == "develop") {
        std::vector<Id> film;
        for (size_t i = 0; i < args.size(); ++i) film.push_back(clip(i).negative);
        if (args.empty())
            for (const Line& l : d.room().lines())
                for (const Clip& c : d.room().line(l.day))
                    if (c.stage == latent::Stage::Waiting) film.push_back(c.negative);
        develop(d, film);
    } else if (verb == "print") {
        Adjust a;
        a.brightness = std::stod(value(args, "brightness", "0"));
        a.contrast = std::stod(value(args, "contrast", "0"));
        a.warmth = std::stod(value(args, "warmth", "0"));
        if (const std::string crop = value(args, "crop", ""); !crop.empty())
            if (std::sscanf(crop.c_str(), "%lf,%lf,%lf,%lf", &a.crop.x, &a.crop.y, &a.crop.width, &a.crop.height) != 4)
                throw std::runtime_error("crop is x,y,width,height, each 0..1");
        show(d.print(clip(0).id, a));
    } else if (verb == "save") {
        const Clip c = clip(0);
        if (!c.print || args.size() < 2) throw std::runtime_error("Print it first, then name a new .jpg or .tif file.");
        const auto ext = paths[3].extension();
        d.save(c.print, ext == ".tif" || ext == ".tiff" ? SaveAs::Tiff : SaveAs::Jpeg, paths[3]);
    } else if (verb == "down") d.takeDown(clip(0).id);
    else if (verb == "back") d.putBack(clip(0).id);
    else return std::fputs(usage.c_str(), stderr), 2;
    return 0;
}

static int guarded(const std::vector<std::string>& args, const std::vector<fs::path>& paths) {
    setupRendering();
    try { return run(args, paths); }
    catch (const std::invalid_argument& e) { return std::fprintf(stderr, "%s\n%s", e.what(), usage.c_str()), 2; }
    catch (const std::exception& e) { return std::fprintf(stderr, "%s\n", e.what()), 1; }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {  // names in any language
    std::vector<std::string> args;
    std::vector<fs::path> paths;
    for (int i = 1; i < argc; ++i) {
        paths.emplace_back(argv[i]);
        const auto u = paths.back().u8string();
        args.emplace_back(u.begin(), u.end());
    }
    return guarded(args, paths);
}
#else
int main(int argc, char** argv) { return guarded({argv + 1, argv + argc}, {argv + 1, argv + argc}); }
#endif
