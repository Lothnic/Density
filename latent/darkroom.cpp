#include "darkroom.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <new>
#include "closer.h"
#include "disk.h"
#include "emulsion.h"
#include "film.h"  // core: deviceName, CardLost
#include "guest.h"
#include "negativefile.h"
#include "pace.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace latent {
namespace {
struct Stopped {};  // not a std::exception, which the engine takes for a failed device
constexpr int smallest = 200;   // long side of a photo: below it one pixel holds so much film that looking closer takes minutes
constexpr int shownSide = 1400;  // long side of the negative on screen while it develops

double freeMemory() {  // bytes; plenty where the system doesn't say
#ifdef _WIN32
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) return double(std::min(m.ullAvailPhys, m.ullAvailPageFile));
#else
    std::ifstream in("/proc/meminfo");
    std::string word;
    for (double kB; in >> word;)
        if (word == "MemAvailable:" && in >> kB) return kB * 1024;
#endif
    return 1e12;
}
int64_t now() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }
bool grey(Film film) { return films()[size_t(film)].grey; }  // its base

// Smallest level of a negative whose long side is still at least `side`.
int levelFor(const NegativeInfo& info, int side) {
    int level = 0;
    while (level + 1 < levels(info) && (std::max(info.width, info.height) >> (level + 1)) >= side) ++level;
    return level;
}

// A picture in the room's own folder. writeJpeg()'s error would name a file nobody has heard of.
void keepPicture(const fs::path& file, const Rgb8& picture, int quality, const std::string& of) {
    try {
        writeJpeg(file, picture, quality);
    } catch (const std::runtime_error& e) {
        if (std::string_view(e.what()).starts_with("The disk is full")) throw std::runtime_error("The disk is full.");
        throw std::runtime_error("This " + of + " could not be kept in Density's own folder.");
    }
}

// Half the size, averaging light, until the long side is under twice `side`: a small print of a large negative.
Image smaller(Image d, int side, Film film) {
    while (std::max(d.width, d.height) >= 2 * side && std::min(d.width, d.height) > 1) {
        Image h(d.width / 2, d.height / 2);
#pragma omp parallel for
        for (int j = 0; j < h.height; ++j)
            for (int i = 0; i < h.width; ++i)
                for (int c = 0; c < 3; ++c) {
                    float t = 0;
                    for (int k = 0; k < 4; ++k) t += through(film, d.data[(size_t(2 * j + k / 2) * d.width + 2 * i + k % 2) * 3 + c]);
                    h.data[(size_t(j) * h.width + i) * 3 + c] = stored(film, t / 4);
                }
        d = std::move(h);
    }
    return d;
}
// The long side brought down to `side`: each pixel the mean light of the area it covers. Larger ones only.
Image fitted(const Image& d, int side, Film film) {
    const double k = double(std::max(d.width, d.height)) / std::max(side, 1);
    if (k <= 1) return d;
    Image out(std::max(1, int(std::lround(d.width / k))), std::max(1, int(std::lround(d.height / k))));
    const double kx = double(d.width) / out.width, ky = double(d.height) / out.height;
#pragma omp parallel for
    for (int j = 0; j < out.height; ++j)
        for (int i = 0; i < out.width; ++i) {
            const double x0 = i * kx, x1 = x0 + kx, y0 = j * ky, y1 = y0 + ky;
            double light[3] = {}, area = 0;
            for (int y = int(y0); y < std::min(d.height, int(std::ceil(y1))); ++y)
                for (int x = int(x0); x < std::min(d.width, int(std::ceil(x1))); ++x) {
                    const double part = (std::min(x1, x + 1.) - std::max(x0, double(x))) * (std::min(y1, y + 1.) - std::max(y0, double(y)));
                    area += part;
                    for (int c = 0; c < 3; ++c) light[c] += part * through(film, d.data[(size_t(y) * d.width + x) * 3 + c]);
                }
            for (int c = 0; c < 3; ++c) out.data[(size_t(j) * out.width + i) * 3 + c] = stored(film, float(light[c] / area));
        }
    return out;
}
}  // namespace

struct Darkroom::Job {
    Id negative = 0;
    std::atomic<bool> stop{false};
    // Under Darkroom::lock_:
    Work work;
    Emerging view;
    std::vector<float> sums;  // density gathered per shown pixel
    std::vector<uint32_t> counts;
    std::vector<Emerging::Tile> tiles, exact;  // the last one came with view.generation; the same in the photo's pixels
    std::vector<Paced> pace;  // of the tiles, pauses left out
    Clock::time_point last;
};

Day today() {
    const std::time_t t = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char text[11];
    std::strftime(text, sizeof text, "%Y-%m-%d", &local);
    return text;
}

Darkroom::Darkroom(const fs::path& folder, std::function<void()> changed, bool cpu)
    : room_(folder), changed_(std::move(changed)), cpu_(cpu), thread_([this] { run(); }) {}

Darkroom::~Darkroom() {
    {
        std::lock_guard g(lock_);
        closing_ = true;
        for (auto& j : queue_) j->stop = true;
    }
    wake_.notify_all();
    thread_.join();
    guestForget();
}

NegativeRecord Darkroom::need(Id id, bool ready) const {
    const auto n = room_.negative(id);
    if (!n) throw std::runtime_error("That negative is no longer in the room.");
    if (ready && n->stage != Stage::Ready) throw std::runtime_error("This film hasn't been developed yet.");
    return *n;
}

template <class T>
std::shared_ptr<const T> Darkroom::keep(std::vector<Kept<T>>& in, Id id, int side, size_t most, const std::function<T()>& make) {
    const auto find = [&]() -> std::shared_ptr<const T> {
        for (auto& k : in)
            if (k.id == id && k.side == side) return k.used = Clock::now(), k.it;
        return nullptr;
    };
    {
        std::lock_guard g(lock_);
        if (auto found = find()) return found;
    }
    auto made = std::make_shared<const T>(make());
    std::lock_guard g(lock_);
    if (auto found = find()) return found;  // another thread was faster
    if (in.size() >= most)
        in.erase(std::min_element(in.begin(), in.end(), [](const auto& a, const auto& b) { return a.used < b.used; }));
    in.push_back({id, side, made, Clock::now()});
    return made;
}

std::shared_ptr<const Image> Darkroom::density(Id negative, int side) {
    const NegativeRecord n = need(negative, true);
    return keep<Image>(densities_, negative, side, 3, [&] { return fitted(readNegative(n.file, levelFor(readInfo(n.file), side)), side, n.shot.recipe.film); });
}

// The photo itself, side 0 for all of it. The full picture is large: only one is kept, and not for long (run()).
std::shared_ptr<const Photo> Darkroom::light(Id photo, int side) {
    const auto p = room_.photo(photo);
    if (!p) throw std::runtime_error("That photo is no longer in the room.");
    if (!side) {
        std::lock_guard g(lock_);
        std::erase_if(lights_, [&](const auto& k) { return !k.side && k.id != photo; });
    }
    return keep<Photo>(lights_, photo, side, 6, [&] { return openPhoto(p->file, side); });
}

// Hanging.

Darkroom::Hung Darkroom::hang(const fs::path& file, const Recipe& recipe) {
    Hung out{file, {}, {}};
    try {
        check(recipe);
        const Photo photo = openPhoto(file, 1200);
        if (std::max(photo.fullWidth, photo.fullHeight) < smallest)
            throw std::runtime_error("This picture is too small for film. Its long side needs at least " + std::to_string(smallest) + " pixels.");
        PhotoRecord about;
        const auto name = file.filename().u8string();
        about.name.assign(name.begin(), name.end());
        about.width = photo.fullWidth, about.height = photo.fullHeight;
        about.captured = photo.captured;
        about.meter = meter(photo.linear);
        about.kelvin = photo.kelvin;
        out.clip = room_.hang(file, about, today(), recipe);
    } catch (const std::bad_alloc&) {
        out.trouble = "There isn't enough memory to open this picture.";
    } catch (const std::exception& e) {
        out.trouble = e.what();
    }
    return out;
}

void Darkroom::choose(const std::vector<Id>& negatives, const Recipe& recipe) {
    std::lock_guard g(lock_);  // so none can start developing in between
    if (running_ && !queue_.front()->stop && std::count(negatives.begin(), negatives.end(), queue_.front()->negative))
        throw std::runtime_error("This film is developing. Stop it to change your mind.");
    room_.choose(negatives, recipe);
}

Clip Darkroom::hangBeside(Id clip, const Recipe& recipe) { return room_.hangBeside(clip, recipe); }

Rgb8 Darkroom::proof(Id negative, const Recipe& recipe, int side) {
    const NegativeRecord n = need(negative, false);
    Shot shot = n.shot;
    shot.recipe = recipe;
    if (guest(recipe.film)) {
        check(recipe);
        const auto photo = room_.photo(n.photo);
        if (!photo) throw std::runtime_error("That photo is no longer in the room.");
        return printPicture(guestProof(photo->file, [&] { return light(n.photo, 1200); }, shot, side), recipe.film, {});
    }
    return printPicture(sketch(light(n.photo, side)->linear, shot), recipe.film, {});
}

// Developing.

void Darkroom::develop(Id negative) {
    const NegativeRecord n = need(negative, false);
    if (n.stage == Stage::Ready) throw std::runtime_error("This film is already developed.");
    const auto clips = room_.clipsOfNegative(negative);
    if (std::all_of(clips.begin(), clips.end(), [](const Clip& c) { return c.binned != 0; }))
        throw std::runtime_error("This film is in the bin. Put it back first.");
    {
        std::lock_guard g(lock_);
        for (const auto& j : queue_)
            if (j->negative == negative && !j->stop) return;
        auto job = std::make_shared<Job>();
        job->negative = job->work.negative = job->view.negative = negative;
        queue_.push_back(std::move(job));
    }
    wake_.notify_all();
}

void Darkroom::expect(Id negative) {
    const auto n = room_.negative(negative);
    if (!n || n->stage == Stage::Ready || !guest(n->shot.recipe.film)) return;
    const auto photo = room_.photo(n->photo);
    if (!photo) return;
    guestExpect(photo->file, n->shot.recipe.film, [file = photo->file, pixels = double(photo->width) * photo->height] {
        // 12 bytes a pixel, twice while it is turned upright, and something for everybody else.
        if (freeMemory() < pixels * 24 + 700e6) throw std::bad_alloc();
        return openPhoto(file);
    });
}

void Darkroom::stop(Id negative) {
    std::lock_guard g(lock_);
    for (size_t i = queue_.size(); i-- > 0;) {
        if (queue_[i]->negative != negative) continue;
        queue_[i]->stop = true;
        if (!i && running_) continue;  // the running one leaves by itself
        queue_.erase(queue_.begin() + ptrdiff_t(i));
        ended_.push_back({negative, Ended::Stopped, {}});
    }
}

std::vector<Work> Darkroom::work() const {
    std::lock_guard g(lock_);
    std::vector<Work> out;
    for (const auto& j : queue_)
        if (!j->stop) out.push_back(j->work);
    return out;
}

bool Darkroom::emerging(Emerging& out) const {
    std::lock_guard g(lock_);
    if (!running_ || queue_.front()->stop) return false;
    const Emerging& v = queue_.front()->view;
    const auto& tiles = queue_.front()->tiles;
    if (tiles.empty() || v.generation == out.generation) return false;
    const uint64_t before = v.generation - tiles.size();  // generations up to this one belong to earlier films
    const uint64_t known = std::clamp(out.generation, before, v.generation) - before;
    out = v;
    out.fresh.assign(tiles.begin() + ptrdiff_t(known), tiles.end());
    return true;
}

std::vector<Ended> Darkroom::ended() {
    std::lock_guard g(lock_);
    return std::exchange(ended_, {});
}

void Darkroom::busy(double seconds) {
    const int64_t until = now() + int64_t(std::clamp(seconds, 0., 5.) * 1000);
    int64_t seen = busyUntil_;
    while (seen < until && !busyUntil_.compare_exchange_weak(seen, until)) {}
}

void Darkroom::run() {
    try { room_.emptyBin(); } catch (const std::exception&) {}  // a full disk, say: next time
    std::unique_lock g(lock_);
    for (;;) {
        wake_.wait_for(g, std::chrono::seconds(20), [&] { return closing_ || !queue_.empty(); });
        if (closing_) return;
        // A full photo kept for close-ups takes hundreds of megabytes: let it go when nobody looks any more.
        std::erase_if(lights_, [](const auto& k) { return !k.side && Clock::now() - k.used > std::chrono::seconds(60); });
        if (queue_.empty()) continue;
        const std::shared_ptr<Job> job = queue_.front();
        running_ = job->work.developing = true;
        g.unlock();
        Ended end{job->negative, Ended::Ready, {}};
        try {
            if (changed_) changed_();
            developOne(*job);
        } catch (const Stopped&) {
            end.how = Ended::Stopped;
        } catch (const CardLost&) {
            end = {job->negative, Ended::Lost, "The graphics card stopped answering. Density has to start again to go on."};
        } catch (const std::bad_alloc&) {
            end = {job->negative, Ended::Failed, "There isn't enough memory to develop this photo. Close something and try again."};
        } catch (const std::exception& e) {
            end = {job->negative, Ended::Failed, e.what()};
        }
        g.lock();
        running_ = false;
        queue_.erase(queue_.begin());
        ended_.push_back(std::move(end));
        g.unlock();
        if (changed_) changed_();
        g.lock();
    }
}

void Darkroom::developOne(Job& job) {
    const NegativeRecord n = need(job.negative, false);
    if (n.stage == Stage::Ready) return;  // stopped and asked for again just as it was done: its file must stay
    const auto photo = room_.photo(n.photo);
    if (!photo) throw std::runtime_error("That photo is no longer in the room.");
    std::error_code e;
    const auto space = fs::space(n.file.parent_path(), e);
    if (!e && space.available < uint64_t(photo->width) * photo->height * 6 + (64u << 20))
        throw std::runtime_error("The disk is too full to keep this negative.");
    const auto stopping = [&] { if (job.stop) throw Stopped{}; };
    struct Mark {  // of a negative that the disk may not have yet, see Room::settle. Made beside the work, because it waits for the disk a little
        Room& room;
        const Id id;
        bool counts = false;
        std::future<void> made = std::async(std::launch::async, [this] { room.startNegative(id); });
        ~Mark() {
            if (counts) return;
            if (made.valid()) made.wait();
            try { room.settle(id); } catch (const std::exception&) {}  // nothing came of it
        }
    } mark{room_, n.id};
    const Film film = n.shot.recipe.film;
    Image linear;
    Shot shot = n.shot;
    if (!guest(film)) {
        Photo opened = openPhoto(photo->file);
        linear = std::move(opened.linear);
        shot.white = opened.white;
    }
    stopping();

    NegativeInfo info;
    info.shot = n.shot, info.emulsion = emulsionVersion;
    const auto begin = [&](int width, int height) {
        info.width = width, info.height = height;
        std::lock_guard g(lock_);
        Emerging& v = job.view;
        const double k = std::min(1., double(shownSide) / std::max(info.width, info.height));
        v.width = std::max(1, int(info.width * k + .5)), v.height = std::max(1, int(info.height * k + .5));
        const size_t p = size_t(v.width) * v.height;
        v.rgba.assign(p * 4, 0), job.sums.assign(p * 3, 0), job.counts.assign(p, 0);
        job.pace.clear();
        job.last = Clock::now();
    };
    const CrystalWatch watch = [&](const CrystalProgress& t) {
        stopping();
        info.crystals = t.crystals, info.developed = t.developed;
        const auto tile = Clock::now() - job.last;
        see(job, t);
        if (changed_) changed_();
        // Room for the screen and for close-ups between two tiles; never more than the film's own pace is lost.
        const auto until = Clock::now() + std::min<Clock::duration>(tile, std::chrono::milliseconds(150));
        while (Clock::now() < until && (waiting_ || now() < busyUntil_)) {
            stopping();
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        job.last = Clock::now();
    };
    std::unique_ptr<NegativeWriter> writer;  // packs what is there while the rest develops
    const auto guestFilm = [&] {
        GuestWatch w;
        w.size = [&](int width, int height) {
            begin(width, height);
            writer = std::make_unique<NegativeWriter>(info);
            Id next = 0;  // this one has its photo open; the one after it can begin with that
            {
                std::lock_guard g(lock_);
                if (queue_.size() > 1) next = queue_[1]->negative;
            }
            if (next) expect(next);
        };
        w.stop = [&] { return job.stop.load(); };
        w.rows = [&](int y, int rows, const Image& part) {
            CrystalProgress t;
            t.done = double(info.height - y) / std::max(info.height, 1);  // from the bottom up
            t.x = 0, t.y = y, t.width = info.width, t.height = rows, t.fullWidth = info.width, t.fullHeight = info.height, t.dye = part.data.data();
            watch(t);
            writer->rows(y, part);
        };
        guestDevelop(photo->file, [&] { return openPhoto(photo->file); }, shot, w);
    };
    Image dye;
    if (guest(film)) guestFilm();
    else begin(linear.width, linear.height), dye = latent::develop(std::move(linear), shot, watch, cpu_);
    stopping();
    {
        std::lock_guard g(lock_);
        job.work.finishing = true, job.work.secondsLeft = 0;
    }
    if (changed_) changed_();
    fs::remove(room_.negativePath(n.id), e);  // left by a run that failed or was stopped before the last line here
    Image look;
    if (writer) {
        look = writer->finish(room_.negativePath(n.id), 640, false);
        if (look.data.empty()) look = readNegative(room_.negativePath(n.id));  // a small one
        writer.reset();
    } else {
        writeNegative(room_.negativePath(n.id), dye, info, false);
        look = smaller(std::move(dye), 640, film);
    }
    fs::remove(room_.lookPath(n.id), e);
    keepPicture(room_.lookPath(n.id), negativePicture(look, film, grey(film)), 90, "negative");
    mark.made.get();
    disk::flush(room_.lookPath(n.id));  // the slow part of finishNegative, before the lock
    disk::flushFolder(room_.negativePath(n.id).parent_path());
    {
        std::lock_guard g(lock_);  // a stop() from here on comes too late, and so does the choose() it would allow
        stopping();
        room_.finishNegative(n.id, info.width, info.height, info.emulsion, info.crystals, info.developed);
        mark.counts = true;
    }
    settling_ = std::async(std::launch::async, [this, id = n.id, before = std::make_shared<std::future<void>>(std::move(settling_))] {
        if (before->valid()) before->wait();
        try { room_.settle(id); } catch (const std::exception&) {}  // the mark stays, and the room looks at it when it opens
    });
}

// Adds a tile to the shown negative.
void Darkroom::see(Job& job, const CrystalProgress& t) {
    const Film film = need(job.negative, false).shot.recipe.film;
    const bool black = grey(film);
    std::lock_guard g(lock_);
    Emerging& v = job.view;
    const auto column = [&](int x) { return int(int64_t(x) * v.width / t.fullWidth); };
    const auto line = [&](int y) { return int(int64_t(y) * v.height / t.fullHeight); };
    for (int j = 0; j < t.height; ++j)
        for (int i = 0; i < t.width; ++i) {
            const size_t p = size_t(line(t.y + j)) * v.width + column(t.x + i);
            const float* d = t.dye + (size_t(j) * t.width + i) * 3;
            for (int c = 0; c < 3; ++c) job.sums[p * 3 + c] += d[c];
            ++job.counts[p];
        }
    v.x = column(t.x), v.y = line(t.y);
    v.tileWidth = column(t.x + t.width - 1) - v.x + 1, v.tileHeight = line(t.y + t.height - 1) - v.y + 1;
    for (int y = v.y; y < v.y + v.tileHeight; ++y)
        for (int x = v.x; x < v.x + v.tileWidth; ++x) {
            const size_t p = size_t(y) * v.width + x;
            if (!job.counts[p]) continue;
            const float k = 1.f / float(job.counts[p]);
            const Vec3 l = lightTable(film, {job.sums[p * 3] * k, job.sums[p * 3 + 1] * k, job.sums[p * 3 + 2] * k}, black);
            for (int c = 0; c < 3; ++c) v.rgba[p * 4 + c] = uint8_t(std::lround(255 * encode(l[c])));
            v.rgba[p * 4 + 3] = 255;
        }
    if (t.loupe) {
        v.loupe = Image(t.loupeWidth, t.loupeHeight);
        std::copy_n(t.loupe, v.loupe.data.size(), v.loupe.data.begin());
        v.pitch = t.loupePitch;
    }
    v.generation = ++generation_;
    job.tiles.push_back({v.x, v.y, v.tileWidth, v.tileHeight});
    job.exact.push_back({t.x, t.y, t.width, t.height});
    job.pace.push_back({std::chrono::duration<double>(Clock::now() - job.last).count(), t.done});
    Work& w = job.work;
    w.done = t.done, w.crystals = t.crystals, w.developed = t.developed;
    w.secondsLeft = secondsLeft(job.pace);
}

// Printing.

Rgb8 Darkroom::preview(Id negative, const Adjust& a, int side) {
    return printPicture(*density(negative, side), need(negative, true).shot.recipe.film, a);
}

Rgb8 Darkroom::negativeLook(Id negative, int side) {
    const Film film = need(negative, true).shot.recipe.film;
    return negativePicture(*density(negative, side), film, grey(film));
}

Rgb8 Darkroom::original(Id photo, int side) const {
    const auto p = room_.photo(photo);
    if (!p) throw std::runtime_error("That photo is no longer in the room.");
    return asTaken(p->file, side);
}

Clip Darkroom::print(Id clip, const Adjust& a) {
    check(a);
    const auto c = room_.clip(clip);
    if (!c) throw std::runtime_error("That print is no longer in the room.");
    const NegativeRecord n = need(c->negative, true);
    const Film film = n.shot.recipe.film;
    const Pixels r = cropped(a.crop, n.width, n.height);
    const Image dye = readNegative(n.file, 0, r.x, r.y, r.width, r.height);
    // Beside their final place, so the room can move them in; names no other print uses.
    static std::atomic<uint64_t> serial{0};
    const std::string stem = "printing-" + std::to_string(now()) + "-" + std::to_string(++serial);
    const fs::path folder = n.file.parent_path(), full = folder / (stem + ".jpg"), small = folder / (stem + "-small.jpg");
    std::error_code e;
    try {
        keepPicture(full, printPicture(dye, film, a), 96, "print");
        keepPicture(small, printPicture(smaller(dye, 640, film), film, a), 90, "print");
        return room_.addPrint(clip, a, paperVersion, r.width, r.height, full, small, today());
    } catch (...) {
        fs::remove(full, e), fs::remove(small, e);
        throw;
    }
}

void Darkroom::save(Id print, SaveAs as, const fs::path& target, bool replace) const {
    const auto p = room_.print(print);
    if (!p) throw std::runtime_error("That print is no longer in the room.");
    savePrint(need(p->negative, true).file, p->adjust, as, target, replace);
}

double Darkroom::pixel(Id negative) const {
    const NegativeRecord n = need(negative, false);
    const auto photo = room_.photo(n.photo);
    if (!photo) throw std::runtime_error("That photo is no longer in the room.");
    return gate(n.shot.recipe.format) * 1000 / std::max(photo->width, photo->height);
}

// What a close look at a negative starts from. `blank`: one that isn't developed yet will do.
struct Darkroom::Focus {
    std::shared_ptr<const Photo> photo;
    std::shared_ptr<const gold::Veil> glow;
    Shot shot;
    double pitch = 0;                     // um per pixel of the photo
    std::vector<Emerging::Tile> developed;  // which of those are
};
Darkroom::Focus Darkroom::focus(Id negative, bool blank, const std::function<void()>& going) {
    Focus f;
    NegativeRecord n;
    {
        std::lock_guard g(lock_);  // so that recipe and tiles belong together
        n = need(negative, false);
        if (running_ && queue_.front()->negative == negative && !queue_.front()->stop) f.developed = queue_.front()->exact;
    }
    if (guest(n.shot.recipe.film)) throw std::runtime_error("This film's crystals can't be shown.");
    const bool ready = n.stage == Stage::Ready;
    if (ready && n.emulsion != emulsionVersion)
        throw std::runtime_error("This negative was made by an older version of Density, so its crystals can't be shown again.");
    if (!ready && !blank && f.developed.empty()) throw std::runtime_error("This film hasn't been developed yet.");
    going();
    f.photo = light(n.photo, 0);
    const Image& linear = f.photo->linear;
    f.shot = n.shot, f.shot.white = f.photo->white;
    f.pitch = gate(n.shot.recipe.format) * 1000 / std::max(linear.width, linear.height);
    if (ready) f.developed = {{0, 0, linear.width, linear.height}};
    going();
    {
        std::lock_guard g(lock_);
        if (glow_.negative == negative && glow_.recipe == n.shot.recipe) f.glow = glow_.light;
    }
    if (!f.glow && (f.glow = glowOf(linear, f.shot))) {
        std::lock_guard g(lock_);
        glow_ = {negative, n.shot.recipe, f.glow};
    }
    going();
    return f;
}

View Darkroom::closer(Id negative, double x, double y, double pitch, int width, int height, const Adjust* print, const std::atomic<bool>* stop) {
    if (print) check(*print);
    const auto going = [&] { if (stop && *stop) throw Stopped{}; };
    try {
        const Focus f = focus(negative, false, going);
        struct Wait {
            std::atomic<int>& n;
            explicit Wait(std::atomic<int>& n) : n(n) { ++n; }
            ~Wait() { --n; }
        } wait(waiting_);
        const Image& linear = f.photo->linear;
        const Image dye = latent::closer(linear, f.shot, x, y, pitch, width, height, cpu_, f.glow.get(), going);
        // Points lie on whole multiples of the pitch, as closer() puts them.
        const double k = f.pitch / pitch, left = std::round(x * linear.width * k - width / 2.), top = std::round(y * linear.height * k - height / 2.);
        const auto first = [&](int pixel, double from, int most) { return int(std::clamp(std::ceil(pixel * k - from - .5), 0., double(most))); };
        std::vector<uint8_t> seen(size_t(width) * height);
        for (const auto& t : f.developed) {
            const int from = first(t.x, left, width), to = first(t.x + t.width, left, width), end = first(t.y + t.height, top, height);
            for (int j = first(t.y, top, height); j < end; ++j) std::fill_n(seen.begin() + ptrdiff_t(j) * width + from, to - from, uint8_t(255));
        }
        const Film film = f.shot.recipe.film;
        const Rgb8 picture = print ? printCloseUp(dye, film, *print, k, seen) : negativePicture(dye, film, grey(film));
        View out{width, height, std::vector<uint8_t>(seen.size() * 4)};
        for (size_t p = 0; p < seen.size(); ++p) {
            if (!seen[p]) continue;
            std::copy_n(&picture.data[p * 3], 3, &out.rgba[p * 4]);
            out.rgba[p * 4 + 3] = 255;
        }
        return out;
    } catch (const Stopped&) {
        return {};
    }
}

std::vector<Grain> Darkroom::grains(Id negative, double x, double y, double width, double height, double slice, const std::atomic<bool>* stop) {
    try {
        const Focus f = focus(negative, true, [&] { if (stop && *stop) throw Stopped{}; });
        const Image& linear = f.photo->linear;
        std::vector<Grain> out = latent::grains(linear, f.shot, x, y, width, height, slice, f.glow.get());
        const double left = x * linear.width - width / f.pitch / 2, top = y * linear.height - height / f.pitch / 2;  // of the window, in pixels
        for (Grain& g : out) {
            const double u = std::clamp(left + g.x / f.pitch, 0., linear.width - .5), v = std::clamp(top + g.y / f.pitch, 0., linear.height - .5);
            g.reached = std::any_of(f.developed.begin(), f.developed.end(), [&](const auto& t) { return u >= t.x && u < t.x + t.width && v >= t.y && v < t.y + t.height; });
            g.developed = g.developed && g.reached;
        }
        return out;
    } catch (const Stopped&) {
        return {};
    }
}

void Darkroom::takeDown(Id clip) {
    const auto c = room_.clip(clip);
    room_.takeDown(clip);
    if (!c) return;
    const auto rest = room_.clipsOfNegative(c->negative);
    if (std::all_of(rest.begin(), rest.end(), [](const Clip& o) { return o.binned != 0; })) stop(c->negative);
}

void Darkroom::putBack(Id clip) { room_.putBack(clip); }
int Darkroom::emptyBin(int days) { return room_.emptyBin(days); }

// The checker.

Checkup checkup() {
    Checkup c;
#ifdef WITH_VULKAN
    try {
        c.card = deviceName(true);
        if (const auto slash = c.card.find(" / "); slash != std::string::npos) c.card.erase(0, slash + 3);
    } catch (const std::exception&) {}
#endif
    if (c.card.empty() || c.card.starts_with("CPU")) {
        c.card.clear();
        c.reason = "Density develops film on the graphics card, and it couldn't find one with a working Vulkan driver.";
        return c;
    }
    try {
        // The start of a grey frame of a photo's size. Super 8's time goes by its pixels, the larger films' by their area.
        const auto time = [](Format f, int w, int h, double most) {
            Shot shot;
            shot.recipe.format = f;
            Image grey(w, h);
            std::fill(grey.data.begin(), grey.data.end(), .18f);
            const auto start = Clock::now();
            const auto passed = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };
            double before = 0, first = 0, at = 0, seconds = 0;  // the first tile, and the last so far
            const CrystalWatch some = [&](const CrystalProgress& t) {
                at = t.done, seconds = passed();
                if (!first) first = at, before = seconds;
                if (seconds > before + most) throw Stopped{};
            };
            try { latent::develop(std::move(grey), shot, some); } catch (const Stopped&) {}
            return at > first ? before + (seconds - before) * (1 - first) / (at - first) : seconds;
        };
        time(Format::Super8, 1200, 800, .2);  // wakes the card up
        c.seconds[0] = time(Format::Super8, 4242, 2828, 1);
        c.seconds[1] = time(Format::ThirtyFive, 4242, 2828, 1);
        c.seconds[2] = c.seconds[1] * std::pow(gate(Format::Medium) / gate(Format::ThirtyFive), 2);
        c.ok = true;
    } catch (const std::exception&) {
        c.reason = c.card + " can't develop film: Density needs a card that calculates with 64-bit numbers. "
                            "Most NVIDIA and AMD cards from the last ten years do; many built-in ones don't.";
    }
    return c;
}

}  // namespace latent
