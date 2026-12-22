// api/library.h against 1.0 test_library.py (index, search, thumbnails, missing + relink, rebuild from
// folders, corrupt cache), plus a cache and fingerprints written by 1.0 (tools/ref_library.py).
// The dock half of test_library.py belongs to the QML library view.
#include <atomic>
#include <fstream>
#include <map>
#include <thread>
#include <tuple>
#include <nlohmann/json.hpp>
#include <OpenImageIO/imagebuf.h>
#include <OpenImageIO/imagebufalgo.h>
#include <sys/resource.h>
#include <unistd.h>
#include <csignal>
#include "check.h"
#include "library.h"
#include "media.h"

namespace fs = std::filesystem;
using nlohmann::json;

static void image(const fs::path& p, int w, int h, float r, float g, float b) {
    OIIO::ImageBuf buf(OIIO::ImageSpec(w, h, 3, OIIO::TypeDesc::UINT8));
    const float c[3] = {r, g, b};
    OIIO::ImageBufAlgo::fill(buf, c);
    CHECK(buf.write(p.string()));
}

static void write(const fs::path& p, const std::string& text) { std::ofstream(p) << text; }
static json readJson(const fs::path& p) { return json::parse(std::ifstream(p)); }

static std::map<std::string, LibraryItem> byName(const std::vector<LibraryItem>& rows) {
    std::map<std::string, LibraryItem> out;
    for (const auto& r : rows) out[r.name] = r;
    return out;
}

using Row = std::tuple<std::string, std::string, std::string, std::optional<int>, std::optional<int>, std::optional<double>,
                       std::optional<std::string>, std::optional<std::string>, bool>;
static std::vector<Row> snapshot(const Library& lib) {
    std::vector<Row> out;
    for (const auto& r : lib.search()) out.emplace_back(r.path, r.name, r.kind, r.width, r.height, r.duration, r.thumb, r.media, r.missing);
    std::sort(out.begin(), out.end());
    return out;
}

int main() {
    const fs::path d = fs::temp_directory_path() / ("lumen-test-library-" + std::to_string(getpid()));
    fs::remove_all(d);
    const fs::path shots = d / "shots", data = d / "data", moved = d / "elsewhere";
    fs::create_directories(shots / "sub");
    fs::create_directories(moved);
    Library lib(data);

    image(shots / "beach.png", 64, 48, 1, 0, 0);
    image(shots / "sub" / "city_night.jpg", 30, 20, 0, 0, 1);
    write(shots / "notes.txt", "skip me");
    CHECK(std::system(("ffmpeg -v error -f lavfi -i testsrc2=size=160x90:rate=24 -t 1 -c:v libx264 '" +
                       (shots / "clip.mp4").string() + "'").c_str()) == 0);
    image(moved / "portrait.png", 10, 10, 0, 1, 0);
    write(shots / "portrait.lumen", json{{"version", 4}, {"media", (d / "gone" / "portrait.png").string()}, {"settings", json::object()}}.dump());
    lib.add(shots);
    CHECK(lib.folders() == std::vector<std::string>{shots.string()} && lib.files().empty());
    {  // A full disk while saving the sources throws and keeps library.json (the source of truth) whole.
        const auto size = fs::file_size(data / "library.json");
        rlimit old{}, lim{};
        getrlimit(RLIMIT_FSIZE, &old);
        lim = {rlim_t(size), old.rlim_max};
        std::signal(SIGXFSZ, SIG_IGN);
        setrlimit(RLIMIT_FSIZE, &lim);
        bool threw = false;
        try {
            lib.add(d / "a-folder-whose-name-makes-the-sources-longer");
        } catch (const std::exception&) {
            threw = true;
        }
        setrlimit(RLIMIT_FSIZE, &old);
        CHECK(threw && fs::file_size(data / "library.json") == size && lib.folders() == std::vector<std::string>{shots.string()});
    }
    {  // A library.json without "files" scans; one that is not JSON throws (Import/Rescan warn) rather than aborting.
        const fs::path h = d / "partial";
        fs::create_directories(h);
        write(h / "library.json", R"({"folders": []})");
        CHECK(Library(h).scan().empty() && Library(h).files().empty());
        write(h / "library.json", "");
        bool threw = false;
        try {
            Library(h).folders();
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
    }
    CHECK(lib.scan().empty());
    auto rows = byName(lib.search());
    CHECK(rows.size() == 5 && rows.count("beach.png") && rows.count("city_night.jpg") && rows.count("clip.mp4") &&
          rows.count("portrait.lumen") && rows.count("portrait.png"));
    CHECK(rows["beach.png"].width == 64 && rows["beach.png"].height == 48 && rows["beach.png"].kind == "photo" &&
          rows["beach.png"].duration == 0.0 && fs::exists(*rows["beach.png"].thumb));
    CHECK(rows["clip.mp4"].kind == "video" && std::abs(*rows["clip.mp4"].duration - 1) < .1 && rows["clip.mp4"].width == 160 &&
          rows["clip.mp4"].height == 90 && fs::exists(*rows["clip.mp4"].thumb));
    {  // thumbnails: 256 px JPEGs (smaller sources keep their size)
        OIIO::ImageBuf t(*rows["clip.mp4"].thumb);
        CHECK(t.read() && t.spec().width == 160 && t.spec().height == 90);
    }
    CHECK(rows["portrait.lumen"].missing && rows["portrait.png"].missing && !rows["beach.png"].missing);
    CHECK(rows["portrait.png"].kind == "photo" && !rows["portrait.png"].width);
    {
        auto city = lib.search("city");
        CHECK(city.size() == 1 && city[0].name == "city_night.jpg");
        CHECK(lib.search("%").empty() && lib.search("_").size() == 1 && lib.search("y_n").size() == 1 && lib.search("CITY").size() == 1);
        auto all = lib.search();
        CHECK(all[0].kind == "project");  // projects first, then by name
        for (size_t i = 2; i < all.size(); ++i) CHECK(all[i - 1].name <= all[i].name);
    }

    const auto before = snapshot(lib);
    fs::remove(data / "library.sqlite");
    CHECK(lib.scan().empty() && snapshot(lib) == before);  // rebuild after deleting the DB

    CHECK(lib.relink((d / "gone" / "portrait.png").string(), moved / "portrait.png") == 1);
    const json saved = readJson(shots / "portrait.lumen");
    CHECK(saved["media"]["absolute"] == fs::canonical(moved / "portrait.png").string());
    CHECK(saved["media"]["relative"] == "../elsewhere/portrait.png" && saved["version"] == 5);
    CHECK(saved["media"]["size"] == fs::file_size(moved / "portrait.png") && saved["media"]["sha256"].get<std::string>().size() == 64);
    CHECK(lib.files() == std::vector<std::string>{fs::canonical(moved / "portrait.png").string()});
    lib.scan();
    rows = byName(lib.search());
    CHECK(!rows["portrait.lumen"].missing && rows["portrait.lumen"].thumb && rows["portrait.png"].width == 10);
    fs::remove(data / "library.sqlite");
    lib.scan();
    CHECK(!byName(lib.search())["portrait.lumen"].missing);  // relink survives rebuild

    fs::remove(shots / "beach.png");
    lib.scan();
    CHECK(!byName(lib.search()).count("beach.png"));

    // A rotated clip reads as displayed (media.Media size swap) and its thumbnail matches FFmpeg's autorotated frame.
    const fs::path rot = shots / "rot.mp4", frame = d / "frame.png";
    CHECK(std::system(("ffmpeg -v error -display_rotation:v:0 90 -i '" + (shots / "clip.mp4").string() + "' -c copy '" + rot.string() +
                       "' && ffmpeg -v error -i '" + rot.string() + "' -frames:v 1 '" + frame.string() + "'").c_str()) == 0);
    CHECK(lib.scan().empty());
    rows = byName(lib.search());
    CHECK(rows["rot.mp4"].width == 90 && rows["rot.mp4"].height == 160);
    {
        OIIO::ImageBuf t(*rows["rot.mp4"].thumb), f(frame.string());
        CHECK(t.read(0, 0, true, OIIO::TypeDesc::FLOAT) && f.read(0, 0, true, OIIO::TypeDesc::FLOAT));
        CHECK(t.spec().width == 90 && t.spec().height == 160);
        const auto diff = OIIO::ImageBufAlgo::compare(t, f, 1, 1);
        std::printf("  rotated thumbnail vs ffmpeg: mean %.3g (upside down %.3g)\n", diff.meanerror, OIIO::ImageBufAlgo::compare(t, OIIO::ImageBufAlgo::rotate180(f), 1, 1).meanerror);
        CHECK(diff.meanerror < .03);  // JPEG and scaler differences only
    }
    fs::remove(rot);

    // Scan off the UI thread on its own connection while the UI keeps searching; cancel stops early.
    image(shots / "late.png", 8, 8, 1, 1, 1);
    std::atomic<bool> done = false;
    std::vector<std::string> errors{"unset"};
    std::thread worker([&] { errors = lib.scan(); done = true; });
    int searches = 0;
    while (!done) searches += !lib.search().empty();
    worker.join();
    CHECK(errors.empty() && searches > 0 && byName(lib.search()).count("late.png"));
    image(shots / "later.png", 8, 8, 1, 1, 1);
    CHECK(lib.scan([] { return true; }).empty() && !byName(lib.search()).count("later.png"));

    // Allowlisted photo types only; a project with no media path, an unreadable file or a corrupt cache never breaks a scan.
    CHECK(mediaKind("a.eps").empty() && mediaKind("a.ps").empty() && mediaKind("a.DNG") == "photo" && mediaKind("a.lumen") == "project" &&
          mediaKind("a.MTS") == "video");
    write(shots / "null.lumen", json{{"version", 5}, {"settings", json::object()}, {"media", {{"relative", "gone.mp4"}, {"absolute", nullptr}}}}.dump());
    CHECK(lib.scan().empty());
    CHECK(byName(lib.search())["null.lumen"].missing == false && !byName(lib.search())["null.lumen"].media);
    write(shots / "broken.jpg", "not a jpeg");
    write(shots / "bad.lumen", "{\"version\": 9}");
    auto failed = lib.scan();
    std::sort(failed.begin(), failed.end());
    CHECK((failed == std::vector<std::string>{(shots / "bad.lumen").string(), (shots / "broken.jpg").string()}));
    fs::remove(shots / "broken.jpg");
    fs::remove(shots / "bad.lumen");
    {
        std::ofstream f(data / "library.sqlite", std::ios::binary | std::ios::trunc);
        for (int i = 0; i < 100; ++i) f << "not a database";
    }
    CHECK(lib.scan().empty() && !lib.search().empty());

    // decodeReduced: scaled and turned like decodeStill; not for small, other-format or cut-off files.
    {
        const fs::path big = d / "big.jpg", cut = d / "cut.jpg", png = d / "big.png";
        OIIO::ImageBuf buf(OIIO::ImageSpec(1600, 1200, 3, OIIO::TypeDesc::UINT8));
        const float red[3] = {.8f, .1f, .1f}, blue[3] = {.1f, .1f, .8f};
        OIIO::ImageBufAlgo::fill(buf, blue);
        OIIO::ImageBufAlgo::fill(buf, red, OIIO::ROI(0, 800, 0, 1200));
        CHECK(buf.write(png.string()));
        buf.specmod().attribute("Orientation", 6);
        CHECK(buf.write(big.string()));
        auto small = decodeReduced(big, 512);
        const Image full = decodeStill(big);
        CHECK(small && small->width == 600 && small->height == 800 && full.width == 1200 && full.height == 1600);
        for (auto [x, y] : {std::pair{100, 100}, {500, 100}, {100, 700}, {500, 700}})
            for (int c = 0; c < 3; ++c)
                CHECK(std::abs(small->data[(size_t(y) * 600 + x) * 3 + c] - full.data[(size_t(y) * 2 * 1200 + x * 2) * 3 + c]) < .02);
        std::ifstream in(big, std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(in), {}};
        write(cut, bytes.substr(0, bytes.size() / 2));
        CHECK(!decodeReduced(cut, 512) && !decodeReduced(png, 512) && !decodeReduced(big, 1000) && !decodeReduced(d / "none.jpg", 512));

        // Copies of one photo index at the same time and share one thumbnail; nothing temporary is left.
        for (int i = 0; i < 12; ++i) fs::copy_file(big, shots / ("copy" + std::to_string(i) + ".jpg"));
        CHECK(lib.scan().empty());
        auto rows = byName(lib.search());
        for (int i = 0; i < 12; ++i) CHECK(rows.count("copy" + std::to_string(i) + ".jpg") && rows["copy" + std::to_string(i) + ".jpg"].thumb == rows["copy0.jpg"].thumb);
        CHECK(fs::exists(rows["copy0.jpg"].thumb.value()));
        for (const auto& e : fs::directory_iterator(data / "thumbs")) CHECK(e.path().extension() == ".jpg" && e.path().stem().string().find('.') == std::string::npos);
        for (int i = 0; i < 12; ++i) fs::remove(shots / ("copy" + std::to_string(i) + ".jpg"));
        lib.scan();
    }

    // library.fingerprint as 1.0 (below 64 KiB, between, above 128 KiB).
    const json prints = readJson("tests/ref/library/fingerprints.json");
    for (int n : {10, 100000, 300000}) {
        std::string bytes(n, 0);
        for (int i = 0; i < n; ++i) bytes[i] = char((i * 7 + 3) & 255);
        write(d / "f.bin", bytes);
        CHECK(libraryFingerprint(d / "f.bin") == prints[std::to_string(n)].get<std::string>());
    }

    // A cache written by 1.0 reads unchanged (its files are gone, so every item reads missing), and scan drops it.
    const fs::path old = d / "old";
    fs::create_directories(old);
    for (const char* f : {"library.json", "library.sqlite"}) fs::copy_file(fs::path("tests/ref/library") / f, old / f);
    Library prior(old);
    CHECK(prior.folders() == std::vector<std::string>{"/tmp/lumen-ref-library-1.0/shots"});
    const json expect = readJson("tests/ref/library/search.json");
    const auto got = prior.search();
    CHECK(got.size() == expect.size());
    for (size_t i = 0; i < got.size(); ++i) {
        const json& e = expect[i];
        const LibraryItem& r = got[i];
        CHECK(e["path"] == r.path && e["name"] == r.name && e["kind"] == r.kind && r.missing);
        CHECK(r.width == (e["width"].is_null() ? std::nullopt : std::optional<int>(e["width"])));
        CHECK(r.duration == (e["duration"].is_null() ? std::nullopt : std::optional<double>(e["duration"])));
        CHECK(r.thumb == (e["thumb"].is_null() ? std::nullopt : std::optional<std::string>(e["thumb"])));
        CHECK(r.media == (e["media"].is_null() ? std::nullopt : std::optional<std::string>(e["media"])));
    }
    // As 1.0, the first scan keeps the vanished projects' media listed (missing); the next drops them.
    CHECK(prior.scan().empty() && prior.search().size() == 2 && prior.scan().empty() && prior.search().empty());

    fs::remove_all(d);
    std::puts("PASS library index, search, thumbnails, missing + relink, rebuild, corrupt cache, 1.0 cache");
}
