// Where the time goes: with DENSITY_ENGINE_STAGES=1 every Stage says on stderr how long it lived, "stage: NAME = SECONDS".
// ../lab adds up those of one name. A name that begins with "- " is a part of another one.
#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>

class Stage {
    using Clock = std::chrono::steady_clock;
    const char *name; const Clock::time_point start = Clock::now();
public:
    static bool wanted() { static const bool w = getenv("DENSITY_ENGINE_STAGES") != nullptr; return w; }
    static void say(const char *name, double seconds) { if (wanted()) fprintf(stderr, "stage: %s = %.4f\n", name, seconds); }
    explicit Stage(const char *name) : name(name) {}
    Stage(const Stage &) = delete;
    ~Stage() { end(); }
    void end() { if (name) say(name, std::chrono::duration<double>(Clock::now() - start).count()); name = nullptr; }
};
