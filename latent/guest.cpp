#include "guest.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#ifdef __linux__
#include <dlfcn.h>
#endif
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <tuple>
#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace latent {
int guestPatience = 20;
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr const char* missing = "The program this film comes from isn't there any more.";

fs::path program() {
#ifdef _WIN32
    return {};
#else
    if (const char* p = std::getenv("DENSITY_GUEST")) return p;  // empty: none
#ifdef __linux__
    // The bridge and renderer travel together, even when the executable is the Godot editor.
    static const char anchor = 0;
    Dl_info module{};
    if (dladdr(&anchor, &module) && module.dli_fname) {
        std::error_code ec;
        const auto path = fs::canonical(module.dli_fname, ec);
        if (!ec) {
            const auto bundled = path.parent_path() / "density-engine";
            if (access(bundled.c_str(), X_OK) == 0) return bundled;
        }
    }
#endif
    const char *config = std::getenv("XDG_CONFIG_HOME"), *home = std::getenv("HOME");
    const fs::path link = (config && *config ? fs::path(config) : fs::path(home ? home : "/") / ".config") / "density" / "guest";
    std::error_code e;
    const fs::path real = fs::canonical(link, e);
    return e ? fs::path() : real;
#endif
}

// Runs the program. line() hears what it prints as it comes; `stop` ends it. Returns its exit code, -1 when stopped.
int run(const std::vector<std::string>& args, const std::function<void(const std::string&)>& line, const std::function<bool()>& stop, std::string& why) {
#ifdef _WIN32
    (void)args, (void)line, (void)stop, (void)why;
    throw std::runtime_error(missing);
#else
    const std::string path = program().string();
    if (path.empty()) throw std::runtime_error(missing);
    int out[2], err[2];
    if (pipe2(out, O_CLOEXEC)) throw std::runtime_error("This film could not be started.");
    if (pipe2(err, O_CLOEXEC)) {
        close(out[0]), close(out[1]);
        throw std::runtime_error("This film could not be started.");
    }
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, out[1], 1);
    posix_spawn_file_actions_adddup2(&files, err[1], 2);
    std::vector<char*> argv{const_cast<char*>(path.c_str())};
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int failed = posix_spawn(&pid, path.c_str(), &files, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    close(out[1]), close(err[1]);
    struct End {  // however this is left, the program is over and the pipes are closed
        int out, err;
        pid_t pid;
        ~End() {
            close(out), close(err);
            if (pid <= 0) return;
            kill(pid, SIGTERM);  // two seconds to clean up
            for (int i = 0; i < 100; ++i, usleep(20000))
                if (waitpid(pid, nullptr, WNOHANG) == pid) return;
            kill(pid, SIGKILL), waitpid(pid, nullptr, 0);
        }
    } end{out[0], err[0], failed ? 0 : pid};
    if (failed) throw std::runtime_error(missing);
    std::string text[2];
    bool open[2] = {true, true}, stopped = false;
    Clock::time_point since;
    while (open[0] || open[1]) {
        if (!stopped && stop && stop()) stopped = true, since = Clock::now(), kill(pid, SIGTERM);  // it cleans up and leaves
        if (stopped && Clock::now() - since > std::chrono::seconds(3)) return -1;                  // or it is made to
        pollfd wait[2] = {{open[0] ? out[0] : -1, POLLIN, 0}, {open[1] ? err[0] : -1, POLLIN, 0}};
        if (poll(wait, 2, 100) <= 0) continue;
        for (int i = 0; i < 2; ++i) {
            if (!wait[i].revents) continue;
            char part[4096];
            const ssize_t n = read(wait[i].fd, part, sizeof part);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                open[i] = false;
                continue;
            }
            text[i].append(part, size_t(n));
            if (i) continue;
            for (size_t at; (at = text[0].find('\n')) != std::string::npos; text[0].erase(0, at + 1))
                if (line && !stopped) line(text[0].substr(0, at));
        }
    }
    int status = 0;
    waitpid(pid, &status, 0);
    end.pid = 0;
    while (!text[1].empty() && (text[1].back() == '\n' || text[1].back() == ' ')) text[1].pop_back();
    why = text[1].substr(text[1].find_last_of("\r\n") + 1);  // npos + 1 is 0
    if (stopped) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 255;
#endif
}
// The same, and once more after a failure that comes before any of the picture: now and then NVIDIA's driver refuses a
// program that comes to the card just as another one leaves it.
int ask(const std::vector<std::string>& args, const std::function<void(const std::string&)>& line, const std::function<bool()>& stop, std::string& why) {
    bool begun = false;
    const auto heard = [&](const std::string& l) {
        begun |= l.starts_with("rows ");
        if (line) line(l);
    };
    const int code = run(args, heard, stop, why);
    if (code <= 0 || code == 3 || begun) return code;
    for (int i = 0; i < 15; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(20)))
        if (stop && stop()) return -1;
    return run(args, heard, stop, why);
}
[[noreturn]] void fail(const std::string& why) {
    throw std::runtime_error(why.empty() ? "This film stopped without saying why." : "This film can't be used: " + why);
}

// For what is over in a moment: a program that hangs must not keep Density from starting or from closing.
std::function<bool()> patience(int seconds) {
    return [until = Clock::now() + std::chrono::seconds(seconds)] { return Clock::now() > until; };
}

// A folder of this program's own, gone when it ends.
struct Folder {
    fs::path path;
    Folder() {
#ifndef _WIN32
        const char *cache = std::getenv("XDG_CACHE_HOME"), *home = std::getenv("HOME");  // on the disk: a photo as light is 300 MB
        const fs::path base = (cache && *cache ? fs::path(cache) : fs::path(home ? home : "/tmp") / ".cache") / "density";
        std::error_code e;
        fs::create_directories(base, e);
        for (const auto& old : fs::directory_iterator(base, e)) {  // left by one that was killed
            const std::string name = old.path().filename().string();
            const int pid = name.starts_with("guest-") ? std::atoi(name.c_str() + 6) : 0;
            if (pid > 0 && kill(pid, 0) && errno == ESRCH) fs::remove_all(old.path(), e);
        }
        std::string made = (base / ("guest-" + std::to_string(getpid()) + "-XXXXXX")).string();
        if (!mkdtemp(made.data())) throw std::runtime_error("There is no place for this film's working files.");
        path = made;
#endif
    }
    ~Folder() {
        std::error_code e;
        if (!path.empty()) fs::remove_all(path, e);
    }
    fs::path file(const char* kind) {
        static std::atomic<uint64_t> number{0};
        return path / (kind + std::to_string(++number));
    }
};
Folder& folder() {
    static Folder f;
    return f;
}
struct Gone {  // removes a file
    fs::path path;
    ~Gone() {
        std::error_code e;
        fs::remove(path, e);
    }
};

void writeLight(const fs::path& file, const Photo& p) {
    std::ofstream out(file, std::ios::binary);
    out << "LIGHT1 " << p.linear.width << ' ' << p.linear.height << ' ' << p.kelvin << ' ' << (p.white > 0 ? p.white : double(cameraWhite)) << '\n';
    out.write(reinterpret_cast<const char*>(p.linear.data.data()), std::streamsize(p.linear.data.size() * sizeof(float)));
    out.close();
    if (!out) throw std::runtime_error("The disk is too full to develop this photo.");
}

// Rows y..y+rows of the picture in `file`, as a negative keeps them.
Image readRows(const fs::path& file, int width, int y, int rows) {
    std::vector<uint8_t> v(size_t(width) * rows * 3);
    std::ifstream in(file, std::ios::binary);
    in.seekg(std::streamoff(y) * width * 3);
    if (!in.read(reinterpret_cast<char*>(v.data()), std::streamsize(v.size()))) fail("its picture is cut short.");
    Image out(width, rows);
#pragma omp parallel for
    for (int64_t i = 0; i < int64_t(v.size()); ++i) out.data[size_t(i)] = float(v[size_t(i)]) / 256;
    return out;
}

bool sized(const std::string& line, int& w, int& h) {
    if (!line.starts_with("size ")) return false;
    std::istringstream in(line.substr(5));
    if (!(in >> w >> h) || w < 1 || h < 1 || w > 65000 || h > 65000) fail("it gave a picture without a size.");
    return true;
}
std::string number(double v) {
    std::ostringstream s;
    s << v;
    return s.str();
}
std::string filmNumber(Film f) { return std::to_string(int(f) - int(Film::Guest1)); }
}  // namespace

const std::vector<FilmLabel>& films() {
    static std::vector<std::pair<std::string, std::string>> said;  // what the names point to
    static const std::vector<FilmLabel> all = [] {
        if (std::string why; !program().empty()) try {
                const int code = run({"films"}, [](const std::string& l) {
                    const auto tab = l.find('\t');
                    if (tab != std::string::npos && tab && said.size() < 3) said.emplace_back(l.substr(0, tab), l.substr(tab + 1));
                }, patience(5), why);
                if (code) said.clear();
            } catch (const std::exception&) { said.clear(); }
        std::vector<FilmLabel> out(std::begin(filmLabels), std::end(filmLabels));
        for (auto& l : out) l.offered = said.empty();  // while there are guests, they are the films
        const size_t guests = said.size();
        while (said.size() < 3) said.emplace_back("Guest film", "Its program isn't on this computer");
        for (size_t i = 0; i < 3; ++i) out.push_back({Film(int(Film::Guest1) + int(i)), said[i].first.c_str(), said[i].second.c_str(), i < guests, said[i].second.starts_with("Black and white")});
        return out;
    }();
    return all;
}

Image guestProof(const fs::path& photo, const std::function<std::shared_ptr<const Photo>()>& light, const Shot& shot, int side) {
    static std::mutex lock;  // one at a time: they come in strips of the same photo
    static std::vector<std::pair<fs::path, fs::path>> sources;               // photo, what its proofs are made from; the last few
    using Key = std::tuple<fs::path, int, double>;
    static std::vector<std::pair<Key, Image>> made;                          // the newest last
    const std::lock_guard hold(lock);
    const Film film = shot.recipe.film;
    const double stops = shot.recipe.exposure;
    const auto run = [&](const std::vector<std::string>& args, const std::function<void(const std::string&)>& line, std::string& why) {
        const int code = ask(args, line, patience(guestPatience), why);
        if (code < 0) fail("it doesn't answer.");
        return code;
    };
    const auto find = [&](double ev) { return std::find_if(made.begin(), made.end(), [&](const auto& m) { return m.first == Key{photo, int(film), ev}; }); };
    auto it = find(stops);
    if (it == made.end()) {
        std::string why;
        auto source = std::find_if(sources.begin(), sources.end(), [&](const auto& s) { return s.first == photo; });
        if (source == sources.end()) {
            const fs::path to = folder().file("small");
            if (const int code = run({"small", photo.string(), to.string()}, {}, why); code == 3) writeLight(to, *light());
            else if (code) fail(why);
            if (sources.size() >= 24) {
                std::error_code e;
                fs::remove(sources.front().second, e), sources.erase(sources.begin());
            }
            sources.push_back({photo, to}), source = std::prev(sources.end());
        }
        // The light on the film is the slow part, any exposure of it takes a moment: all of the strip's at once.
        std::vector<double> evs;
        for (int i = -4; i <= 4; ++i) evs.push_back(i / 2.);
        if (std::find(evs.begin(), evs.end(), stops) == evs.end()) evs = {stops};
        const Gone out{folder().file("proof")};
        std::vector<std::string> args{"proof", source->second.string(), out.path.string()};
        for (double ev : evs) args.push_back(filmNumber(film) + ":" + number(ev));
        int w = 0, h = 0;
        if (run(args, [&](const std::string& l) { sized(l, w, h); }, why)) fail(why);
        if (!w) fail("it gave a picture without a size.");
        for (size_t i = 0; i < evs.size(); ++i)
            if (find(evs[i]) == made.end()) made.push_back({Key{photo, int(film), evs[i]}, readRows(out.path, w, int(i) * h, h)});
        if (made.size() > 60) made.erase(made.begin(), made.begin() + ptrdiff_t(made.size() - 60));
        it = find(stops);
    }
    const Image& d = it->second;
    // Down to `side`, averaging light.
    const double k = double(std::max(d.width, d.height)) / std::max(side, 1);
    if (k <= 1) return d;
    Image out(std::max(1, int(std::lround(d.width / k))), std::max(1, int(std::lround(d.height / k))));
#pragma omp parallel for
    for (int j = 0; j < out.height; ++j)
        for (int i = 0; i < out.width; ++i) {
            const double x0 = double(i) * d.width / out.width, x1 = double(i + 1) * d.width / out.width, y0 = double(j) * d.height / out.height, y1 = double(j + 1) * d.height / out.height;
            double sum[3] = {}, area = 0;
            for (int y = int(y0); y < std::min(d.height, int(std::ceil(y1))); ++y)
                for (int x = int(x0); x < std::min(d.width, int(std::ceil(x1))); ++x) {
                    const double part = (std::min(x1, x + 1.) - std::max(x0, double(x))) * (std::min(y1, y + 1.) - std::max(y0, double(y)));
                    area += part;
                    for (int c = 0; c < 3; ++c) sum[c] += part * through(film, d.data[(size_t(y) * d.width + x) * 3 + c]);
                }
            for (int c = 0; c < 3; ++c) out.data[(size_t(j) * out.width + i) * 3 + c] = stored(film, float(sum[c] / area));
        }
    return out;
}

Image guestDevelop(const fs::path& photo, const std::function<Photo()>& open, const Shot& shot, const GuestWatch& watch) {
    const Gone out{folder().file("picture")};
    int w = 0, h = 0;
    std::string why;
    auto heard = Clock::now();
    const auto stopped = [&] { return watch.stop && watch.stop(); };
    const auto develop = [&](const fs::path& from) {
        w = h = 0, heard = Clock::now();
        return ask({"develop", filmNumber(shot.recipe.film), number(shot.recipe.exposure), std::to_string(int32_t(shot.seed)), from.string(), out.path.string()},
                   [&](const std::string& l) {
                       heard = Clock::now();
                       if (sized(l, w, h)) {
                           if (watch.size) watch.size(w, h);
                       } else if (l.starts_with("rows ") && w) {
                           std::istringstream in(l.substr(5));
                           int y = 0, rows = 0;
                           if (!(in >> y >> rows) || y < 0 || rows < 1 || y > h - rows) fail("it gave rows its picture hasn't got.");
                           if (watch.rows) watch.rows(y, rows, readRows(out.path, w, y, rows));
                       }
                   },
                   [&] { return stopped() || Clock::now() - heard > std::chrono::seconds(3 * guestPatience); }, why);
    };
    int code = develop(photo);
    if (code == 3) {  // not a RAW it knows: the photo as Density sees it
        const Gone light{folder().file("light")};
        writeLight(light.path, open());
        code = develop(light.path);
    }
    if (code < 0 && stopped()) return {};
    if (code < 0) fail("it doesn't answer.");
    if (code) fail(why);
    if (!w) fail("it gave a picture without a size.");
    return readRows(out.path, w, 0, h);
}

}  // namespace latent
