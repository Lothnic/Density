// The rules of the room, then everything that must not lose a photograph: crashes, full disks, strangers, threads.
#include "check.h"
#include "negativefile.h"
#include "room.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <thread>
#include <sqlite3.h>
#ifdef __linux__
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
using namespace latent;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

static void save(const fs::path& f, const std::string& s) { std::ofstream(f, std::ios::binary | std::ios::trunc) << s; }
static std::string load(const fs::path& f) {
    std::ifstream in(f, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
template <class F>
static std::string error(F f) {
    try { f(); } catch (const std::exception& e) { return e.what(); }
    return "";
}
static double ms(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
static void sql(const fs::path& room, const std::string& s) {  // behind the closed room's back
    sqlite3* h = nullptr;
    const auto f = (room / "library.db").u8string();
    CHECK(sqlite3_open(std::string(f.begin(), f.end()).c_str(), &h) == SQLITE_OK);
    char* why = nullptr;
    const bool ok = sqlite3_exec(h, s.c_str(), nullptr, nullptr, &why) == SQLITE_OK;
    if (!ok) std::fprintf(stderr, "%s\n", why);
    CHECK(ok);
    sqlite3_close(h);
}
static std::set<std::string> files(const fs::path& d) {
    std::set<std::string> out;
    for (const auto& e : fs::directory_iterator(d)) out.insert(e.path().filename().string());
    return out;
}

static fs::path base;
static const Day monday = "2026-12-21", tuesday = "2026-12-22";
static PhotoRecord about(const std::string& name = "a.jpg") {
    PhotoRecord p;
    p.name = name, p.width = 40, p.height = 30, p.captured = "2026-10-26T18:17:11", p.meter = 1.25, p.kelvin = 3187.5;
    return p;
}
static void develop(Room& r, Id negative, bool waits = true) {
    if (!waits) r.startNegative(negative);
    Image d(40, 30);
    std::fill(d.data.begin(), d.data.end(), .5f);
    NegativeInfo i;
    i.width = 40, i.height = 30, i.shot = r.negative(negative)->shot, i.emulsion = 1;
    writeNegative(r.negativePath(negative), d, i, waits);
    save(r.lookPath(negative), "look");
    r.finishNegative(negative, 40, 30, 3, 72000000001ull, 41000000003ull);
}
static Clip print(Room& r, Id clip, const Day& day, double brightness = 0) {
    static std::atomic<int> n{0};
    const fs::path a = base / ("full" + std::to_string(++n)), b = base / ("small" + std::to_string(n));
    save(a, "full"), save(b, "small");
    Adjust j;
    j.brightness = brightness, j.contrast = -.5, j.warmth = .25, j.crop = {.1, .2, .5, .6};
    const Clip c = r.addPrint(clip, j, 2, 20, 18, a, b, day);
    CHECK(!fs::exists(a) && !fs::exists(b));
    return c;
}
static std::vector<Id> ids(const std::vector<Clip>& c) {
    std::vector<Id> out;
    for (const Clip& x : c) out.push_back(x.id);
    return out;
}

static void rules(const fs::path& photo) {
    const fs::path dir = base / fs::path(u8"mørkerom 暗室");
    Clip a, b, c;
    uint32_t seed;
    {
        Room r(dir);
        CHECK(r.lines().empty() && r.line(monday).empty() && r.bin().empty() && !r.clip(1) && !r.photo(1) && !r.negative(1) && !r.print(1));
        a = r.hang(photo, about("ä 写真.JPG"), monday), b = r.hang(photo, about(), monday), c = r.hang(photo, about(), tuesday);
        CHECK(load(photo) == "original" && a.id && a.photo != b.photo && a.negative != b.negative);  // the same photo twice
        CHECK(a.stage == Stage::Waiting && a.look.empty() && !a.print && !a.binned && a.width == 40 && a.height == 30);
        const auto p = r.photo(a.photo);
        CHECK(p->name == "ä 写真.JPG" && load(p->file) == "original" && p->file.extension() == ".jpg" && p->width == 40);
        CHECK(p->captured == about().captured && p->meter == 1.25 && p->kelvin == 3187.5);
        CHECK(r.lines().size() == 2 && r.lines()[0].day == tuesday && r.lines()[1].clips == 2);
        CHECK(ids(r.line(monday)) == (std::vector{a.id, b.id}));
        const auto n = r.negative(a.negative);
        CHECK(n->shot.meter == 1.25 && n->shot.kelvin == 3187.5 && n->shot.seed && n->shot.recipe == Recipe{} && n->file == r.negativePath(a.negative));
        CHECK(n->shot.seed != r.negative(b.negative)->shot.seed);
        seed = n->shot.seed;

        const Recipe silver{Film::Silver, -1.5, Format::Super8, 2};
        r.choose(a.negative, silver);
        CHECK(r.negative(a.negative)->shot.recipe == silver && r.negative(a.negative)->shot.seed == seed);
        CHECK(!error([&] { r.choose(a.negative, {Film::Gold, 3}); }).empty() && !error([&] { r.choose(999, silver); }).empty());
        const Recipe before = r.negative(a.negative)->shot.recipe;  // many at once: all or none
        CHECK(!error([&] { r.choose({a.negative, 999}, {Film::Gold, 1}); }).empty() && r.negative(a.negative)->shot.recipe == before);
        CHECK(!error([&] { print(r, a.id, monday); }).empty());  // blank film

        // Half-finished work does not count.
        CHECK(!error([&] { r.finishNegative(a.negative, 40, 30, 1, 1, 1); }).empty());
        develop(r, a.negative);
        const auto done = r.negative(a.negative);
        CHECK(done->stage == Stage::Ready && done->crystals == 72000000001ull && done->developed == 41000000003ull && done->emulsion == 3 && done->made > 1700000000);
        CHECK(r.clip(a.id)->look == r.lookPath(a.negative) && r.clip(a.id)->stage == Stage::Ready);
        CHECK(!error([&] { r.choose(a.negative, {}); }).empty() && !error([&] { r.finishNegative(a.negative, 40, 30, 1, 1, 1); }).empty());

        // Beside: right after it, same photo, light and day; new film.
        const Clip d = r.hangBeside(a.id, {});
        CHECK(ids(r.line(monday)) == (std::vector{a.id, d.id, b.id}) && d.photo == a.photo && d.negative != a.negative && d.day == monday);
        const Shot s = r.negative(d.negative)->shot;
        CHECK(s.meter == 1.25 && s.kelvin == 3187.5 && s.seed && s.seed != seed && s.recipe == Recipe{});

        // First print on the clip itself, the next on today's line; both share the negative.
        const Clip p1 = print(r, a.id, tuesday, .5), p2 = print(r, a.id, tuesday, -.5);
        CHECK(p1.id == a.id && p1.day == monday && p1.width == 20 && p1.height == 18 && p1.look.string().ends_with("-small.jpg") && load(p1.look) == "small");
        CHECK(p2.id != a.id && p2.day == tuesday && p2.negative == a.negative && r.line(tuesday).back().id == p2.id);
        CHECK(ids(r.clipsOfNegative(a.negative)) == (std::vector{a.id, p2.id}) && ids(r.clipsOfPhoto(a.photo)) == (std::vector{a.id, d.id, p2.id}));
        const auto q = r.print(p1.print);
        CHECK(q->adjust.brightness == .5 && q->adjust.crop == (Crop{.1, .2, .5, .6}) && q->adjust.contrast == -.5 && q->adjust.warmth == .25);
        CHECK(q->paper == 2 && q->negative == a.negative && load(q->file) == "full" && q->made > 1700000000);

        // Taking down one print leaves the other its negative, until the last is gone from the bin too.
        r.takeDown(a.id), r.takeDown(d.id);
        CHECK(ids(r.line(monday)) == std::vector{b.id} && r.bin().size() == 2 && r.clip(a.id)->binned);
        CHECK(r.emptyBin() == 0 && r.emptyBin(1) == 0 && r.bin().size() == 2);
        r.putBack(a.id), r.putBack(d.id);
        CHECK(ids(r.line(monday)) == (std::vector{a.id, d.id, b.id}) && r.bin().empty());
        r.takeDown(a.id);
        const Clip p3 = print(r, a.id, tuesday);  // printing from the bin shows up
        CHECK(p3.day == tuesday && !p3.binned);
        CHECK(!error([&] { r.hangBeside(a.id, {}); }).empty());
        CHECK(r.emptyBin(0) == 1 && !r.clip(a.id) && !r.print(p1.print) && !fs::exists(q->file) && !fs::exists(q->small));
        CHECK(fs::exists(r.negativePath(a.negative)) && fs::exists(r.photo(a.photo)->file) && r.print(p2.print));
        CHECK(!error([&] { r.putBack(a.id); }).empty() && !error([&] { r.takeDown(a.id); }).empty());
        r.takeDown(p2.id), r.takeDown(p3.id);
        CHECK(r.emptyBin(0) == 2 && !r.negative(a.negative) && !fs::exists(r.negativePath(a.negative)) && !fs::exists(r.lookPath(a.negative)));
        CHECK(fs::exists(r.photo(a.photo)->file));  // d still uses it
        const fs::path copy = r.photo(a.photo)->file;
        r.takeDown(d.id);
        CHECK(r.photo(a.photo) && r.emptyBin(0) == 1 && !r.photo(a.photo) && !fs::exists(copy) && load(photo) == "original");
        c = r.hang(photo, about(), monday);
        CHECK(c.id > p3.id && c.photo > b.photo && c.negative > d.negative);

        for (const char* day : {"", "2026-1-2", "20261221", "2026-12-2x", "2026-12-211"}) CHECK(!error([&] { r.hang(photo, about(), day); }).empty());
        CHECK(!error([&] { r.hang(base / "nowhere.jpg", about(), monday); }).empty() && !error([&] { r.hang(base, about(), monday); }).empty());
        CHECK(files(dir / "originals").size() == 3 && r.missing().empty() && r.bytes() > 3 * 8);
        r.takeDown(c.id);
    }
    // Everything is still there, ids of deleted rows are not used again even when they were the last.
    { Room r(dir); CHECK(r.clip(b.id) && r.clip(c.id)->binned && r.emptyBin(0) == 1); }
    Room r(dir);
    CHECK(r.hang(photo, about(), monday).id > c.id);
    // Thirty days.
    const Id x = r.line(monday)[0].id;
    r.takeDown(x);
    const int64_t when = r.clip(x)->binned;
    r.takeDown(x);
    CHECK(r.clip(x)->binned == when && r.bin().size() == 1 && r.emptyBin(30) == 0);
}

static void thirtyDays(const fs::path& photo) {
    const fs::path dir = base / "thirty";
    Clip a, b;
    { Room r(dir); a = r.hang(photo, about(), monday), b = r.hang(photo, about(), monday), r.takeDown(a.id), r.takeDown(b.id); }
    sql(dir, "update clips set binned = binned - 86400 * 31 where id = " + std::to_string(a.id) + "; update clips set binned = binned - 86400 * 29 where id = " + std::to_string(b.id));
    Room r(dir);
    CHECK(r.emptyBin() == 1 && !r.clip(a.id) && r.clip(b.id));
}

static void places(const fs::path& photo) {
    const fs::path dir = base / "places";
    std::vector<Id> order;
    Clip a, other;
    {
        Room r(dir);
        a = r.hang(photo, about(), monday), order = {a.id, r.hang(photo, about(), monday).id}, other = r.hang(photo, about(), tuesday);
        const auto beside = [&](Id by) { order.insert(std::find(order.begin(), order.end(), by) + 1, r.hangBeside(by, {}).id); };
        // Always beside the same one, always beside the newest, at random: nobody else moves.
        std::map<Id, double> before;
        std::minstd_rand random(5);
        for (int i = 0; i < 400; ++i) {
            beside(i < 200 ? a.id : i < 300 ? *std::max_element(order.begin(), order.end()) : order[random() % order.size()]);
            if (i % 20) continue;
            const auto line = r.line(monday);
            CHECK(ids(line) == order);
            for (const Clip& x : line) {
                CHECK(!before.contains(x.id) || before[x.id] == x.place);
                before[x.id] = x.place;
            }
        }
        r.takeDown(order[1]);
    }
    // No number left between the first and the second, which is in the bin: the line is spaced out anew, in order.
    sql(dir, "update clips set place = 0.99999999999999988 + 0 * place where id = " + std::to_string(a.id) + "; update clips set place = 1 where id = " + std::to_string(order[1]));
    Room r(dir);
    const Id gone = order[1];
    order.insert(order.begin() + 1, r.hangBeside(a.id, {}).id);
    r.putBack(gone);
    CHECK(ids(r.line(monday)) == order && r.clip(other.id)->place == other.place);
}

static void crashes(const fs::path& photo) {
    const fs::path dir = base / "crashes";
    Clip a, b;
    { Room r(dir); a = r.hang(photo, about(), monday), b = r.hang(photo, about(), monday), develop(r, a.negative), print(r, a.id, monday); }
    // Files without rows: every kind a crash leaves goes, everything else stays.
    const auto n = [](Id i) { return std::to_string(i); };
    for (const std::string& f : {"originals/" + n(b.photo + 1) + ".jpg", std::string("originals/123456789.part"), "negatives/" + n(b.negative) + ".negative",
                                 "negatives/" + n(b.negative) + ".jpg", "negatives/" + n(b.negative) + ".negative.77.part", std::string("negatives/.latent-5.part"),
                                 std::string("negatives/printing-1-2.jpg"), std::string("negatives/printing-1-2-small.jpg"), std::string("prints/2.jpg"), std::string("prints/2-small.jpg")}) save(dir / f, "x");
    const std::vector<std::string> foreign{"originals/holiday.jpg", "originals/01.jpg", "originals/7 copy.jpg", "originals/9.jpg.bak", "negatives/3.txt", "prints/notes.txt", "prints/2-large.jpg", "mine.txt"};
    for (const auto& f : foreign) save(dir / f, "x");
    fs::create_directory(dir / "prints" / "5.jpg");
    {
        Room r(dir);
        CHECK(files(dir / "originals") == (std::set<std::string>{"1.jpg", "2.jpg", "holiday.jpg", "01.jpg", "7 copy.jpg", "9.jpg.bak"}));
        CHECK(files(dir / "negatives") == (std::set<std::string>{"1.negative", "1.jpg", "3.txt"}));
        CHECK(files(dir / "prints") == (std::set<std::string>{"1.jpg", "1-small.jpg", "notes.txt", "2-large.jpg", "5.jpg"}));
        for (const auto& f : foreign) CHECK(load(dir / f) == "x");
        develop(r, b.negative);  // and the work can be done again
        CHECK(r.missing().empty());
    }
    // Rows without files: said, not fatal, and the rest works.
    fs::remove(dir / "originals/1.jpg"), fs::remove(dir / "negatives/2.negative"), fs::remove(dir / "prints/1-small.jpg");
    {
        Room r(dir);
        CHECK(r.missing().size() == 3 && r.line(monday).size() == 2 && r.photo(a.photo) && r.negative(b.negative)->stage == Stage::Ready);
        CHECK(error([&] { readNegative(r.negative(b.negative)->file); }).find("missing") != std::string::npos);
        r.takeDown(a.id), r.takeDown(b.id);
        CHECK(r.emptyBin(0) == 2 && r.missing().empty());
    }
    // An older library.db over newer files: nothing is deleted, nothing collides.
    const fs::path old = base / "older";
    { Room r(old); r.hang(photo, about(), monday); }
    fs::copy_file(old / "library.db", base / "backup.db");
    { Room r(old); for (int i = 0; i < 4; ++i) r.hang(photo, about(), monday); }
    fs::copy_file(base / "backup.db", old / "library.db", fs::copy_options::overwrite_existing);
    {
        Room r(old);
        CHECK(files(old / "originals") == std::set<std::string>{"1.jpg"} && files(old / "lost" / "originals").size() == 4);
        r.hang(photo, about(), monday);
        CHECK(r.line(monday).size() == 2);
    }
    // No library.db at all: refused, and the photographs are left alone.
    fs::remove(old / "library.db");
    CHECK(error([&] { Room r(old); }).find("missing") != std::string::npos && error([&] { Room r(old); }).find("missing") != std::string::npos);
    CHECK(files(old / "originals").size() == 2 && !fs::exists(old / "library.db"));
}

static void strangers(const fs::path& photo) {
    const fs::path dir = base / "strangers";
    {
        Room r(dir);
        r.hang(photo, about(), monday);
        CHECK(error([&] { Room again(dir); }).find("already open") != std::string::npos);
        CHECK(r.hang(photo, about(), monday).id);
    }
    // From a newer version: refused, not a byte changed, and its files are not swept.
    sql(dir, "pragma user_version = 99");
    save(dir / "originals/3.jpg", "x");
    const std::string whole = load(dir / "library.db");
    CHECK(error([&] { Room r(dir); }).find("newer") != std::string::npos);
    CHECK(load(dir / "library.db") == whole && fs::exists(dir / "originals/3.jpg"));
    // Damaged, or something else.
    save(dir / "library.db", "this was a library once, and now it is a text that is long enough to be no database header at all...........");
    CHECK(!error([&] { Room r(dir); }).empty() && fs::exists(dir / "originals/1.jpg") && fs::exists(dir / "originals/3.jpg"));
    fs::create_directories(base / "other");
    sql(base / "other", "create table t(x)");
    CHECK(error([&] { Room r(base / "other"); }).find("not from Density") != std::string::npos);
    save(base / "file", "x");
    CHECK(!error([&] { Room r(base / "file"); }).empty());
}

static void threads(const fs::path& photo) {
    Room r(base / "threads");
    const Clip first = r.hang(photo, about(), monday);
    develop(r, first.negative);
    std::atomic<int> failed{0};
    std::vector<std::thread> t;
    for (int k = 0; k < 8; ++k) t.emplace_back([&, k] {
        for (int i = 0; i < 12; ++i) try {
                if (k < 2) { const Clip c = r.hang(photo, about(), monday); develop(r, c.negative); print(r, c.id, tuesday); }
                else if (k < 4) { const Clip c = r.hangBeside(first.id, {}); r.takeDown(c.id); if (i % 2) r.putBack(c.id); }
                else if (k == 4) print(r, first.id, tuesday);
                else if (k == 5) r.emptyBin(30), r.bytes(), r.bin();
                else for (const Line& l : r.lines()) for (const Clip& c : r.line(l.day)) if (!r.negative(c.negative) || !r.photo(c.photo)) ++failed;
            } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()), ++failed; }
    });
    for (auto& x : t) x.join();
    CHECK(failed == 0 && r.line(monday).size() == 1 + 24 + 12 && r.line(tuesday).size() == 11 && r.bin().size() == 12 && r.missing().empty());
    std::set<double> places;
    for (const Clip& c : r.line(monday)) places.insert(c.place);
    CHECK(places.size() == 37);
}

static void threeYears(const fs::path& photo) {
    const fs::path dir = base / "years";
    { Room r(dir); r.hang(photo, about(), "2023-12-31"); }
    // 10,000 clips on 700 days, one of them with 300, most developed and printed.
    sql(dir, "begin; with recursive i(n) as (select 2 union all select n + 1 from i where n < 10001) insert into photos select n, 'IMG_' || n || '.jpg', n || '.jpg', 4000, 3000, '2024-05-05T10:00:00', 0.5, 5200, 1700000000 from i;"
             "insert into negatives select id, id, 0, 0, 1, 0, 0.5, 5200, id, id % 10 <> 0, 4000, 3000, 1, 72000000000, 40000000000, 1700000000 from photos where id > 1;"
             "insert into prints select id, id, 0, 0, 0, 0, 0, 1, 1, 1, 4000, 3000, 1700000000 from negatives where id > 1 and ready;"
             "insert into clips select id, date('2024-01-01', '+' || (case when id < 302 then 500 else id * 7919 % 700 end) || ' days'), id, id, case when ready then id end, 0 from negatives where id > 1; commit");
    auto t = Clock::now();
    Room r(dir);
    const double open = ms(t);
    const auto best = [](auto f) { double b = 1e9; for (int i = 0; i < 7; ++i) { const auto t = Clock::now(); f(); b = std::min(b, ms(t)); } return b; };
    CHECK(r.lines().size() == 701 && r.line("2025-05-15").size() >= 300);
    const double lines = best([&] { r.lines(); }), large = best([&] { r.line("2025-05-15"); }), usual = best([&] { r.line("2024-03-03"); });
    const double hang = best([&] { r.hang(photo, about(), tuesday); }), down = best([&] { r.takeDown(r.line(tuesday)[0].id); }), empty = best([&] { r.bin(); });
    std::printf("  10,000 clips: open %.0f ms, lines() %.2f ms, a line of %zu %.2f ms, of %zu %.2f ms; hang %.1f ms, take down %.1f ms, bin %.2f ms\n", open, lines,
                r.line("2025-05-15").size(), large, r.line("2024-03-03").size(), usual, hang, down, empty);
    CHECK(lines < 20 && large < 5 && usual < 5);
}

// The power went before the disk had a negative that already counted.
static void powerCut(const fs::path& photo) {
    const fs::path dir = base / "cut";
    const auto path = [&](Id id, const char* end) { return dir / "negatives" / (std::to_string(id) + end); };
    std::vector<Id> n;
    std::vector<Clip> clips;
    {
        Room r(dir);
        for (int i = 0; i < 7; ++i) clips.push_back(r.hang(photo, about(), monday)), n.push_back(clips.back().negative);
        for (int i = 0; i < 6; ++i) {
            develop(r, n[size_t(i)], false);
            CHECK(r.negative(n[size_t(i)])->stage == Stage::Ready && fs::exists(path(n[size_t(i)], ".fresh")));
        }
        r.startNegative(n[6]);                                                              // and this one was still developing
        r.settle(n[0]), r.settle(n[0]), r.settle(999);
        CHECK(!fs::exists(path(n[0], ".fresh")) && r.negative(n[0])->stage == Stage::Ready);
        print(r, clips[1].id, monday);                                                      // settles it first
        CHECK(!fs::exists(path(n[1], ".fresh")));
        r.takeDown(clips[5].id), r.emptyBin(0), r.settle(n[5]);                             // nothing left to settle
        CHECK(!fs::exists(path(n[5], ".fresh")) && !fs::exists(path(n[5], ".negative")));
    }
    save(path(n[2], ".negative"), "");                                                      // what a file system may leave: nothing,
    const std::string whole = load(path(n[3], ".negative"));
    save(path(n[3], ".negative"), whole.substr(0, whole.size() - 9) + std::string(9, '\0'));  // or zeros at the end
    const uint32_t seed = [&] {
        Room r(dir);
        CHECK(r.negative(n[0])->stage == Stage::Ready && r.negative(n[1])->stage == Stage::Ready && r.negative(n[4])->stage == Stage::Ready);
        for (int i : {2, 3, 6}) CHECK(r.negative(n[size_t(i)])->stage == Stage::Waiting && r.clip(clips[size_t(i)].id)->look.empty());
        CHECK(files(dir / "negatives").size() == 6 && r.missing().empty());
        return r.negative(n[2])->shot.seed;
    }();
    Room r(dir);
    CHECK(r.negative(n[2])->shot.seed == seed);
    r.choose(n[2], {Film::Silver, 1}), develop(r, n[2]), develop(r, n[3], false), r.settle(n[3]);
    CHECK(r.negative(n[2])->stage == Stage::Ready && r.negative(n[3])->stage == Stage::Ready && files(dir / "negatives").size() == 10);
}

#ifdef __linux__
// A child works in the room until it is killed; `go` says it has started.
static int worker(const fs::path& dir) {
    Room r(dir);
    save(fs::path(dir) += ".go", "");
    for (;;) {
        const Clip c = r.hang(base / "big.jpg", about(), monday);
        develop(r, c.negative, c.id % 2);
        if (c.id % 4 == 0) r.settle(c.negative);
        const Clip d = print(r, c.id, monday), e = print(r, d.id, tuesday);
        r.hangBeside(c.id, {});
        r.takeDown(e.id);
        if (c.id % 3 == 0) r.takeDown(c.id), r.emptyBin(0);
    }
}

static void kills() {
    const fs::path dir = base / "killed";
    save(base / "big.jpg", std::string(3 << 20, 'x'));
    size_t swept = 0, clips = 0;
    std::minstd_rand random(11);
    for (int k = 0; k < 25; ++k) {
        fs::remove(fs::path(dir) += ".go");
        const pid_t p = fork();
        if (!p) {
            execl("/proc/self/exe", "test", "--work", base.c_str(), dir.c_str(), nullptr);
            _exit(9);
        }
        while (!fs::exists(fs::path(dir) += ".go")) usleep(500);
        if (k < 3) CHECK(error([&] { Room r(dir); }).find("already open") != std::string::npos);  // another program has it
        usleep(useconds_t(random() % 90000));
        kill(p, SIGKILL);
        waitpid(p, nullptr, 0);
        const auto count = [&] { return files(dir / "originals").size() + files(dir / "negatives").size() + files(dir / "prints").size(); };
        const size_t before = count();
        Room r(dir);  // the lock died with the program
        swept += before - count();
        // Rows and files say the same, both ways.
        CHECK(r.missing().empty() && !fs::exists(dir / "lost"));
        std::set<Id> photos, ready, prints;
        std::vector<Clip> all = r.bin();
        for (const Line& l : r.lines()) for (const Clip& c : r.line(l.day)) all.push_back(c);
        for (const Clip& c : all) {
            photos.insert(c.photo);
            if (c.stage == Stage::Ready) {
                ready.insert(c.negative);
                CHECK(readNegative(r.negative(c.negative)->file).width == 40);
            }
            if (c.print) prints.insert(c.print);
            CHECK(fs::file_size(r.photo(c.photo)->file) == 3 << 20);
        }
        CHECK(files(dir / "originals").size() == photos.size() && files(dir / "negatives").size() == ready.size() * 2 && files(dir / "prints").size() == prints.size() * 2);
        clips = all.size();
        for (const Clip& c : all) if (!c.binned) r.takeDown(c.id);  // keep the disk small
        if (k % 4 == 3) r.emptyBin(0);
    }
    std::printf("  killed 25 times: %zu leftovers swept, %zu clips at the end\n", swept, clips);
}

// Every write fails from some point on: the call throws, the room is as before, and works again afterwards.
static void fullDisk(const fs::path& photo) {
    const fs::path dir = base / "full";
    Room r(dir);
    const Clip a = r.hang(photo, about(), monday);
    develop(r, a.negative);
    signal(SIGXFSZ, SIG_IGN);
    rlimit old{}, none{};
    getrlimit(RLIMIT_FSIZE, &old);
    const fs::path f = base / "f.jpg", s = base / "s.jpg";
    save(f, "full"), save(s, "small");
    for (rlim_t size : {rlim_t(0), rlim_t(4), rlim_t(600), rlim_t(5000), rlim_t(20000)}) {
        none = old, none.rlim_cur = size;
        const size_t had = r.line(monday).size();
        setrlimit(RLIMIT_FSIZE, &none);
        const bool hung = error([&] { r.hang(photo, about(), monday); }).empty(), printed = error([&] { r.addPrint(a.id, {}, 1, 1, 1, f, s, monday); }).empty();
        setrlimit(RLIMIT_FSIZE, &old);
        CHECK(!hung && !printed && load(f) == "full" && load(s) == "small");
        CHECK(r.line(monday).size() == had && !r.clip(a.id)->print && r.missing().empty() && files(dir / "originals").size() == had && files(dir / "prints").empty());
        r.hang(photo, about(), monday);
    }
    CHECK(r.addPrint(a.id, {}, 1, 1, 1, f, s, monday).id == a.id);
}
#endif

int main(int argc, char** argv) {
#ifdef __linux__
    if (argc == 4) return base = argv[2], worker(argv[3]);
#endif
    (void)argc, (void)argv;
    base = fs::temp_directory_path() / ("latent-room-" + std::to_string(std::random_device{}()));
    fs::create_directories(base);
    const fs::path photo = base / fs::path(u8"фото ø.JPG");
    save(photo, "original");
    fs::permissions(photo, fs::perms::owner_read);  // a read-only original can still be hung and its copy deleted
    const auto part = [](const char* name, const std::function<void()>& f) { const auto t = Clock::now(); f(); std::printf("  %s, %.1f s\n", name, ms(t) / 1000); };
    part("rules", [&] { rules(photo); });
    part("thirty days", [&] { thirtyDays(photo); });
    part("places", [&] { places(photo); });
    part("crashes", [&] { crashes(photo); });
    part("strangers", [&] { strangers(photo); });
    part("threads", [&] { threads(photo); });
    part("three years", [&] { threeYears(photo); });
#ifdef __linux__
    part("power cut", [&] { powerCut(photo); });
    part("kills", [&] { kills(); });
    part("full disk", [&] { fullDisk(photo); });
#endif
    fs::remove_all(base);
    std::puts("room ok");
}
