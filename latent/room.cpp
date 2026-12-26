// Rows and files agree because files come first: a new file is flushed to the disk before the transaction that names it
// commits, and a file is deleted only after the transaction that forgets it has. A crash can therefore only leave files
// without a row, and sweep() removes those on open. The one exception are negatives, which may count before the disk has all of them:
// a file ID.fresh stands beside them that long, flushed before the transaction, and recover() looks at those on open.
//
// SQLite writes a WAL: a commit then waits for the disk once instead of three times (10 ms against 32 on a busy laptop),
// and choices are committed as they are made. The exclusive lock spares WAL its shared memory, so it works on any disk.
// synchronous=full makes a commit survive a power cut, which deleting files relies on. Closing folds library.db-wal back
// into library.db; whoever copies the folder of an open room must take both.
#include "room.h"
#include "disk.h"
#include "negativefile.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <mutex>
#include <random>
#include <stdexcept>
#include <unordered_set>
#include <variant>
#include <sqlite3.h>

namespace fs = std::filesystem;

namespace latent {
namespace {
// Step i takes a room from version i to i + 1. Append only; a published step never changes. Film and format are stored
// as the numbers of their enums.
const char* const migrations[] = {
    "create table photos(id integer primary key autoincrement, name text not null, file text not null,"
    " width integer not null, height integer not null, captured text not null, meter real not null, kelvin real not null,"
    " made integer not null) strict;"
    "create table negatives(id integer primary key autoincrement, photo integer not null references photos(id),"
    " film integer not null, exposure real not null, format integer not null, push integer not null, meter real not null,"
    " kelvin real not null, seed integer not null, ready integer not null default 0, width integer not null default 0,"
    " height integer not null default 0, emulsion integer not null default 0, crystals integer not null default 0,"
    " developed integer not null default 0, made integer not null) strict;"
    "create table prints(id integer primary key autoincrement, negative integer not null references negatives(id),"
    " brightness real not null, contrast real not null, warmth real not null, x real not null, y real not null,"
    " w real not null, h real not null, paper integer not null, width integer not null, height integer not null,"
    " made integer not null) strict;"
    "create table clips(id integer primary key autoincrement, day text not null, place real not null,"
    " negative integer not null references negatives(id), print integer unique references prints(id),"
    " binned integer not null default 0) strict;"
    "create index clips_day on clips(day, place, binned);"
    "create index clips_negative on clips(negative);"
    "create index clips_binned on clips(binned) where binned <> 0;"
    "create index negatives_photo on negatives(photo);"
    "create index prints_negative on prints(negative);"
};
constexpr int newest = int(std::size(migrations));
constexpr int application = 0x4c41544e;  // "LATN", in the database's header

int64_t now() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
std::string utf8(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
void checkDay(const Day& d) {
    bool ok = d.size() == 10;
    for (size_t i = 0; ok && i < 10; ++i) ok = i == 4 || i == 7 ? d[i] == '-' : d[i] >= '0' && d[i] <= '9';
    if (!ok) throw std::invalid_argument("A day is written YYYY-MM-DD");
}

struct Row {
    sqlite3_stmt* s;
    int64_t whole(int i) const { return sqlite3_column_int64(s, i); }
    int number(int i) const { return sqlite3_column_int(s, i); }
    double real(int i) const { return sqlite3_column_double(s, i); }
    std::string text(int i) const {
        const auto* t = sqlite3_column_text(s, i);
        return t ? std::string(reinterpret_cast<const char*>(t), size_t(sqlite3_column_bytes(s, i))) : "";
    }
};
using Value = std::variant<int64_t, double, std::string>;

struct Db {
    sqlite3* h = nullptr;
    ~Db() { sqlite3_close(h); }
    [[noreturn]] void fail() const {
        switch (sqlite3_errcode(h) & 0xff) {
        case SQLITE_FULL: throw std::runtime_error("The disk is full: the room could not be saved.");
        case SQLITE_BUSY: case SQLITE_LOCKED: throw std::runtime_error("This room is already open in another copy of Density.");
        case SQLITE_CORRUPT: case SQLITE_NOTADB: throw std::runtime_error("The room's library.db is damaged.");
        case SQLITE_READONLY: case SQLITE_CANTOPEN: case SQLITE_PERM: throw std::runtime_error("The room's folder cannot be written to.");
        }
        throw std::runtime_error(std::string("The room could not be saved or read: ") + sqlite3_errmsg(h));
    }
    void exec(const char* sql) const { if (sqlite3_exec(h, sql, nullptr, nullptr, nullptr) != SQLITE_OK) fail(); }
    void query(const std::string& sql, const std::vector<Value>& args, const std::function<void(const Row&)>& each) const {
        sqlite3_stmt* s = nullptr;
        if (sqlite3_prepare_v2(h, sql.c_str(), int(sql.size()), &s, nullptr) != SQLITE_OK) fail();
        const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> own(s, sqlite3_finalize);
        for (int i = 0; i < int(args.size()); ++i) {
            if (auto* v = std::get_if<int64_t>(&args[i])) sqlite3_bind_int64(s, i + 1, *v);
            else if (auto* d = std::get_if<double>(&args[i])) sqlite3_bind_double(s, i + 1, *d);
            else if (auto* t = std::get_if<std::string>(&args[i])) sqlite3_bind_text(s, i + 1, t->data(), int(t->size()), SQLITE_TRANSIENT);
        }
        int rc;
        while ((rc = sqlite3_step(s)) == SQLITE_ROW) each(Row{s});
        if (rc != SQLITE_DONE) fail();
    }
    int64_t run(const std::string& sql, const std::vector<Value>& args = {}) const {  // the new row's id
        query(sql, args, [](const Row&) {});
        return sqlite3_last_insert_rowid(h);
    }
    int64_t number(const std::string& sql, const std::vector<Value>& args = {}) const {  // 0 without a row
        int64_t v = 0;
        query(sql, args, [&](const Row& r) { v = r.whole(0); });
        return v;
    }
};

// Undone, files included, unless commit() came through.
struct Change {
    const Db& db;
    bool done = false;
    std::vector<std::function<void()>> undo;
    explicit Change(const Db& db) : db(db) { db.exec("begin immediate"); }
    Change(const Change&) = delete;
    void commit() { db.exec("commit"), done = true; }
    ~Change() {
        if (done) return;
        sqlite3_exec(db.h, "rollback", nullptr, nullptr, nullptr);
        for (auto it = undo.rbegin(); it != undo.rend(); ++it) try { (*it)(); } catch (...) {}
    }
};

uint32_t newSeed() {
    static thread_local std::random_device random;
    for (;;) if (const uint32_t s = random()) return s;
}

const std::string clipColumns =
    "select c.id, c.day, c.place, n.photo, c.negative, c.print, n.ready, c.binned,"
    " case when c.print is not null then p.width when n.ready then n.width else f.width end,"
    " case when c.print is not null then p.height when n.ready then n.height else f.height end"
    " from clips c join negatives n on n.id = c.negative join photos f on f.id = n.photo left join prints p on p.id = c.print ";
}  // namespace

struct Room::State {
    fs::path folder, originals, negatives, prints;
    Db db;
    mutable std::mutex lock;  // around every use of db

    fs::path negative(Id id) const { return negatives / (std::to_string(id) + ".negative"); }
    fs::path fresh(Id id) const { return negatives / (std::to_string(id) + ".fresh"); }  // Density 0.2.0 leaves such a file alone
    fs::path look(Id id) const { return negatives / (std::to_string(id) + ".jpg"); }
    fs::path print(Id id) const { return prints / (std::to_string(id) + ".jpg"); }
    fs::path small(Id id) const { return prints / (std::to_string(id) + "-small.jpg"); }

    std::vector<Clip> clips(const std::string& where, const std::vector<Value>& args) const {
        std::vector<Clip> out;
        db.query(clipColumns + where, args, [&](const Row& r) {
            Clip c;
            c.id = r.whole(0), c.day = r.text(1), c.place = r.real(2), c.photo = r.whole(3), c.negative = r.whole(4), c.print = r.whole(5);
            c.stage = r.number(6) ? Stage::Ready : Stage::Waiting;
            c.binned = r.whole(7), c.width = r.number(8), c.height = r.number(9);
            if (c.print) c.look = small(c.print);
            else if (c.stage == Stage::Ready) c.look = look(c.negative);
            out.push_back(std::move(c));
        });
        return out;
    }
    Clip need(Id clip) const {
        auto c = clips("where c.id = ?", {clip});
        if (c.empty()) throw std::runtime_error("That photograph is no longer in the room.");
        return c[0];
    }
    double end(const Day& day) const {  // also past what is in the bin: it may come back
        double last = 0;
        db.query("select max(place) from clips where day = ?", {day}, [&](const Row& r) { last = r.real(0); });
        return std::floor(last) + 1;
    }
    // Right after `clip`, before whatever follows it, taken down or not.
    double beside(const Clip& clip) const {
        for (bool again : {false, true}) {
            double a = 0, b = 0;
            Id next = 0;
            db.query("select place from clips where id = ?", {clip.id}, [&](const Row& r) { a = r.real(0); });
            db.query("select place, id from clips where day = ? and place > ? order by place limit 1", {clip.day, a},
                     [&](const Row& r) { b = r.real(0), next = r.whole(1); });
            if (!next) return std::floor(a) + 1;
            // Whoever adds one here will likely add another on the same side of it: leave the room there. That makes
            // hundreds of places between two neighbours where halving would make about fifty.
            const double place = next > clip.id ? b - (b - a) / 16 : a + (b - a) / 16;
            if (place > a && place < b) return place;
            if (again) break;
            // Out of numbers: space this line out anew, in the same order.
            std::vector<Id> ids;
            db.query("select id from clips where day = ? order by place", {clip.day}, [&](const Row& r) { ids.push_back(r.whole(0)); });
            for (size_t i = 0; i < ids.size(); ++i) db.run("update clips set place = ? where id = ?", {double(i + 1), ids[i]});
        }
        throw std::logic_error("no place on the line");
    }
    Id film(Id photo, const Recipe& r) const {  // a blank negative
        return db.run("insert into negatives(photo, film, exposure, format, push, meter, kelvin, seed, made)"
                      " select id, ?, ?, ?, ?, meter, kelvin, ?, ? from photos where id = ?",
                      {int64_t(r.film), r.exposure, int64_t(r.format), int64_t(r.push), int64_t(newSeed()), now(), photo});
    }
    Id hangUp(const Day& day, double place, Id negative) const {
        return db.run("insert into clips(day, place, negative) values(?, ?, ?)", {day, place, negative});
    }

    void open();
    void recover();
    void sweep();
    void settle(Id id) const;  // `lock` isn't needed
};

void Room::State::open() {
    const fs::path file = folder / "library.db";
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    const bool fresh = ec || !size;
    if (fresh)  // sweeping with an empty library would delete everything
        for (const fs::path& d : {originals, negatives, prints})
            if (fs::exists(d, ec) && !fs::is_empty(d, ec))
                throw std::runtime_error("The room's library.db is missing, but its photographs are still there. Put library.db back to open it.");
    fs::create_directories(folder, ec);
    if (sqlite3_open_v2(utf8(file).c_str(), &db.h, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) db.fail();
    // The lock is SQLite's own, held until this connection closes; the system drops it when the program dies.
    db.exec("pragma locking_mode = exclusive; pragma foreign_keys = on; begin exclusive");
    const int64_t version = db.number("pragma user_version"), owner = db.number("pragma application_id");
    if (version > newest && owner == application)
        throw std::runtime_error("This room was made by a newer version of Density. Update Density to open it; nothing was changed.");
    if (version < 0 || (owner != application && (version || db.number("select count(*) from sqlite_master"))))
        throw std::runtime_error("The room's library.db is not from Density.");
    for (int64_t v = version; v < newest; ++v) db.exec(migrations[v]);
    if (version < newest)
        db.exec(("pragma user_version = " + std::to_string(newest) + "; pragma application_id = " + std::to_string(application)).c_str());
    db.exec("commit; pragma journal_mode = wal; pragma synchronous = full");
    for (const fs::path& d : {originals, negatives, prints}) fs::create_directory(d);
    if (fresh) disk::flushFolder(folder);
    recover();
    sweep();
}

void Room::State::settle(Id id) const {
    std::error_code ec;
    if (!fs::exists(fresh(id), ec)) return;
    try {
        disk::flush(negative(id));
        disk::flushFolder(negatives);
    } catch (const std::runtime_error&) {
        if (fs::exists(negative(id), ec)) throw;  // it left the bin meanwhile
    }
    fs::remove(fresh(id), ec);
}

// The program or the power ended before a negative was settled.
void Room::State::recover() {
    std::vector<Id> found;
    for (const auto& e : fs::directory_iterator(negatives)) {
        const std::string name = disk::name(e.path());
        Id id = 0;
        const auto [rest, wrong] = std::from_chars(name.data(), name.data() + name.size(), id);
        if (wrong == std::errc{} && id > 0 && name == disk::name(fresh(id))) found.push_back(id);
    }
    for (const Id id : found) {
        if (db.number("select ready from negatives where id = ?", {id})) try {
                verifyNegative(negative(id));
            } catch (const std::runtime_error&) {  // sweep() takes the files. One with a print was settled, so it can't be this
                db.run("update negatives set ready = 0 where id = ? and not exists (select 1 from prints where negative = negatives.id)", {id});
            }
        try { settle(id); } catch (const std::runtime_error&) {}  // the next time
    }
}

// Removes files no row knows, and only those with names the room gives (or the darkroom, on their way in).
void Room::State::sweep() {
    std::unordered_set<Id> ready, printed;
    std::unordered_set<std::string> kept;
    db.query("select file from photos", {}, [&](const Row& r) { kept.insert(r.text(0)); });
    db.query("select id from negatives where ready", {}, [&](const Row& r) { ready.insert(r.whole(0)); });
    db.query("select id from prints", {}, [&](const Row& r) { printed.insert(r.whole(0)); });
    std::vector<fs::path> orphans;
    bool behind = false;
    const auto look = [&](const fs::path& in, const char* table, const std::function<bool(Id, const std::string&, const std::string&)>& known) {
        const Id last = db.number("select seq from sqlite_sequence where name = ?", {std::string(table)});
        for (const auto& e : fs::directory_iterator(in)) {
            std::error_code ec;
            if (!e.is_regular_file(ec)) continue;
            const std::string name = disk::name(e.path());
            if (name.ends_with(".part") && (name.starts_with(".latent-") || (name[0] >= '0' && name[0] <= '9'))) {
                fs::remove(e.path(), ec);
                continue;
            }
            if (in == negatives && name.starts_with("printing-") && name.ends_with(".jpg")) {
                fs::remove(e.path(), ec);
                continue;
            }
            Id id = 0;
            const auto [rest, wrong] = std::from_chars(name.data(), name.data() + name.size(), id);
            if (wrong != std::errc{} || id < 1 || !std::to_string(id).starts_with(name.substr(0, size_t(rest - name.data())))) continue;
            if (known(id, name, std::string(rest, name.data() + name.size() - rest))) continue;
            orphans.push_back(e.path());
            behind |= id > last + 1;  // a crash loses one id at most
        }
    };
    const auto plain = [](const std::string& s) {
        return s.empty() || (s.size() <= 9 && s[0] == '.' && std::all_of(s.begin() + 1, s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }));
    };
    look(originals, "photos", [&](Id, const std::string& name, const std::string& rest) { return kept.contains(name) || !plain(rest); });
    look(negatives, "negatives", [&](Id id, const std::string&, const std::string& rest) {
        return ready.contains(id) || (rest != ".negative" && rest != ".jpg");
    });
    look(prints, "prints", [&](Id id, const std::string&, const std::string& rest) {
        return printed.contains(id) || (rest != ".jpg" && rest != "-small.jpg");
    });
    // A damaged table could hide rows whose files are fine.
    if (!orphans.empty()) db.query("pragma quick_check(1)", {}, [&](const Row& r) {
        if (r.text(0) != "ok") throw std::runtime_error("The room's library.db is damaged.");
    });
    for (const fs::path& p : orphans) {
        std::error_code ec;
        if (behind) {  // library.db is older than the files, from a backup perhaps: not ours to delete
            const fs::path to = folder / "lost" / p.parent_path().filename();
            fs::create_directories(to, ec);
            fs::path target = to / p.filename();
            for (int i = 2; fs::exists(target, ec); ++i) target = to / (utf8(p.stem()) + " (" + std::to_string(i) + ")" + utf8(p.extension()));
            disk::moveNew(p, target);
        } else fs::remove(p, ec);
    }
}

Room::Room(const fs::path& folder) : s_(std::make_unique<State>()) {
    s_->folder = fs::absolute(folder);
    s_->originals = s_->folder / "originals", s_->negatives = s_->folder / "negatives", s_->prints = s_->folder / "prints";
    s_->open();
}
Room::~Room() = default;

Clip Room::hang(const fs::path& original, const PhotoRecord& about, const Day& day, const Recipe& recipe) {
    check(recipe);
    checkDay(day);
    // The slow part first and unlocked, under a name that says it is unfinished.
    const fs::path part = s_->originals / (std::to_string(newSeed()) + std::to_string(newSeed()) + ".part");
    disk::copyNew(original, part);
    struct Clean { const fs::path& p; ~Clean() { std::error_code ec; fs::remove(p, ec); } } clean{part};
    std::string end = utf8(original.extension());  // openPhoto may go by it
    for (char& c : end) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    if (end.size() < 2 || end.size() > 9 || end == ".part" || !std::all_of(end.begin() + 1, end.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }))
        end.clear();

    std::lock_guard g(s_->lock);
    Change change(s_->db);
    const Id photo = s_->db.run("insert into photos(name, file, width, height, captured, meter, kelvin, made) values(?, '', ?, ?, ?, ?, ?, ?)",
                                {about.name.empty() ? disk::name(original) : about.name, int64_t(about.width), int64_t(about.height),
                                 about.captured, about.meter, about.kelvin, now()});
    const std::string name = std::to_string(photo) + end;
    s_->db.run("update photos set file = ? where id = ?", {name, photo});
    const Id clip = s_->hangUp(day, s_->end(day), s_->film(photo, recipe));
    const fs::path file = s_->originals / name;
    std::error_code ec;
    fs::remove(file, ec);  // a new id: whatever has its name is a leftover
    disk::moveNew(part, file);
    change.undo.push_back([file] { fs::remove(file); });
    disk::flushFolder(s_->originals);
    const Clip out = s_->need(clip);
    change.commit();
    return out;
}

void Room::choose(const std::vector<Id>& negatives, const Recipe& r) {
    check(r);
    std::lock_guard g(s_->lock);
    Change change(s_->db);
    for (const Id negative : negatives) {
        s_->db.run("update negatives set film = ?, exposure = ?, format = ?, push = ? where id = ? and not ready",
                   {int64_t(r.film), r.exposure, int64_t(r.format), int64_t(r.push), negative});
        if (!sqlite3_changes(s_->db.h))
            throw std::runtime_error(s_->db.number("select count(*) from negatives where id = ?", {negative})
                                         ? "This film is already developed. Its choices are permanent."
                                         : "That negative is no longer in the room.");
    }
    change.commit();
}

Clip Room::hangBeside(Id clip, const Recipe& recipe) {
    check(recipe);
    std::lock_guard g(s_->lock);
    Change change(s_->db);
    const Clip c = s_->need(clip);
    if (c.binned) throw std::runtime_error("This photograph is in the bin. Put it back first.");
    const Clip out = s_->need(s_->hangUp(c.day, s_->beside(c), s_->film(c.photo, recipe)));
    change.commit();
    return out;
}

fs::path Room::negativePath(Id negative) const { return s_->negative(negative); }
fs::path Room::lookPath(Id negative) const { return s_->look(negative); }

void Room::finishNegative(Id negative, int width, int height, int emulsion, uint64_t crystals, uint64_t developed) {
    const NegativeInfo info = readInfo(s_->negative(negative));  // throws when it is missing or cut short
    if (info.width != width || info.height != height) throw std::invalid_argument("The negative's file has another size");
    std::error_code ec;
    if (const auto n = fs::file_size(s_->look(negative), ec); ec || !n) throw std::runtime_error("The negative's small picture is missing.");
    if (!fs::exists(s_->fresh(negative), ec)) disk::flush(s_->negative(negative));
    disk::flush(s_->look(negative));
    disk::flushFolder(s_->negatives);
    std::lock_guard g(s_->lock);
    Change change(s_->db);
    s_->db.run("update negatives set ready = 1, width = ?, height = ?, emulsion = ?, crystals = ?, developed = ?, made = ? where id = ? and not ready",
               {int64_t(width), int64_t(height), int64_t(emulsion), int64_t(crystals), int64_t(developed), now(), negative});
    if (!sqlite3_changes(s_->db.h)) throw std::runtime_error("That film is already developed, or no longer in the room.");
    change.commit();
}

void Room::startNegative(Id negative) {
    std::ofstream(s_->fresh(negative)).close();
    disk::flush(s_->fresh(negative));
    disk::flushFolder(s_->negatives);
}
void Room::settle(Id negative) { s_->settle(negative); }

Clip Room::addPrint(Id clip, const Adjust& a, int paper, int width, int height, const fs::path& full, const fs::path& small, const Day& today) {
    checkDay(today);
    std::error_code ec;
    for (const fs::path& p : {full, small}) {
        if (const auto n = fs::file_size(p, ec); ec || !n) throw std::runtime_error("The print " + disk::name(p) + " is missing.");
        disk::flush(p);
    }
    if (const auto c = this->clip(clip)) s_->settle(c->negative);
    std::lock_guard g(s_->lock);
    Change change(s_->db);
    const Clip c = s_->need(clip);
    if (c.stage != Stage::Ready) throw std::runtime_error("This film hasn't been developed yet.");
    const Id print = s_->db.run("insert into prints(negative, brightness, contrast, warmth, x, y, w, h, paper, width, height, made)"
                                " values(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                                {c.negative, a.brightness, a.contrast, a.warmth, a.crop.x, a.crop.y, a.crop.width, a.crop.height,
                                 int64_t(paper), int64_t(width), int64_t(height), now()});
    const Id on = c.print || c.binned ? s_->hangUp(today, s_->end(today), c.negative) : c.id;
    s_->db.run("update clips set print = ? where id = ?", {print, on});
    std::vector<fs::path> copied;
    for (const auto& [from, to] : {std::pair{full, s_->print(print)}, std::pair{small, s_->small(print)}}) {
        fs::remove(to, ec);
        try {
            disk::moveNew(from, to);
            change.undo.push_back([from = from, to = to] { disk::moveNew(to, from); });
        } catch (const std::runtime_error&) {  // from another disk
            disk::copyNew(from, to);
            change.undo.push_back([to = to] { fs::remove(to); });
            copied.push_back(from);
        }
    }
    disk::flushFolder(s_->prints);
    const Clip out = s_->need(on);
    change.commit();
    for (const fs::path& p : copied) fs::remove(p, ec);
    return out;
}

std::vector<Line> Room::lines() const {
    std::lock_guard g(s_->lock);
    std::vector<Line> out;
    s_->db.query("select day, count(*) from clips where binned = 0 group by day order by day desc", {},
                 [&](const Row& r) { out.push_back({r.text(0), r.number(1)}); });
    return out;
}

std::vector<Clip> Room::line(const Day& day) const {
    std::lock_guard g(s_->lock);
    return s_->clips("where c.day = ? and c.binned = 0 order by c.place", {day});
}

std::optional<Clip> Room::clip(Id id) const {
    std::lock_guard g(s_->lock);
    const auto c = s_->clips("where c.id = ?", {id});
    return c.empty() ? std::nullopt : std::optional(c[0]);
}

std::optional<PhotoRecord> Room::photo(Id id) const {
    std::lock_guard g(s_->lock);
    std::optional<PhotoRecord> out;
    s_->db.query("select name, file, width, height, captured, meter, kelvin from photos where id = ?", {id}, [&](const Row& r) {
        out = PhotoRecord{id, r.text(0), s_->originals / r.text(1), r.number(2), r.number(3), r.text(4), r.real(5), r.real(6)};
    });
    return out;
}

std::optional<NegativeRecord> Room::negative(Id id) const {
    std::lock_guard g(s_->lock);
    std::optional<NegativeRecord> out;
    s_->db.query("select photo, film, exposure, format, push, meter, kelvin, seed, ready, width, height, emulsion, crystals, developed, made"
                 " from negatives where id = ?", {id}, [&](const Row& r) {
        NegativeRecord n;
        n.id = id, n.photo = r.whole(0);
        n.shot.recipe = {Film(r.number(1)), r.real(2), Format(r.number(3)), r.number(4)};
        n.shot.meter = r.real(5), n.shot.kelvin = r.real(6), n.shot.seed = uint32_t(r.whole(7));
        n.stage = r.number(8) ? Stage::Ready : Stage::Waiting;
        n.file = s_->negative(id), n.look = s_->look(id);
        n.width = r.number(9), n.height = r.number(10), n.emulsion = r.number(11);
        n.crystals = uint64_t(r.whole(12)), n.developed = uint64_t(r.whole(13)), n.made = r.whole(14);
        out = n;
    });
    return out;
}

std::optional<PrintRecord> Room::print(Id id) const {
    std::lock_guard g(s_->lock);
    std::optional<PrintRecord> out;
    s_->db.query("select negative, brightness, contrast, warmth, x, y, w, h, paper, width, height, made from prints where id = ?", {id}, [&](const Row& r) {
        PrintRecord p;
        p.id = id, p.negative = r.whole(0);
        p.adjust = {r.real(1), r.real(2), r.real(3), {r.real(4), r.real(5), r.real(6), r.real(7)}};
        p.paper = r.number(8), p.file = s_->print(id), p.small = s_->small(id);
        p.width = r.number(9), p.height = r.number(10), p.made = r.whole(11);
        out = p;
    });
    return out;
}

std::vector<Clip> Room::clipsOfPhoto(Id photo) const {
    std::lock_guard g(s_->lock);
    return s_->clips("where n.photo = ? order by c.id", {photo});
}

std::vector<Clip> Room::clipsOfNegative(Id negative) const {
    std::lock_guard g(s_->lock);
    return s_->clips("where c.negative = ? order by c.id", {negative});
}

void Room::takeDown(Id clip) {
    std::lock_guard g(s_->lock);
    Change change(s_->db);
    if (s_->need(clip).binned) return;  // its 30 days are already running
    s_->db.run("update clips set binned = ? where id = ?", {now(), clip});
    change.commit();
}

void Room::putBack(Id clip) {
    std::lock_guard g(s_->lock);
    Change change(s_->db);
    s_->need(clip);
    s_->db.run("update clips set binned = 0 where id = ?", {clip});
    change.commit();
}

std::vector<Clip> Room::bin() const {
    std::lock_guard g(s_->lock);
    return s_->clips("where c.binned <> 0 order by c.binned desc, c.id desc", {});
}

int Room::emptyBin(int days) {
    std::vector<fs::path> files;
    int gone = 0;
    std::lock_guard g(s_->lock);
    {
        Change change(s_->db);
        for (const Clip& c : s_->clips("where c.binned <> 0 and c.binned <= ?", {now() - int64_t(std::max(days, 0)) * 86400})) {
            ++gone;
            s_->db.run("delete from clips where id = ?", {c.id});
            if (c.print) {
                s_->db.run("delete from prints where id = ?", {c.print});
                files.push_back(s_->print(c.print)), files.push_back(s_->small(c.print));
            }
            if (s_->db.number("select count(*) from clips where negative = ?", {c.negative})) continue;
            s_->db.run("delete from negatives where id = ?", {c.negative});
            files.push_back(s_->negative(c.negative)), files.push_back(s_->look(c.negative));
            if (s_->db.number("select count(*) from negatives where photo = ?", {c.photo})) continue;
            s_->db.query("select file from photos where id = ?", {c.photo}, [&](const Row& r) { files.push_back(s_->originals / r.text(0)); });
            s_->db.run("delete from photos where id = ?", {c.photo});
        }
        if (!gone) return 0;
        change.commit();
    }
    std::error_code ec;  // one that will not go is swept on the next open
    for (const fs::path& f : files) fs::remove(f, ec);
    return gone;
}

uint64_t Room::bytes() const {
    uint64_t n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(s_->folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code gone;  // files come and go meanwhile
        if (it->is_regular_file(gone))
            if (const auto size = it->file_size(gone); !gone) n += size;
    }
    return n;
}

std::vector<fs::path> Room::missing() const {
    std::vector<fs::path> files, out;
    {
        std::lock_guard g(s_->lock);
        s_->db.query("select file from photos", {}, [&](const Row& r) { files.push_back(s_->originals / r.text(0)); });
        s_->db.query("select id from negatives where ready", {}, [&](const Row& r) {
            files.push_back(s_->negative(r.whole(0))), files.push_back(s_->look(r.whole(0)));
        });
        s_->db.query("select id from prints", {}, [&](const Row& r) {
            files.push_back(s_->print(r.whole(0))), files.push_back(s_->small(r.whole(0)));
        });
    }
    std::error_code ec;
    for (const fs::path& f : files) if (!fs::is_regular_file(f, ec)) out.push_back(f);
    return out;
}

}  // namespace latent
