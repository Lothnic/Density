#include "guest.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fstream>
#ifdef __linux__
#include <dlfcn.h>
#endif
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <tuple>
#ifdef _WIN32
#include <random>
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace latent {
int guestPatience = 20;
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
#ifdef _WIN32
constexpr int filmsPatience = 20;  // the first time, Windows looks through the program for viruses before it runs
#else
constexpr int filmsPatience = 5;
#endif
constexpr const char* missing = "The program this film comes from isn't there any more.";

fs::path program() {
#ifdef _WIN32
    // Beside the bridge, and nowhere else.
    static const char anchor = 0;
    HMODULE module = nullptr;
    std::wstring name(32768, 0);
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&anchor), &module)) return {};
    name.resize(GetModuleFileNameW(module, name.data(), DWORD(name.size())));
    const fs::path bundled = fs::path(name).parent_path() / "density-engine.exe";
    std::error_code e;
    return fs::is_regular_file(bundled, e) ? bundled : fs::path();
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

#ifdef _WIN32
// The program at work. However this is left, it is over and the pipes are closed.
struct Program {
    HANDLE out = nullptr, err = nullptr, in = nullptr, process = nullptr, job = nullptr;  // in: only if it was asked for
    ~Program() {
        if (process) TerminateProcess(process, 1), WaitForSingleObject(process, 2000);  // it leaves nothing behind: its files are ours
        for (HANDLE h : {in, out, err, process, job})
            if (h) CloseHandle(h);
    }
    bool running() { return WaitForSingleObject(process, 0) == WAIT_TIMEOUT; }
    // Bytes that wait there; -1: it has closed that end
    static int waiting(HANDLE pipe) {
        DWORD n = 0;
        return PeekNamedPipe(pipe, nullptr, 0, nullptr, &n, nullptr) ? int(n) : -1;
    }
    // 1: it has printed something, 0: nothing within `ms`, -1: it has closed its output
    int prints(int ms) {
        for (;; Sleep(5), ms -= 5)
            if (const int n = waiting(out); n || ms <= 0) return n > 0 ? 1 : n;
    }
    int end() {  // waits for it. Its exit code
        DWORD code = 255;
        WaitForSingleObject(process, INFINITE);
        GetExitCodeProcess(process, &code);
        CloseHandle(std::exchange(process, nullptr));
        return code > 255 ? 255 : int(code);  // above: it crashed
    }
    bool tell(const std::string& line) {
        DWORD n = 0;
        return WriteFile(in, line.data(), DWORD(line.size()), &n, nullptr) && n == line.size();
    }
};
// An argument as the program's own runtime takes it apart again.
std::wstring quoted(const std::wstring& a) {
    std::wstring s = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : a) {
        if (c == L'"') s.append(slashes + 1, L'\\');  // twice as many, and one for the quote
        slashes = c == L'\\' ? slashes + 1 : 0;
        s += c;
    }
    return s.append(slashes, L'\\') + L'"';
}
std::unique_ptr<Program> start(const std::vector<std::string>& args, bool listens = false) {
    const fs::path path = program();
    if (path.empty()) throw std::runtime_error(missing);
    auto p = std::make_unique<Program>();
    HANDLE theirs[3] = {};  // its stdin, stdout and stderr
    struct Closed {
        HANDLE (&all)[3];
        ~Closed() {
            for (HANDLE h : all)
                if (h) CloseHandle(h);
        }
    } const closed{theirs};
    SECURITY_ATTRIBUTES passed{sizeof passed, nullptr, TRUE};
    bool ok = CreatePipe(&p->out, &theirs[1], &passed, 1 << 16) && CreatePipe(&p->err, &theirs[2], &passed, 1 << 16);
    if (listens) ok = ok && CreatePipe(&theirs[0], &p->in, &passed, 1 << 16);
    else if (ok) {
        theirs[0] = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &passed, OPEN_EXISTING, 0, nullptr);
        if (theirs[0] == INVALID_HANDLE_VALUE) theirs[0] = nullptr, ok = false;
    }
    for (HANDLE h : {p->out, p->err, p->in})
        if (h) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
    // It gets these three and nothing else of what this program or another thread has open.
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> room(size);
    STARTUPINFOEXW how{};
    how.StartupInfo.cb = sizeof how, how.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    how.StartupInfo.hStdInput = theirs[0], how.StartupInfo.hStdOutput = theirs[1], how.StartupInfo.hStdError = theirs[2];
    how.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    ok = ok && InitializeProcThreadAttributeList(how.lpAttributeList, 1, 0, &size) &&
         UpdateProcThreadAttribute(how.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, theirs, sizeof theirs, nullptr, nullptr);
    if (!ok) throw std::runtime_error("This film could not be started.");
    std::wstring line = quoted(path.wstring());
    for (const auto& a : args) line += L' ' + quoted(fs::path(std::u8string(a.begin(), a.end())).wstring());
    // Gone with Density, however that ends.
    p->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (p->job) SetInformationJobObject(p->job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    PROCESS_INFORMATION made{};
    const BOOL begun = CreateProcessW(path.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &how.StartupInfo, &made);
    DeleteProcThreadAttributeList(how.lpAttributeList);
    if (!begun) throw std::runtime_error(missing);
    p->process = made.hProcess;
    if (p->job) AssignProcessToJobObject(p->job, p->process);
    ResumeThread(made.hThread);
    CloseHandle(made.hThread);
    return p;
}
// line() hears what it prints as it comes; `stop` ends it. Returns its exit code, -1 when stopped.
int follow(Program& p, const std::function<void(const std::string&)>& line, const std::function<bool()>& stop, std::string& why) {
    std::string text[2];
    HANDLE pipes[2] = {p.out, p.err};
    for (auto asked = Clock::now(); pipes[0] || pipes[1];) {
        if (const auto t = Clock::now(); stop && t - asked > std::chrono::milliseconds(100)) {
            asked = t;
            if (stop()) return -1;  // ~Program ends it
        }
        bool news = false;
        for (int i = 0; i < 2; ++i) {
            if (!pipes[i]) continue;
            const int n = Program::waiting(pipes[i]);
            if (!n) continue;
            char part[4096];
            DWORD got = 0;
            news = true;
            if (n < 0 || !ReadFile(pipes[i], part, DWORD(std::min<size_t>(size_t(n), sizeof part)), &got, nullptr)) {
                pipes[i] = nullptr;
                continue;
            }
            text[i].append(part, got);
            if (i) continue;
            for (size_t at; (at = text[0].find('\n')) != std::string::npos; text[0].erase(0, at + 1))
                if (line) line(text[0].substr(0, at));
        }
        if (!news) Sleep(5);
    }
    const int code = p.end();
    while (!text[1].empty() && (text[1].back() == '\n' || text[1].back() == '\r' || text[1].back() == ' ')) text[1].pop_back();
    why = text[1].substr(text[1].find_last_of("\r\n") + 1);  // npos + 1 is 0
    return code;
}
#else
// The program at work. However this is left, it is over and the pipes are closed.
struct Program {
    int out = -1, err = -1, in = -1;  // in: -1 unless it was asked for
    pid_t pid = 0;
    ~Program() {
        for (int f : {in, out, err})
            if (f >= 0) close(f);
        if (pid <= 0) return;
        kill(pid, SIGTERM);  // two seconds to clean up
        for (int i = 0; i < 100; ++i, usleep(20000))
            if (waitpid(pid, nullptr, WNOHANG) == pid) return;
        kill(pid, SIGKILL), waitpid(pid, nullptr, 0);
    }
    bool running() {
        if (waitpid(pid, nullptr, WNOHANG) == 0) return true;
        pid = 0;  // it was over, and that has now been heard
        return false;
    }
    // 1: it has printed something, 0: nothing within `ms`, -1: it has closed its output
    int prints(int ms) {
        pollfd said{out, POLLIN, 0};
        return poll(&said, 1, ms) <= 0 ? 0 : said.revents & POLLIN ? 1 : -1;
    }
    int end() {  // waits for it. Its exit code
        int status = 0;
        waitpid(pid, &status, 0);
        pid = 0;
        return WIFEXITED(status) ? WEXITSTATUS(status) : 255;
    }
    bool tell(const std::string& line) { return send(in, line.data(), line.size(), MSG_NOSIGNAL) == ssize_t(line.size()); }
};
std::unique_ptr<Program> start(const std::vector<std::string>& args, bool listens = false) {
    const std::string path = program().string();
    if (path.empty()) throw std::runtime_error(missing);
    auto p = std::make_unique<Program>();
    int out[2], err[2] = {-1, -1}, in[2] = {-1, -1};
    if (pipe2(out, O_CLOEXEC)) throw std::runtime_error("This film could not be started.");
    p->out = out[0];
    const bool piped = !pipe2(err, O_CLOEXEC);
    p->err = err[0];
    const bool all = piped && (!listens || !socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, in));  // a socket: writing to it when the program is gone raises no signal
    p->in = in[0];
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    if (listens) posix_spawn_file_actions_adddup2(&files, in[1], 0);
    posix_spawn_file_actions_adddup2(&files, out[1], 1);
    posix_spawn_file_actions_adddup2(&files, err[1], 2);
    std::vector<char*> argv{const_cast<char*>(path.c_str())};
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    const int failed = all ? posix_spawn(&p->pid, path.c_str(), &files, nullptr, argv.data(), environ) : 0;
    posix_spawn_file_actions_destroy(&files);
    for (int f : {out[1], err[1], in[1]})
        if (f >= 0) close(f);
    if (!all) throw std::runtime_error("This film could not be started.");
    if (failed) {
        p->pid = 0;
        throw std::runtime_error(missing);
    }
    return p;
}
// line() hears what it prints as it comes; `stop` ends it. Returns its exit code, -1 when stopped.
int follow(Program& p, const std::function<void(const std::string&)>& line, const std::function<bool()>& stop, std::string& why) {
    std::string text[2];
    bool open[2] = {true, true}, stopped = false;
    Clock::time_point since;
    while (open[0] || open[1]) {
        if (!stopped && stop && stop()) stopped = true, since = Clock::now(), kill(p.pid, SIGTERM);  // it cleans up and leaves
        if (stopped && Clock::now() - since > std::chrono::seconds(3)) return -1;                    // or it is made to
        pollfd wait[2] = {{open[0] ? p.out : -1, POLLIN, 0}, {open[1] ? p.err : -1, POLLIN, 0}};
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
    const int code = p.end();
    while (!text[1].empty() && (text[1].back() == '\n' || text[1].back() == ' ')) text[1].pop_back();
    why = text[1].substr(text[1].find_last_of("\r\n") + 1);  // npos + 1 is 0
    if (stopped) return -1;
    return code;
}
#endif

int run(const std::vector<std::string>& args, const std::function<void(const std::string&)>& line, const std::function<bool()>& stop, std::string& why) {
    return follow(*start(args), line, stop, why);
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
#ifdef _WIN32
        std::error_code e;
        const fs::path base = fs::temp_directory_path(e) / "Density";  // the user's own
        fs::create_directories(base, e);
        for (const auto& old : fs::directory_iterator(base, e)) {  // left by one that was killed
            const std::string name = old.path().filename().string();
            const int pid = name.starts_with("guest-") ? std::atoi(name.c_str() + 6) : 0;
            const HANDLE other = pid > 0 ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid)) : nullptr;
            if (pid > 0 && !other && GetLastError() == ERROR_INVALID_PARAMETER) fs::remove_all(old.path(), e);
            if (other) CloseHandle(other);
        }
        std::random_device random;
        const fs::path made = base / ("guest-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(random()));
        if (!fs::create_directory(made, e)) throw std::runtime_error("There is no place for this film's working files.");
        path = made;
#else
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
    explicit Gone(fs::path p) : path(std::move(p)) {}
    Gone(const Gone&) = delete;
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
// LIGHT2: what the program would make of a LIGHT1 first. `most` as it reads it, for the same numbers.
void writeNumbers(const fs::path& file, const Photo& p) {
    std::ostringstream head;
    head << (p.white > 0 ? p.white : double(cameraWhite));
    const double most = std::stod(head.str());
    const int w = p.linear.width, h = p.linear.height;
    std::vector<uint16_t> v(size_t(w) * h);
#pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            v[i] = uint16_t(std::clamp(p.linear.data[i * 3 + size_t(y & 1) + size_t(x & 1)] / most, 0., 1.) * 65535 + .5);
        }
    std::ofstream out(file, std::ios::binary);
    out << "LIGHT2 " << w << ' ' << h << ' ' << p.kelvin << ' ' << head.str() << '\n';
    out.write(reinterpret_cast<const char*>(v.data()), std::streamsize(v.size() * 2));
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

// A photo that was opened before anybody asked for it.
struct Opened {
    std::unique_ptr<Program> program;  // waits with it. Null: it has left, or never came
    std::unique_ptr<Gone> light;       // what the program reads instead, of a photo it doesn't know
};
class Opener {
public:
    ~Opener() { forget(); }
    void expect(const fs::path& photo, Film film, std::function<Photo()> open) {
        const std::lock_guard g(lock_);
        if (wish_ ? wish_->photo == photo : photo_ == photo && (busy_ || alive())) return;
        wish_ = Wish{photo, film, std::move(open)};
        if (!thread_.joinable()) closing_ = false, thread_ = std::thread([this] { run(); });
        news_.notify_all();
    }
    // Whoever takes it, has it alone. Waits while it is being opened: that has to be done anyway.
    Opened take(const fs::path& photo, const std::function<bool()>& stop) {
        std::unique_lock g(lock_);
        if (wish_ && wish_->photo == photo) return wish_.reset(), Opened{};  // not begun
        if (photo_ != photo) return {};
        while (busy_)
            if (news_.wait_for(g, std::chrono::milliseconds(50)); stop()) return {};
        photo_.clear();
        return std::move(opened_);
    }
    void forget() {
        {
            const std::lock_guard g(lock_);
            closing_ = true, wish_.reset();
        }
        news_.notify_all();
        if (thread_.joinable()) thread_.join();
        opened_ = {}, photo_.clear();
    }

private:
    struct Wish { fs::path photo; Film film; std::function<Photo()> open; };
    bool alive() {
        return opened_.program ? opened_.program->running() : bool(opened_.light);
    }
    bool unwanted() {
        const std::lock_guard g(lock_);
        return closing_ || wish_;
    }
    void run() {
        std::unique_lock g(lock_);
        for (;;) {
            news_.wait(g, [&] { return closing_ || wish_; });
            if (closing_) return;
            const Wish w = *std::exchange(wish_, {});
            photo_ = w.photo, busy_ = true;
            Opened old = std::move(opened_), now;
            g.unlock();
            old = {};  // it ends before the next one begins: both hold a photo in memory
            try {
                now = prepare(w);
            } catch (const std::exception&) {}  // then it takes as long as it always did
            g.lock();
            opened_ = std::move(now), busy_ = false;
            news_.notify_all();
        }
    }
    Opened prepare(const Wish& w) {
        Opened o;
        if (int code = begin(o, w, w.photo); code != 3 || !w.open || unwanted()) return o;
        auto light = std::make_unique<Gone>(folder().file("light"));
        writeNumbers(light->path, w.open());
        o.light = std::move(light);
        if (!unwanted()) begin(o, w, o.light->path);
        return o;
    }
    // -1 once it waits with the photo, else how it left.
    int begin(Opened& o, const Wish& w, const fs::path& from) {
        o.program = start({"ready", filmNumber(w.film), from.string()}, true);
        Program& p = *o.program;
        const auto late = patience(guestPatience);
        while (!unwanted() && !late()) {
            const int said = p.prints(50);
            if (!said) continue;
            if (said > 0) return -1;
            const int code = p.end();
            o.program.reset();
            return code;
        }
        o.program.reset();
        return 255;
    }

    std::mutex lock_;
    std::condition_variable news_;
    std::optional<Wish> wish_;   // the latest; an older one is not wanted any more
    fs::path photo_;             // the one below, or the one being opened
    bool busy_ = false, closing_ = false;
    Opened opened_;
    std::thread thread_;
};
std::atomic<bool> everOpened{false};
Opener& opener() {
    folder();  // made first, so gone last
    static Opener o;
    return o;
}
}  // namespace

constexpr size_t guestCount = size_t(filmCount) - std::size(filmLabels);
const std::vector<FilmLabel>& films() {
    static std::vector<std::pair<std::string, std::string>> said;  // what the names point to
    static const std::vector<FilmLabel> all = [] {
        if (std::string why; !program().empty()) try {
                const int code = run({"films"}, [](const std::string& l) {
                    const auto tab = l.find('\t');
                    if (tab != std::string::npos && tab && said.size() < guestCount) said.emplace_back(l.substr(0, tab), l.substr(tab + 1));
                }, patience(filmsPatience), why);
                if (code) said.clear();
            } catch (const std::exception&) { said.clear(); }
        std::vector<FilmLabel> out(std::begin(filmLabels), std::end(filmLabels));
        for (auto& l : out) l.offered = said.empty();  // while there are guests, they are the films
        const size_t guests = said.size();
        while (said.size() < guestCount) said.emplace_back("Guest film", "Its program isn't on this computer");
        for (size_t i = 0; i < guestCount; ++i) out.push_back({Film(int(Film::Guest1) + int(i)), said[i].first.c_str(), said[i].second.c_str(), i < guests,
                                                                            said[i].second.starts_with("Black and white")});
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

void guestExpect(const fs::path& photo, Film film, std::function<Photo()> open) {
    try {
        everOpened = true;
        opener().expect(photo, film, std::move(open));
    } catch (const std::exception&) {}  // no folder or no thread: it takes as long as it always did
}
void guestForget() {
    if (everOpened) try {
            opener().forget();
        } catch (const std::exception&) {}
}

bool guestDevelop(const fs::path& photo, const std::function<Photo()>& open, const Shot& shot, const GuestWatch& watch) {
    const Gone out{folder().file("picture")};
    int w = 0, h = 0, top = 0;  // rows from `top` down have been handed over
    std::string why;
    auto heard = Clock::now();
    const auto stopped = [&] { return watch.stop && watch.stop(); };
    const auto begin = [&] {
        top = h;
        if (watch.size) watch.size(w, h);
    };
    const auto hand = [&](int y) {
        if (watch.rows) watch.rows(y, top - y, readRows(out.path, w, y, top - y));
        top = y;
    };
    const auto line = [&](const std::string& l) {
        heard = Clock::now();
        if (sized(l, w, h)) begin();
        else if (l == "again" && w) begin();
        else if (l.starts_with("rows ") && w) {
            std::istringstream in(l.substr(5));
            int y = 0, rows = 0;
            if (!(in >> y >> rows) || y < 0 || rows < 1 || y > h - rows) fail("it gave rows its picture hasn't got.");
            if (y + rows == top) hand(y);  // out of turn: they come at the end
        }
    };
    const auto enough = [&] { return stopped() || Clock::now() - heard > std::chrono::seconds(3 * guestPatience); };
    const std::string film = filmNumber(shot.recipe.film), stops = number(shot.recipe.exposure), seed = std::to_string(int32_t(shot.seed));
    const auto develop = [&](const fs::path& from) {
        w = h = top = 0, heard = Clock::now();
        return ask({"develop", film, stops, seed, from.string(), out.path.string()}, line, enough, why);
    };
    int code = 1;
    std::unique_ptr<Gone> light;
    Opened ready = opener().take(photo, stopped);
    light = std::move(ready.light);
    if (ready.program) {  // whatever goes wrong with it, the usual way is still there
        const std::string order = film + ' ' + stops + ' ' + seed + ' ' + out.path.string() + '\n';
        if (ready.program->tell(order)) code = follow(*ready.program, line, enough, why);
        if (!w && !code) code = 1;  // it had left already
        if (code == 3) code = 1;
        ready.program.reset();
    }
    if (code > 0) code = light ? 3 : develop(photo);
    if (code == 3) {  // not a RAW it knows: the photo as Density sees it
        if (stopped()) return false;
        if (!light) light = std::make_unique<Gone>(folder().file("light")), writeNumbers(light->path, open());
        code = develop(light->path);
        if (code == 3) writeLight(light->path, open()), code = develop(light->path);
    }
    if (code < 0 && stopped()) return false;
    if (code < 0) fail("it doesn't answer.");
    if (code) fail(why);
    if (!w) fail("it gave a picture without a size.");
    while (top > 0) {
        if (stopped()) return false;
        hand(std::max(0, top - 256));
    }
    return true;
}

}  // namespace latent
