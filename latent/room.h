#pragma once
// Everything that hangs in the room, on disk. One folder: library.db (SQLite), originals/, negatives/, prints/.
// Every call is a whole transaction: after a crash the room is as it was before or after it. Thread-safe.
//
// A clip is one place on a line. It holds a negative (blank film until it is developed) and, once printed, a print.
// Lines are days. A clip never moves and never changes day.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "recipe.h"
#include "printing.h"

namespace latent {

using Id = int64_t;  // never reused; 0 is none
using Day = std::string;  // local date "YYYY-MM-DD"

struct PhotoRecord {
    Id id = 0;
    std::string name;      // file name it came with
    std::filesystem::path file;  // our own copy in originals/
    int width = 0, height = 0;
    std::string captured;  // see photo.h
    double meter = 0;
    double kelvin = 0;  // 0: unknown; goes into the Shot of its negatives, as meter does
};
enum class Stage { Waiting, Ready };  // blank film, or developed. What is developing right now is the darkroom's business.
struct NegativeRecord {
    Id id = 0, photo = 0;
    Shot shot;
    Stage stage = Stage::Waiting;
    std::filesystem::path file;  // negatives/<id>.negative, exists when Ready
    std::filesystem::path look;  // small picture of the negative on a light table, exists when Ready
    int width = 0, height = 0, emulsion = 0;
    uint64_t crystals = 0, developed = 0;
    int64_t made = 0;            // unix seconds
};
struct PrintRecord {
    Id id = 0, negative = 0;
    Adjust adjust;
    int paper = 0;
    std::filesystem::path file;  // prints/<id>.jpg: the pixels as they were printed, full size
    std::filesystem::path small; // about 640 px
    int width = 0, height = 0;   // after the crop
    int64_t made = 0;
};
struct Clip {
    Id id = 0;
    Day day;
    double place = 0;  // order along the line
    Id photo = 0, negative = 0, print = 0;
    Stage stage = Stage::Waiting;
    std::filesystem::path look;  // what to show from afar: the small print, else the negative's look, else empty (blank film)
    int width = 0, height = 0;  // of what hangs there
    int64_t binned = 0;     // unix seconds when it was taken down; 0 on the line
};
struct Line { Day day; int clips = 0; };  // only days with something on them

class Room {
public:
    explicit Room(const std::filesystem::path& folder);  // creates it; throws if another copy of Density has it open
    ~Room();

    // Copies the file in and hangs blank film at the end of `day`'s line. The original is only read.
    Clip hang(const std::filesystem::path& original, const PhotoRecord& about, const Day& day, const Recipe& recipe = {});
    // Before developing: change the choices, of one film or of many at once: all of them or, when one is Ready, none (throws).
    void choose(const std::vector<Id>& negatives, const Recipe& recipe);
    void choose(Id negative, const Recipe& recipe) { choose(std::vector<Id>{negative}, recipe); }
    // The same photo again with other choices: blank film right after `clip`, on the same line. The places of the others
    // stay as they are, except after hundreds between the same two neighbours; their order always does.
    Clip hangBeside(Id clip, const Recipe& recipe);

    // Where develop() should put its files; then finishNegative() makes them count. Unfinished files are swept on open.
    std::filesystem::path negativePath(Id negative) const;
    std::filesystem::path lookPath(Id negative) const;
    void finishNegative(Id negative, int width, int height, int emulsion, uint64_t crystals, uint64_t developed);
    // A large negative takes the disk about a second. To go on meanwhile: startNegative() some time before finishNegative(), which
    // then doesn't wait, and settle() afterwards, on a thread that has time. Between them the negative is ready like any other.
    // If the power goes just then and its file didn't make it, it is blank film again on open; its shot gives the same once more.
    // A print waits until its negative is settled.
    void startNegative(Id negative);
    void settle(Id negative);

    // A print and its two files (moved in). The first print of the clip's negative hangs on that clip; with a clip that
    // already holds a print or is in the bin, a new clip goes to the end of `today`'s line. Prints never change
    // afterwards. On an error the two files are where they were. Files called negatives/printing-*.jpg are swept on open.
    Clip addPrint(Id clip, const Adjust& adjust, int paper, int width, int height, const std::filesystem::path& full,
                  const std::filesystem::path& small, const Day& today);

    std::vector<Line> lines() const;                  // newest first
    std::vector<Clip> line(const Day& day) const;     // in order
    std::optional<Clip> clip(Id id) const;
    std::optional<PhotoRecord> photo(Id id) const;
    std::optional<NegativeRecord> negative(Id id) const;
    std::optional<PrintRecord> print(Id id) const;
    std::vector<Clip> clipsOfPhoto(Id photo) const;        // every negative and print of it, oldest first
    std::vector<Clip> clipsOfNegative(Id negative) const;  // the prints that share its grain

    // Taking down. Files go only when nothing on a line or in the bin needs them any more.
    void takeDown(Id clip);
    void putBack(Id clip);  // to its old place
    std::vector<Clip> bin() const;
    int emptyBin(int days = 30);  // removes what was taken down longer ago; returns how many clips
    uint64_t bytes() const;       // disk space of the whole room
    // Files that rows count on and that are gone, deleted by hand say. The room works without them; what needs one throws.
    std::vector<std::filesystem::path> missing() const;

private:
    struct State;
    std::unique_ptr<State> s_;
};

}  // namespace latent
