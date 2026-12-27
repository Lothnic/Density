#pragma once
// The darkroom: what a frontend talks to. It owns the room, develops one negative at a time on its own thread, and
// makes proofs, prints and close-ups on the caller's.
//
// Every call is thread-safe. Calls marked (slow) decode or print a full picture: make them from a worker thread. The
// others return at once or within a few milliseconds. Errors are exceptions whose text can be shown as it is.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <thread>
#include "closer.h"
#include "emulsion.h"
#include "photo.h"
#include "printing.h"
#include "room.h"

namespace latent {

struct Work {  // a negative in the queue
    Id negative = 0;
    bool developing = false;      // else waiting for its turn
    double done = 0;              // share of the film, 0..1
    uint64_t crystals = 0, developed = 0;  // counted so far
    double secondsLeft = -1;      // -1: not known yet
    bool finishing = false;       // every crystal is developed and the negative is being written: a moment
};

// The negative that is developing, as far as it has come. Only what the simulation has computed.
struct Emerging {
    Id negative = 0;
    uint64_t generation = 0;      // changes with every tile, and no two films share one
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;    // on a light table, sRGB; alpha 0 where the film is still undeveloped
    int x = 0, y = 0, tileWidth = 0, tileHeight = 0;  // the newest tile, in these pixels
    struct Tile { int x, y, width, height; };
    std::vector<Tile> fresh;      // every tile of this film since the generation asked with, the newest last
    // The crystals at the newest tile's centre, magnified: dye density (as closer.h gives it), `pitch` um per point. Renewed
    // about twice a second.
    Image loupe;
    double pitch = 0;
};

struct Ended {  // how a film left the queue
    Id negative = 0;
    enum How { Ready, Stopped, Failed, Lost } how = Ready;  // Lost: the graphics card is gone until the program starts again
    std::string text;  // why it failed, a sentence for the user
};

struct View {  // a close-up
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;    // sRGB; alpha 0 off the film, and where it is still undeveloped
};

class Darkroom {
public:
    // `changed` is called from the developing thread when work(), emerging() or ended() have news. It should only
    // wake the frontend up. `cpu`: develop without a graphics card, about 60 times slower (tests).
    explicit Darkroom(const std::filesystem::path& folder, std::function<void()> changed = {}, bool cpu = false);
    ~Darkroom();  // stops developing; the film stays blank on the line
    const Room& room() const { return room_; }

    // Hanging. (slow: about a tenth of a second a picture, a second for RAW)
    struct Hung { std::filesystem::path file; std::optional<Clip> clip; std::string trouble; };
    Hung hang(const std::filesystem::path& file, const Recipe& recipe = {});
    // Refused once it is developing or developed; for many at once, then for all of them.
    void choose(const std::vector<Id>& negatives, const Recipe& recipe);
    void choose(Id negative, const Recipe& recipe) { choose(std::vector<Id>{negative}, recipe); }
    Clip hangBeside(Id clip, const Recipe& recipe);     // the same photo on another piece of film
    Rgb8 proof(Id negative, const Recipe& recipe, int side = 640);  // printed straight (slow the first time for a photo, then a few ms)

    // Developing. The queue keeps its order; closing the app empties it.
    void develop(Id negative);                          // not from the bin
    void stop(Id negative);
    void expect(Id negative);                           // the user looks at this one and may develop it: its photo can be opened now. Costs nothing to be wrong
    std::vector<Work> work() const;                     // the first one is on the graphics card
    bool emerging(Emerging& out) const;                 // false: nothing new since out.generation, or nothing developing
    std::vector<Ended> ended();                         // since the last call
    // The user is moving something: give the screen the graphics card for a moment. Call it on every input event.
    void busy(double seconds = .4);

    // Printing. A first print starts straight: Adjust{}.
    // Uncropped, `side` px long. (slow the first time for a negative and side; then 15 ms at 1600, 5 at 800)
    Rgb8 preview(Id negative, const Adjust& a, int side = 1600);
    Rgb8 negativeLook(Id negative, int side = 1600);              // the same on a light table
    Rgb8 original(Id photo, int side = 1600) const;               // (slow) the photo as it was taken, to compare a print with
    Clip print(Id clip, const Adjust& a);                         // (slow) hangs a new print, see Room::addPrint
    // (slow) `replace`: the user has agreed to lose the file that is there. It stays until the new one is whole.
    void save(Id print, SaveAs as, const std::filesystem::path& target, bool replace = false) const;
    // Down to the crystals: width x height points of `pitch` um around (x, y), 0..1 of the whole picture (closer.h).
    // Printed with `print`, as bright as that print; without it, on a light table. Also while the film is developing:
    // what is developed so far. (slow: the first look at a photo opens it, up to 2 seconds, then .2 s for 1400 x 900 at
    // .2 um and .02 s for a small loupe, but over a second between 1 um and the negative's own pixel, where many
    // crystals fit the view. pixel() / 1, 2, 3.. are the quickest pitches; preview() enlarged can stand in meanwhile.)
    // `stop` gives up soon after it turns true: the View is empty then.
    View closer(Id negative, double x, double y, double pitch, int width, int height, const Adjust* print = nullptr,
                const std::atomic<bool>* stop = nullptr);
    double pixel(Id negative) const;  // um of film per pixel of the negative; closer() goes no wider
    // The crystals themselves: those in a window of width x height um around (x, y), of each layer the uppermost `slice`
    // um (closer.h: Grain, and what is what). Of film that isn't developed yet as well, or only in part: every crystal is
    // there with its latent image, `reached` says where development has got to. (slow: the first look at a photo as with
    // closer(), then a few ms.) It leaves the graphics card alone. Empty after `stop`.
    std::vector<Grain> grains(Id negative, double x, double y, double width, double height, double slice,
                              const std::atomic<bool>* stop = nullptr);

    void takeDown(Id clip);  // stops its film if nothing else hangs from it
    void putBack(Id clip);
    int emptyBin(int days = 30);  // the darkroom does this by itself when it opens

private:
    struct Job;
    struct Focus;
    Focus focus(Id negative, bool blank, const std::function<void()>& going);
    void run();
    void developOne(Job& job);
    void see(Job& job, const CrystalProgress& t);
    std::shared_ptr<const Image> density(Id negative, int side);
    std::shared_ptr<const Photo> light(Id photo, int side);
    NegativeRecord need(Id negative, bool ready) const;

    Room room_;
    std::function<void()> changed_;
    const bool cpu_;
    mutable std::mutex lock_;                 // everything below
    std::condition_variable wake_;
    std::vector<std::shared_ptr<Job>> queue_;  // the first is developing when running_
    bool running_ = false, closing_ = false;
    uint64_t generation_ = 0;                 // the last tile's, over all films
    std::vector<Ended> ended_;
    template <class T>
    struct Kept { Id id; int side; std::shared_ptr<const T> it; std::chrono::steady_clock::time_point used; };
    std::vector<Kept<Image>> densities_;      // the last few, for sliders
    std::vector<Kept<Photo>> lights_;         // and for proofs
    struct { Id negative = 0; Recipe recipe; std::shared_ptr<const gold::Veil> light; } glow_;  // last looked at closely
    template <class T>
    std::shared_ptr<const T> keep(std::vector<Kept<T>>& in, Id id, int side, size_t most, const std::function<T()>& make);
    std::atomic<int64_t> busyUntil_{0};
    std::atomic<int> waiting_{0};             // close-ups that want the graphics card between two tiles
    std::future<void> settling_;              // the disk takes in the last negatives; for run()
    std::thread thread_;
};

Day today();  // the local date

// Can this computer run Density, and how fast? About three seconds.
struct Checkup {
    bool ok = false;
    std::string card;       // name of the graphics card, or empty
    std::string reason;     // when not ok: a sentence for the user
    double seconds[3] = {}; // for a 12-megapixel photo on each Format
};
Checkup checkup();

}  // namespace latent
