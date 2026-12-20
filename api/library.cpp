// 1.0 library.py: library.json + SQLite cache, scan, search, thumbnails, missing items, relink.
#include "library.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <variant>
#include <nlohmann/json.hpp>
#include <OpenImageIO/imagebuf.h>
#include <OpenImageIO/imagebufalgo.h>
#include <openssl/evp.h>
#include <sqlite3.h>
#ifndef _WIN32
#include <unistd.h>
#endif
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/display.h>
}

namespace fs = std::filesystem;
using std::string;
using Json = nlohmann::ordered_json;  // 1.0 rewrites projects keeping key order

namespace {

const std::set<string> photoExt = {".jpg", ".jpeg", ".png", ".tif", ".tiff", ".webp", ".bmp",
                                   ".dng", ".cr2", ".cr3", ".nef", ".arw", ".raf", ".orf", ".rw2"};  // + rawdev.EXTS
const std::set<string> videoExt = {".mp4", ".mov", ".m4v", ".mkv", ".avi", ".webm", ".mts", ".m2ts", ".mxf", ".mpg", ".mpeg"};
const char* schema = "create table if not exists items(path text primary key,name text,kind text,fingerprint text,"
                     "size integer,width integer,height integer,duration real,mtime real,thumb text,media text)";

string hexDigest(EVP_MD_CTX* c) {
    unsigned char md[32];
    unsigned n = 0;
    EVP_DigestFinal_ex(c, md, &n);
    EVP_MD_CTX_free(c);
    string out;
    char b[3];
    for (unsigned i = 0; i < n; ++i) std::snprintf(b, 3, "%02x", md[i]), out += b;
    return out;
}

// Python os.stat().st_mtime: seconds + nanoseconds * 1e-9 as a double.
double mtimeOf(const fs::path& p) {
    using namespace std::chrono;
    const auto ns = duration_cast<nanoseconds>(clock_cast<system_clock>(fs::last_write_time(p)).time_since_epoch()).count();
    const long long s = ns >= 0 ? ns / 1000000000 : -((-ns + 999999999) / 1000000000);
    return double(s) + double(ns - s * 1000000000) * 1e-9;
}

// ---- SQLite ----
using Val = std::variant<std::monostate, long long, double, string>;

struct Db {
    sqlite3* h = nullptr;
    ~Db() { sqlite3_close(h); }
    [[noreturn]] void fail() const { throw std::runtime_error(sqlite3_errmsg(h)); }
    void exec(const char* sql) const {
        if (sqlite3_exec(h, sql, nullptr, nullptr, nullptr) != SQLITE_OK) fail();
    }
    // Runs `sql` with `args`, calling row(stmt) per result row.
    template <class F>
    void query(const string& sql, const std::vector<Val>& args, F row) const {
        sqlite3_stmt* s = nullptr;
        if (sqlite3_prepare_v2(h, sql.c_str(), -1, &s, nullptr) != SQLITE_OK) fail();
        for (size_t i = 0; i < args.size(); ++i) {
            const int k = int(i) + 1;
            if (auto* v = std::get_if<long long>(&args[i])) sqlite3_bind_int64(s, k, *v);
            else if (auto* d = std::get_if<double>(&args[i])) sqlite3_bind_double(s, k, *d);
            else if (auto* t = std::get_if<string>(&args[i])) sqlite3_bind_text(s, k, t->c_str(), -1, SQLITE_TRANSIENT);
            else sqlite3_bind_null(s, k);
        }
        int rc;
        while ((rc = sqlite3_step(s)) == SQLITE_ROW) row(s);
        sqlite3_finalize(s);
        if (rc != SQLITE_DONE) fail();
    }
    void run(const string& sql, const std::vector<Val>& args = {}) const { query(sql, args, [](sqlite3_stmt*) {}); }
};

std::optional<string> text(sqlite3_stmt* s, int i) {
    if (sqlite3_column_type(s, i) == SQLITE_NULL) return std::nullopt;
    return string(reinterpret_cast<const char*>(sqlite3_column_text(s, i)));
}

// library.connect: a corrupt cache is deleted and recreated; locked or busy never is.
std::unique_ptr<Db> connect(const fs::path& home) {
    fs::create_directories(home);
    const fs::path f = home / "library.sqlite";
    for (bool retry : {true, false}) {
        auto db = std::make_unique<Db>();
        int rc = sqlite3_open(f.string().c_str(), &db->h);
        if (rc == SQLITE_OK) {
            sqlite3_busy_timeout(db->h, 30000);
            rc = sqlite3_exec(db->h, schema, nullptr, nullptr, nullptr);
            if (rc == SQLITE_OK) return db;
        }
        const int code = sqlite3_errcode(db->h) & 0xff;
        const string msg = sqlite3_errmsg(db->h);
        db.reset();
        if (!retry || (code != SQLITE_NOTADB && code != SQLITE_CORRUPT)) throw std::runtime_error(msg);
        fs::remove(f);
    }
    throw std::logic_error("unreachable");
}

// ---- library.json ----
Json readSources(const fs::path& home) {
    std::ifstream in(home / "library.json");
    if (!in) return Json{{"folders", Json::array()}, {"files", Json::array()}};
    return Json::parse(in);
}

void saveSources(const fs::path& home, const Json& s) {
    fs::create_directories(home);
    const fs::path tmp = home / "library.json.tmp";
    std::ofstream(tmp) << s.dump(2);
    fs::rename(tmp, home / "library.json");
}

// ---- projects (1.0 projects.py; ponytail: private copies until api/project.h lands, then call it) ----
Json readProject(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + path.string());
    Json d = Json::parse(in);
    if (!d.is_object() || !d.contains("version") || !d["version"].is_number_integer() || d["version"].get<long long>() < 1 ||
        d["version"].get<long long>() > 5)
        throw std::invalid_argument("Unsupported project version");
    if (d["version"].get<int>() < 5 && !(d.contains("media") && d["media"].is_object())) {
        Json m = d.contains("media") ? d["media"] : Json();
        d["version"] = 5;
        d["media"] = Json{{"relative", nullptr}, {"absolute", m}};
    }
    const Json& m = d.contains("media") ? d["media"] : Json();
    auto ok = [&](const char* k) { return !m.contains(k) || m[k].is_string() || m[k].is_null(); };
    if (!m.is_object() || !ok("relative") || !ok("absolute")) throw std::invalid_argument("Invalid project media");
    return d;
}

std::optional<string> member(const Json& m, const char* k) {
    if (m.contains(k) && m[k].is_string()) return m[k].get<string>();
    return std::nullopt;
}

// projects.locate
std::optional<string> locate(const Json& d, const fs::path& project) {
    const Json& m = d["media"];
    std::vector<fs::path> tries;
    if (auto rel = member(m, "relative"); rel && !rel->empty())
        tries.push_back(fs::weakly_canonical(fs::absolute(project)).parent_path() / *rel);
    if (auto abs = member(m, "absolute"); abs && !abs->empty()) tries.push_back(*abs);
    for (const auto& p : tries) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) return fs::weakly_canonical(fs::absolute(p)).string();
    }
    return std::nullopt;
}

// projects.fingerprint: size plus SHA-256 of the first and last MiB.
Json projectPrint(const fs::path& path) {
    const auto size = fs::file_size(path);
    std::ifstream f(path, std::ios::binary);
    if (!f) throw fs::filesystem_error("open", path, std::make_error_code(std::errc::io_error));
    constexpr size_t MiB = 1 << 20;
    auto* c = EVP_MD_CTX_new();
    EVP_DigestInit_ex(c, EVP_sha256(), nullptr);
    std::vector<char> buf(MiB);
    f.read(buf.data(), MiB);
    EVP_DigestUpdate(c, buf.data(), size_t(f.gcount()));
    if (size > MiB) {
        f.clear();
        f.seekg(std::streamoff(std::max<uintmax_t>(MiB, size - MiB)));
        f.read(buf.data(), MiB);
        EVP_DigestUpdate(c, buf.data(), size_t(f.gcount()));
    }
    return Json{{"size", size}, {"sha256", hexDigest(c)}};
}

// projects.write_atomic: temp file beside the (symlink-resolved) target, fsync, rename, keep permissions.
void writeAtomic(const fs::path& target, const string& textOut) {
    const fs::path path = fs::weakly_canonical(fs::absolute(target));
    fs::path tmp = path.parent_path() / ("." + path.filename().string() + ".tmp" + std::to_string(std::rand()));
    {
        std::FILE* f = std::fopen(tmp.string().c_str(), "wb");
        if (!f) throw std::runtime_error("Cannot write " + tmp.string());
        const bool ok = std::fwrite(textOut.data(), 1, textOut.size(), f) == textOut.size() && std::fflush(f) == 0
#ifndef _WIN32
                        && ::fsync(fileno(f)) == 0
#endif
            ;
        std::fclose(f);
        if (!ok) {
            fs::remove(tmp);
            throw std::runtime_error("Cannot write " + tmp.string());
        }
    }
    std::error_code ec;
    if (fs::exists(path)) fs::permissions(tmp, fs::status(path).permissions(), ec);
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp);
        throw fs::filesystem_error("rename", tmp, path, ec);
    }
}

// ---- media (ponytail: probe/decode via OpenImageIO + libavformat; switch to api/media.h probe/decode once merged) ----
struct Probe {
    int width = 0, height = 0;
    double duration = 0;
    int turn = 0;  // video: clockwise degrees ffmpeg's autorotate applies to frames
};

Probe probeVideo(const fs::path& path) {
    AVFormatContext* fmt = nullptr;
    if (avformat_open_input(&fmt, path.string().c_str(), nullptr, nullptr) < 0) throw std::runtime_error("Unreadable video");
    struct Close { AVFormatContext*& f; ~Close() { avformat_close_input(&f); } } close{fmt};
    if (avformat_find_stream_info(fmt, nullptr) < 0) throw std::runtime_error("Unreadable video");
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream* v = fmt->streams[i];
        if (v->codecpar->codec_type != AVMEDIA_TYPE_VIDEO || (v->disposition & AV_DISPOSITION_ATTACHED_PIC)) continue;
        Probe p;
        p.duration = v->duration != AV_NOPTS_VALUE && v->duration > 0 ? double(v->duration) * av_q2d(v->time_base)
                     : fmt->duration != AV_NOPTS_VALUE ? double(fmt->duration) / AV_TIME_BASE
                                                       : 0;
        const double fps = av_q2d(v->avg_frame_rate.num ? v->avg_frame_rate : v->r_frame_rate);
        if (!(fps > 0 && fps <= 240) || !(p.duration > 0)) throw std::runtime_error("Invalid clip timing");
        p.width = v->codecpar->width;
        p.height = v->codecpar->height;
        if (const AVPacketSideData* sd = av_packet_side_data_get(v->codecpar->coded_side_data, v->codecpar->nb_coded_side_data,
                                                                 AV_PKT_DATA_DISPLAYMATRIX)) {
            const double ccw = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
            p.turn = (((int(std::lround(-ccw)) % 360) + 360) % 360) / 90 * 90;
            if (p.turn % 180) std::swap(p.width, p.height);
        }
        return p;
    }
    throw std::runtime_error("No video stream");
}

// The photo, or the video's first frame, as 8-bit RGB as displayed.
OIIO::ImageBuf decodeFirst(const fs::path& path, const string& kind, int turn) {
    OIIO::ImageBuf in(path.string());
    if (!in.read(0, 0, true, OIIO::TypeDesc::UINT8)) throw std::runtime_error(in.geterror());
    OIIO::ImageBuf buf;
    if (kind == "photo") buf = OIIO::ImageBufAlgo::reorient(in);  // exif_transpose
    else if (turn == 90) buf = OIIO::ImageBufAlgo::rotate90(in);
    else if (turn == 180) buf = OIIO::ImageBufAlgo::rotate180(in);
    else if (turn == 270) buf = OIIO::ImageBufAlgo::rotate270(in);
    else buf = in;
    const int n = buf.nchannels();
    const int order[3] = {0, n >= 3 ? 1 : 0, n >= 3 ? 2 : 0};  // convert('RGB'): grey repeats, alpha drops
    return OIIO::ImageBufAlgo::channels(buf, 3, order);
}

// library._thumb: 256 px JPEG at thumbs/<fingerprint>.jpg, written once.
string thumbnail(const fs::path& home, const fs::path& src, const string& kind, int turn, const string& fp) {
    const fs::path out = home / "thumbs" / (fp + ".jpg");
    if (!fs::exists(out)) {
        fs::create_directories(out.parent_path());
        OIIO::ImageBuf im = decodeFirst(src, kind, turn);
        const auto& spec = im.spec();
        const double f = std::min(1.0, 256.0 / std::max(spec.width, spec.height));
        const int w = std::max(1, int(std::lround(spec.width * f))), h = std::max(1, int(std::lround(spec.height * f)));
        if (w != spec.width || h != spec.height) im = OIIO::ImageBufAlgo::resize(im, "", 0, OIIO::ROI(0, w, 0, h, 0, 1, 0, 3));
        im.specmod().attribute("CompressionQuality", 85);
        const fs::path tmp = out.parent_path() / (fp + ".tmp.jpg");
        if (!im.write(tmp.string(), OIIO::TypeDesc::UINT8, "jpeg")) throw std::runtime_error(im.geterror());
        fs::rename(tmp, out);
    }
    return out.string();
}

const char* columns = "path,name,kind,size,mtime,fingerprint,width,height,duration,thumb,media";

// library._index: skip unchanged (mtime, size), else probe, fingerprint and thumbnail.
void index(const Db& db, const fs::path& home, const string& path, const std::optional<std::pair<Val, Val>>& old) {
    const double mtime = mtimeOf(path);
    const long long size = (long long)fs::file_size(path);
    if (old && old->first == Val(mtime) && old->second == Val(size)) return;
    const string k = mediaKind(path);
    std::vector<Val> row = {path, fs::path(path).filename().string(), k, size, mtime, {}, {}, {}, {}, {}, {}};
    if (k == "project") {
        const Json d = readProject(path);
        if (auto m = locate(d, path)) row[10] = *m;
        else if (auto a = member(d["media"], "absolute")) row[10] = *a;
    } else {
        Probe p;
        if (k == "video") p = probeVideo(path);
        else {
            auto in = OIIO::ImageInput::open(path);
            if (!in) throw std::runtime_error(OIIO::geterror());
            p.width = in->spec().width;
            p.height = in->spec().height;
            if (in->spec().get_int_attribute("Orientation", 1) >= 5) std::swap(p.width, p.height);
        }
        const string fp = libraryFingerprint(path);
        row[5] = fp;
        row[6] = (long long)p.width;
        row[7] = (long long)p.height;
        row[8] = p.duration;
        row[9] = thumbnail(home, path, k, p.turn, fp);
    }
    db.run(string("insert or replace into items(") + columns + ") values(?,?,?,?,?,?,?,?,?,?,?)", row);
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

}  // namespace

std::string mediaKind(const fs::path& path) {
    string e = path.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return e == ".lumen" ? "project" : photoExt.count(e) ? "photo" : videoExt.count(e) ? "video" : "";
}

std::string libraryFingerprint(const fs::path& path) {
    const auto n = fs::file_size(path);
    std::ifstream f(path, std::ios::binary);
    if (!f) throw fs::filesystem_error("open", path, std::make_error_code(std::errc::io_error));
    auto* c = EVP_MD_CTX_new();
    EVP_DigestInit_ex(c, EVP_sha256(), nullptr);
    const string ns = std::to_string(n);
    EVP_DigestUpdate(c, ns.data(), ns.size());
    std::vector<char> buf(1 << 16);
    f.read(buf.data(), buf.size());
    EVP_DigestUpdate(c, buf.data(), size_t(f.gcount()));
    if (n > (1u << 17)) {
        f.clear();
        f.seekg(-std::streamoff(1 << 16), std::ios::end);
        f.read(buf.data(), buf.size());
        EVP_DigestUpdate(c, buf.data(), size_t(f.gcount()));
    }
    return hexDigest(c).substr(0, 32);
}

Library::Library(fs::path home) : home_(std::move(home)) {}

fs::path Library::defaultHome() {
    if (const char* dir = std::getenv("LUMEN_LIBRARY_DIR"); dir && *dir) return dir;
    // portable.data_dir (ponytail: same rules as core/lut.cpp profileDir)
    const char* home = std::getenv("HOME");
    fs::path base = home ? home : "";
#if defined(_WIN32)
    const char* local = std::getenv("LOCALAPPDATA");
    if (!local || !*local) local = std::getenv("APPDATA");
    const char* profile = std::getenv("USERPROFILE");
    base = local && *local ? fs::path(local) : fs::path(profile ? profile : "") / "AppData" / "Local";
#elif defined(__APPLE__)
    base = base / "Library" / "Application Support";
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    base = xdg && *xdg ? fs::path(xdg) : base / ".local" / "share";
#endif
    return base / "LumenDesk" / "library";
}

void Library::add(const fs::path& folderOrFile) {
    const string p = fs::weakly_canonical(fs::absolute(folderOrFile)).string();
    Json s = readSources(home_);
    Json& list = s[fs::is_directory(p) ? "folders" : "files"];
    if (std::find(list.begin(), list.end(), p) == list.end()) {
        list.push_back(p);
        saveSources(home_, s);
    }
}

std::vector<std::string> Library::folders() const { return readSources(home_)["folders"].get<std::vector<string>>(); }
std::vector<std::string> Library::files() const { return readSources(home_)["files"].get<std::vector<string>>(); }

std::vector<std::string> Library::scan(const std::function<bool()>& cancel) {
    const Json s = readSources(home_);
    std::set<string> found;
    for (const string& p : s["files"].get<std::vector<string>>())
        if (isFile(p)) found.insert(p);
    for (const string& root : s["folders"].get<std::vector<string>>()) {
        std::error_code ec;
        // os.walk: hidden folders skipped, symlinked folders not followed, unreadable ones ignored.
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            const string name = it->path().filename().string();
            if (it->is_directory(ec)) {
                if (name.starts_with(".")) it.disable_recursion_pending();
            } else if (!mediaKind(name).empty() && !name.starts_with(".")) {
                found.insert(it->path().string());
            }
        }
    }
    auto db = connect(home_);
    std::vector<string> errors;
    std::map<string, std::pair<Val, Val>> known;
    auto val = [](sqlite3_stmt* st, int i) -> Val {
        switch (sqlite3_column_type(st, i)) {
        case SQLITE_INTEGER: return (long long)sqlite3_column_int64(st, i);
        case SQLITE_FLOAT: return sqlite3_column_double(st, i);
        case SQLITE_NULL: return {};
        default: return *text(st, i);
        }
    };
    db->query("select path,mtime,size from items", {}, [&](sqlite3_stmt* st) { known[*text(st, 0)] = {val(st, 1), val(st, 2)}; });
    auto old = [&](const string& p) -> std::optional<std::pair<Val, Val>> {
        auto it = known.find(p);
        return it == known.end() ? std::nullopt : std::optional(it->second);
    };
    const std::vector<string> todo(found.begin(), found.end());
    for (const string& p : todo) {
        if (cancel()) return errors;
        try {
            index(*db, home_, p, old(p));
        } catch (const std::exception&) {
            errors.push_back(p);
            found.erase(p);
        }
    }
    // Media used by an indexed project stays listed, flagged missing, until relinked.
    std::vector<string> media;
    db->query("select distinct media from items where kind='project' and media is not null", {},
              [&](sqlite3_stmt* st) { media.push_back(*text(st, 0)); });
    for (const string& m : media) {
        if (found.count(m)) continue;
        if (isFile(m) && !mediaKind(m).empty()) {
            try {
                index(*db, home_, m, old(m));
                found.insert(m);
                continue;
            } catch (const std::exception&) {
            }
        }
        const string k = mediaKind(m);
        db->run("insert or ignore into items(path,name,kind) values(?,?,?)", {m, fs::path(m).filename().string(), k.empty() ? "video" : k});
        found.insert(m);
    }
    db->exec("begin");
    for (const auto& [p, _] : known)
        if (!found.count(p)) db->run("delete from items where path=?", {p});
    db->exec("commit");
    return errors;
}

std::vector<LibraryItem> Library::search(const std::string& query) const {
    string like = "%";
    for (char c : query) {
        if (c == '\\' || c == '%' || c == '_') like += '\\';
        like += c;
    }
    like += '%';
    auto db = connect(home_);
    std::vector<LibraryItem> out;
    db->query("select i.path,i.name,i.kind,i.width,i.height,i.duration,coalesce(i.thumb,m.thumb),i.media "
              "from items i left join items m on m.path=i.media where i.name like ? escape '\\' order by i.kind='project' desc,i.name",
              {like}, [&](sqlite3_stmt* st) {
                  LibraryItem r;
                  r.path = text(st, 0).value_or("");
                  r.name = text(st, 1).value_or("");
                  r.kind = text(st, 2).value_or("");
                  if (sqlite3_column_type(st, 3) != SQLITE_NULL) r.width = sqlite3_column_int(st, 3);
                  if (sqlite3_column_type(st, 4) != SQLITE_NULL) r.height = sqlite3_column_int(st, 4);
                  if (sqlite3_column_type(st, 5) != SQLITE_NULL) r.duration = sqlite3_column_double(st, 5);
                  r.thumb = text(st, 6);
                  r.media = text(st, 7);
                  r.missing = !isFile(r.path) || (r.media && !r.media->empty() && !isFile(*r.media));
                  out.push_back(std::move(r));
              });
    return out;
}

int Library::relink(const std::string& oldMedia, const fs::path& newMedia) {
    const string now = fs::weakly_canonical(fs::absolute(newMedia)).string();
    std::vector<string> edits;
    connect(home_)->query("select path from items where kind='project' and media=?", {oldMedia},
                          [&](sqlite3_stmt* st) { edits.push_back(*text(st, 0)); });
    for (const string& p : edits) {
        Json d = readProject(p);
        // projects.record(new, ..., at=p)['media']
        const fs::path dir = fs::weakly_canonical(fs::absolute(p)).parent_path();
        const fs::path rel = fs::path(now).lexically_relative(dir);
        Json m{{"relative", rel.empty() ? Json() : Json(rel.string())}, {"absolute", now}};
        try {
            m.update(projectPrint(now));
        } catch (const std::exception&) {  // unreachable media: saved without a fingerprint
        }
        d["media"] = m;
        writeAtomic(p, d.dump(2));
    }
    Json s = readSources(home_);
    Json& files = s["files"];
    files.erase(std::remove(files.begin(), files.end(), Json(oldMedia)), files.end());
    const bool inFolder = std::any_of(s["folders"].begin(), s["folders"].end(), [&](const Json& f) {
        string root = f.get<string>();
        while (!root.empty() && root.back() == char(fs::path::preferred_separator)) root.pop_back();
        return now.starts_with(root + char(fs::path::preferred_separator));
    });
    if (std::find(files.begin(), files.end(), Json(now)) == files.end() && !inFolder) files.push_back(now);
    saveSources(home_, s);
    return int(edits.size());
}
