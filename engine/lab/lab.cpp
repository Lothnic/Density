// density-lab: develops one photo with several renderers and says how long each took and how their pictures differ. README.md has examples.
// A renderer is any program that answers `develop FILM STOPS SEED PHOTO OUT` as latent/guest.h describes.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Strings = std::vector<std::string>;
static double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
[[noreturn]] static void fail(const std::string &why) { throw std::runtime_error(why); }
static volatile std::sig_atomic_t interrupted = 0;

static const char *usage =
    "density-lab renderers                          the ones it knows by name\n"
    "density-lab develop PHOTO -r RENDERER -o OUT   a picture for each film, as PNG\n"
    "density-lab compare PHOTO -r FIRST -r OTHER..  how the others' pictures differ from the first one's\n"
    "density-lab bench   PHOTO -r FIRST -r OTHER..  how long each takes, in turns\n"
    "density-lab alone COMMAND...                   any command, when nobody else is measuring\n"
    "\n"
    "PHOTO      a RAW, a JPEG or PNG, or `test` for a test picture of 6 MP (`test:24` for 24)\n"
    "RENDERER   a name or a program, with settings for its environment: [LABEL=]native[,KEY=VALUE...]\n"
    "--film neon|helium|silver|copper|xenon|all (default neon)   --stops -4..2 (0)   --seed N (42)\n"
    "-o PLACE   develop: OUT.png or a folder; compare: a folder for the pictures and crops side by side\n"
    "--runs N   bench: 3   --json   bench and compare: one line of JSON for each result\n";

// --- renderers ---
struct Renderer { std::string label, program; Strings env; bool original = false; };
static const fs::path root = DENSITY_ROOT;
struct Known { const char *name; fs::path program; const char *about; };
static std::vector<Known> known() {
    std::vector<Known> all{{"native", root / "engine/build/native/density-engine", "the renderer built from this folder's sources"},
                           {"v0.1.1", root / "build/reference/v0.1.1/density-engine", "the reference, as released"},
                           {"v0.2.0", root.parent_path() / "Density_app/density-engine", "the one in Density_app"}};
    for (const char *b : {"density", "latent"}) if (const fs::path p = root / "build" / b / "latent/density"; fs::exists(p) || !strcmp(b, "latent")) { all.push_back({"original", p, "Density's own films Helium and Neon (core/film), every crystal"}); break; }
    return all;
}
static Renderer renderer(const std::string &text) {
    Renderer r; std::istringstream in(text); std::string part; std::getline(in, part, ',');
    for (std::string e; std::getline(in, e, ',');) { if (e.find('=') == std::string::npos) fail("A setting is KEY=VALUE, not " + e); r.env.push_back(e); }
    r.label = text; if (const auto at = part.find('='); at != std::string::npos) r.label = part.substr(0, at), part.erase(0, at + 1);
    r.program = part; for (const auto &k : known()) if (part == k.name) r.program = k.program, r.original = part == "original";
    if (access(r.program.c_str(), X_OK) || fs::is_directory(r.program)) fail("No renderer " + r.program + ". `density-lab renderers` lists the names.");
    r.program = fs::canonical(r.program); return r;
}

// --- one at a time, and only with memory to spare ---
static fs::path cache() {
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME"); const fs::path p = (c && *c ? fs::path(c) : fs::path(home ? home : "/tmp") / ".cache") / "density-lab";
    fs::create_directories(p); return p;
}
static double freeMegabytes() { std::ifstream in("/proc/meminfo"); for (std::string k, unit; in >> k;) { double v; if (k == "MemAvailable:" && in >> v) return v / 1024; std::getline(in, unit); } return 1e9; }
class Turn {        // always the same file, whatever XDG_CACHE_HOME says, or two would measure at once
    int file;
public:
    explicit Turn(double megabytes) : file(open(("/tmp/density-lab-" + std::to_string(getuid()) + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600)) {
        if (file < 0) fail("Cannot take turns: no lock in /tmp");
        if (flock(file, LOCK_EX | LOCK_NB)) { fputs("waiting for another measurement\n", stderr); while (flock(file, LOCK_EX)) if (interrupted) fail("stopped"); }
        const auto start = Clock::now();
        for (bool told = false; freeMegabytes() < megabytes; sleep(2)) {
            if (interrupted) fail("stopped");
            if (!told) fprintf(stderr, "waiting for memory: %.0f MB free, %.0f needed\n", freeMegabytes(), megabytes), told = true;
            if (since(start) > 300) { close(file); fail("Not enough free memory. Close something, or use a smaller picture (test:3)."); }
        }
    }
    ~Turn() { close(file); }
};

struct Folder { fs::path path; Folder() { std::string s = (cache() / "job-XXXXXX").string(); if (!mkdtemp(s.data())) fail("No place for working files"); path = s; } ~Folder() { std::error_code e; fs::remove_all(path, e); } };

struct Run { int code = 0; double seconds = 0, firstRows = 0, cpu = 0, megabytes = 0; std::string out, err; };
static Run run(const Strings &args, const Strings &env = {}, const std::string &folder = "") {
    int out[2], err[2]; if (pipe2(out, O_CLOEXEC) || pipe2(err, O_CLOEXEC)) fail("no pipe");
    const auto start = Clock::now(); const pid_t pid = fork(); if (pid < 0) fail("Cannot start " + args[0]);
    if (!pid) {
        dup2(out[1], 1); dup2(err[1], 2); for (const auto &e : env) putenv(strdup(e.c_str())); if (!folder.empty() && chdir(folder.c_str())) _exit(126);
        std::vector<char *> a; for (const auto &s : args) a.push_back(strdup(s.c_str())); a.push_back(nullptr); execvp(a[0], a.data()); perror(a[0]); _exit(127);
    }
    close(out[1]); close(err[1]); Run r; pollfd p[2] = {{out[0], POLLIN, 0}, {err[0], POLLIN, 0}}; bool killed = false;
    while (p[0].fd >= 0 || p[1].fd >= 0) {
        if (!killed && (interrupted || since(start) > 1800)) kill(pid, SIGTERM), killed = true;
        if (poll(p, 2, 200) <= 0) continue;
        for (int i = 0; i < 2; i++) if (p[i].fd >= 0 && p[i].revents) {
            char b[4096]; const ssize_t n = read(p[i].fd, b, sizeof b); if (n <= 0) { if (n < 0 && errno == EINTR) continue; close(p[i].fd); p[i].fd = -1; continue; }
            (i ? r.err : r.out).append(b, n); if (!i && !r.firstRows && r.out.find("\nrows ") != std::string::npos) r.firstRows = since(start);
        }
    }
    int status = 0; rusage u{}; while (wait4(pid, &status, 0, &u) < 0 && errno == EINTR) {}
    r.seconds = since(start); r.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status); r.megabytes = u.ru_maxrss / 1024.;
    r.cpu = u.ru_utime.tv_sec + u.ru_stime.tv_sec + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6; if (interrupted) fail("stopped"); return r;
}

// --- pictures ---
struct Rgb8 { int w = 0, h = 0; std::vector<uint8_t> v; const uint8_t *at(int x, int y) const { return &v[((size_t)y * w + x) * 3]; } };
static void savePng(const fs::path &file, const Rgb8 &p) {
    std::vector<uint8_t> raw; raw.reserve((size_t)(p.w * 3 + 1) * p.h); for (int y = 0; y < p.h; y++) raw.push_back(0), raw.insert(raw.end(), p.at(0, y), p.at(0, y) + p.w * 3);
    uLongf size = compressBound(raw.size()); std::vector<uint8_t> packed(size); if (compress2(packed.data(), &size, raw.data(), raw.size(), 1) != Z_OK) fail("PNG");
    std::ofstream out(file, std::ios::binary); out.write("\x89PNG\r\n\x1a\n", 8); auto big = [](uint32_t n) { return std::string{char(n >> 24), char(n >> 16), char(n >> 8), char(n)}; };
    auto chunk = [&](const std::string &kind, const uint8_t *d, size_t n) { const uLong c = crc32(crc32(0, (const Bytef *)kind.data(), 4), d, n); out << big(n) << kind; out.write((const char *)d, n); out << big(c); };
    const std::string head = big(p.w) + big(p.h) + std::string("\x08\x02\x00\x00\x00", 5); chunk("IHDR", (const uint8_t *)head.data(), head.size()); chunk("IDAT", packed.data(), size); chunk("IEND", (const uint8_t *)"", 0);
    if (!out.flush()) fail("Cannot write " + file.string());
}
static Rgb8 readPpm(const fs::path &file) {
    std::ifstream in(file, std::ios::binary); std::string kind; Rgb8 p; int most = 0; if (!(in >> kind >> p.w >> p.h >> most) || kind != "P6" || most != 255) fail("Cannot read " + file.string());
    in.get(); p.v.resize((size_t)p.w * p.h * 3); if (!in.read((char *)p.v.data(), p.v.size())) fail("Cut short: " + file.string()); return p;
}
static Rgb8 decode(const fs::path &file, const fs::path &folder) {
    const fs::path ppm = folder / "decoded.ppm"; const Run r = run({"ffmpeg", "-v", "error", "-y", "-i", file.string(), "-pix_fmt", "rgb24", "-frames:v", "1", ppm.string()});
    if (r.code) fail("Cannot read " + file.string() + " (needs ffmpeg): " + r.err); Rgb8 p = readPpm(ppm); fs::remove(ppm); return p;
}

// The test picture: 18 even patches on top (grey from 7 stops under white to 3 over it, then colours), below them a ramp, lines
// getting finer, and lamps in the dark. In Density's linear light, grey .18.
struct Patch { int x, y, w, h; std::string name; };
static constexpr float colours[6][3] = {{.4f, .05f, .04f}, {.06f, .3f, .06f}, {.03f, .06f, .4f}, {.5f, .4f, .04f}, {.35f, .2f, .13f}, {.12f, .2f, .4f}};
static std::vector<Patch> patches(int w, int h) {
    std::vector<Patch> all; const int side = w / 9, tall = h / 4; static const char *names[6] = {"red", "green", "blue", "yellow", "skin", "sky"};
    for (int i = 0; i < 18; i++) { char n[16]; if (i < 12) snprintf(n, sizeof n, "grey %+.1f", i - 8.); else snprintf(n, sizeof n, "%s", names[i - 12]); all.push_back({i % 9 * side, i / 9 * tall, side, tall, n}); }
    return all;
}
static void writeTest(const fs::path &file, double megapixels) {
    const int w = std::max(180, (int)std::lround(std::sqrt(megapixels * 1.5e6))), h = std::max(120, (int)std::lround(w / 1.5)); std::vector<float> v((size_t)w * h * 3, .002f);
    auto put = [&](int x, int y, float r, float g, float b) { float *p = &v[((size_t)y * w + x) * 3]; p[0] = r, p[1] = g, p[2] = b; }; int i = 0;
    for (const auto &p : patches(w, h)) { for (int y = p.y; y < p.y + p.h; y++) for (int x = p.x; x < p.x + p.w; x++) if (i < 12) { const float g = .18f * std::exp2(i - 8.f); put(x, y, g, g, g); } else put(x, y, colours[i - 12][0], colours[i - 12][1], colours[i - 12][2]); i++; }
    const int half = h / 4 * 2, ramp = h / 8;
    for (int y = half; y < half + ramp; y++) for (int x = 0; x < w; x++) { const float g = std::exp2(-10 + 12.f * x / w); put(x, y, g, g, g); }
    for (int y = half + ramp; y < half + 2 * ramp; y++) for (int x = 0; x < w; x++) { const float period = 40 * std::exp2(-4.5f * x / w) * w / 3000, g = std::sin(6.2831853f * x / period) > 0 ? .5f : .05f; put(x, y, g, g, g); }
    for (int k = 0; k < 10; k++) { const int cx = w * (2 * k + 1) / 20, cy = half + 2 * ramp + (h - half - 2 * ramp) / 2, r = std::max(1, w * (k + 1) / 1500); for (int y = std::max(0, cy - r); y <= std::min(h - 1, cy + r); y++) for (int x = std::max(0, cx - r); x <= std::min(w - 1, cx + r); x++) if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) put(x, y, 2.4f, 2.2f, 1.7f); }
    std::ofstream out(file, std::ios::binary); out << "LIGHT1 " << w << ' ' << h << " 5000 2.42\n"; out.write((const char *)v.data(), v.size() * 4); if (!out) fail("The disk is full");
}

struct Photo { fs::path file; bool test = false; double megapixels = 24; };      // a RAW's size is not known; most are no larger
static Photo photo(const std::string &name, const fs::path &folder) {
    Photo p; if (name == "test" || name.starts_with("test:")) { p.test = true; p.megapixels = name.size() > 5 ? std::stod(name.substr(5)) : 6; if (!(p.megapixels > 0 && p.megapixels <= 50)) fail("A test picture has up to 50 MP"); writeTest(p.file = folder / "test.light", p.megapixels); return p; }
    p.file = fs::absolute(name); if (!fs::is_regular_file(p.file)) fail("No photo " + name);
    std::string e = p.file.extension().string(); for (char &c : e) c = (char)std::tolower(c);
    if (e != ".jpg" && e != ".jpeg" && e != ".png") return p;
    const Rgb8 seen = decode(p.file, folder); std::vector<float> v(seen.v.size()); for (size_t i = 0; i < v.size(); i++) { const float s = seen.v[i] / 255.f; v[i] = s <= .04045f ? s / 12.92f : std::pow((s + .055f) / 1.055f, 2.4f); }
    p.file = folder / "photo.light"; p.megapixels = seen.w * (double)seen.h / 1e6; std::ofstream out(p.file, std::ios::binary); out << "LIGHT1 " << seen.w << ' ' << seen.h << " 5500 1\n"; out.write((const char *)v.data(), v.size() * 4); if (!out) fail("The disk is full"); return p;
}

// --- developing ---
struct Order { std::string stops = "0", seed = "42"; };
static const char *filmNames[5] = {"neon", "helium", "silver", "copper", "xenon"};
struct Result { Run run; Rgb8 picture; std::map<std::string, double> stages; std::string backend; };

// Density's own films have no program of their own: a room for one photo, and what its print looks like.
static Result original(const Renderer &r, int film, const Order &o, const std::string &source, const fs::path &folder) {
    if (film >= 2) fail("Density's own films are neon and helium"); if (source.starts_with("test") || source.ends_with(".light")) fail("Density's own films need a photo, not the test picture");
    const std::string room = (folder / "room").string(), tif = (folder / "print.tif").string(); fs::remove_all(room); Strings env = r.env; env.push_back("DENSITY_GUEST="); Result out;
    for (const Strings &a : std::vector<Strings>{{"hang", source}, {"choose", "1", std::string("film=") + filmNames[film], "exposure=" + o.stops}, {"develop"}, {"print", "1"}, {"save", "1", tif}}) {
        Strings all{r.program, room}; all.insert(all.end(), a.begin(), a.end()); const Run s = run(all, env); if (s.code) fail(r.label + ": " + s.err + s.out); if (a[0] == "develop") out.run = s;
    }
    out.picture = decode(tif, folder); fs::remove(tif); fs::remove_all(room); return out;
}
static Result develop(const Renderer &r, int film, const Order &o, const Photo &p, const std::string &source, const fs::path &folder, bool keep) {
    if (r.original) return original(r, film, o, p.test ? "test" : fs::absolute(source).string(), folder);
    const fs::path to = folder / "picture"; Strings env = r.env; env.push_back("DENSITY_ENGINE_PROFILE=1"); env.push_back("DENSITY_ENGINE_STAGES=1"); env.push_back("XDG_CACHE_HOME=" + (folder / "cache").string()); fs::create_directories(folder / "cache");
    // NVIDIA's own store of finished shaders stays where it is: a first start would be measured otherwise.
    if (const char *h = getenv("HOME"); h && !getenv("__GL_SHADER_DISK_CACHE_PATH")) env.push_back(std::string("__GL_SHADER_DISK_CACHE_PATH=") + h + "/.cache/nvidia");
    Result out; out.run = run({r.program, "develop", std::to_string(film), o.stops, o.seed, p.file.string(), to.string()}, env); if (out.run.code) fail(r.label + " failed (" + std::to_string(out.run.code) + "): " + out.run.err);
    if (sscanf(out.run.out.c_str(), "size %d %d", &out.picture.w, &out.picture.h) != 2) fail(r.label + " gave no size");
    std::istringstream in(out.run.err); for (std::string l; std::getline(in, l);) { char name[64]; double s; if (sscanf(l.c_str(), "stage: %63[^=]= %lf", name, &s) == 2) { std::string n = name; while (!n.empty() && n.back() == ' ') n.pop_back(); out.stages[n] += s; } if (l.starts_with("card: ") && l.find("batches") != std::string::npos) out.backend = "card"; }
    const size_t n = (size_t)out.picture.w * out.picture.h * 3; if (fs::file_size(to) != n) fail(r.label + ": the picture has the wrong size");
    if (keep) { out.picture.v.resize(n); std::ifstream f(to, std::ios::binary); f.read((char *)out.picture.v.data(), n); } fs::remove(to); return out;
}

// --- how two pictures differ ---
struct Difference { double same = 0, average = 0, blocksAverage = 0, blocksMost = 0; int most = 0; double channel[3] = {}; };
static Difference difference(const Rgb8 &a, const Rgb8 &b) {
    if (a.w != b.w || a.h != b.h) fail("The pictures have different sizes: " + std::to_string(a.w) + "x" + std::to_string(a.h) + " and " + std::to_string(b.w) + "x" + std::to_string(b.h));
    Difference d; size_t same = 0; double sum = 0; constexpr int block = 32;                                 // grain averages out over a block, tone does not
    for (size_t i = 0; i < a.v.size(); i++) { const int e = b.v[i] - a.v[i]; same += !e; sum += std::abs(e); d.most = std::max(d.most, std::abs(e)); d.channel[i % 3] += e; }
    size_t blocks = 0; for (int y = 0; y + block <= a.h; y += block) for (int x = 0; x + block <= a.w; x += block) for (int c = 0; c < 3; c++) {
        int e = 0; for (int j = 0; j < block; j++) for (int i = 0; i < block; i++) e += b.at(x + i, y + j)[c] - a.at(x + i, y + j)[c];
        const double v = std::abs(e) / double(block * block); d.blocksAverage += v; d.blocksMost = std::max(d.blocksMost, v); blocks++;
    }
    d.same = 100. * same / a.v.size(); d.average = sum / a.v.size(); d.blocksAverage /= std::max<size_t>(1, blocks); for (double &c : d.channel) c /= a.v.size() / 3.; return d;
}
// Grain in an even patch. Strength: from pixels 8 apart, so that a slow change of light does not count. Texture: how much smaller the
// step to the next pixel is; 1 is grain finer than a pixel, less is coarser.
struct Grain { double mean[3], strength[3], texture[3]; };
static Grain grain(const Rgb8 &p, const Patch &q) {
    Grain g{}; const int x0 = q.x + q.w / 4, x1 = q.x + q.w * 3 / 4, y0 = q.y + q.h / 4, y1 = q.y + q.h * 3 / 4;
    for (int c = 0; c < 3; c++) { double sum = 0, near = 0, far = 0; size_t n = 0; for (int y = y0; y < y1; y++) for (int x = x0; x + 8 < x1; x++) { const int v = p.at(x, y)[c], a = v - p.at(x + 1, y)[c], b = v - p.at(x + 8, y)[c]; sum += v; near += a * a; far += b * b; n++; } if (!n) continue; g.mean[c] = sum / n; g.strength[c] = std::sqrt(far / n / 2); g.texture[c] = far > 0 ? std::sqrt(near / far) : 1; }
    return g;
}
static Rgb8 sideBySide(const std::vector<Rgb8> &all) {       // a row for each renderer: three places at full size, 4 grey pixels between
    const int side = std::min({480, all[0].w / 3, all[0].h}); Rgb8 out{side * 3 + 8, (side + 4) * (int)all.size() - 4, {}}; out.v.assign((size_t)out.w * out.h * 3, 128);
    for (size_t k = 0; k < all.size(); k++) for (int i = 0; i < 3; i++) for (int y = 0; y < side; y++) memcpy(&out.v[((k * (side + 4) + y) * out.w + i * (side + 4)) * 3], all[k].at((all[k].w - side) * i / 2, (all[k].h - side) * (i + 1) / 4 + y), side * 3);
    return out;
}

static double middle(std::vector<double> v) { std::sort(v.begin(), v.end()); const size_t n = v.size(); return n ? (v[n / 2] + v[(n - 1) / 2]) / 2 : 0; }
static std::string inQuotes(const std::string &s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + '"'; }

static int work(int n, char **a) {
    const std::string what = n > 1 ? a[1] : "";
    if (what == "renderers") { for (const auto &k : known()) printf("%-9s %s\n          %s%s\n", k.name, k.about, k.program.c_str(), access(k.program.c_str(), X_OK) ? "  (not there)" : ""); return 0; }
    if (what == "alone" && n > 2) { Strings args(a + 2, a + n); const Turn turn(1000); const pid_t pid = fork(); if (!pid) { a[n] = nullptr; execvp(a[2], a + 2); perror(a[2]); _exit(127); } int s = 0; while (waitpid(pid, &s, 0) < 0 && errno == EINTR) if (interrupted) kill(pid, SIGTERM); return WIFEXITED(s) ? WEXITSTATUS(s) : 128 + WTERMSIG(s); }
    if ((what != "develop" && what != "compare" && what != "bench") || n < 3) { fputs(usage, stderr); return 2; }

    const std::string source = a[2]; std::vector<Renderer> all; Order o; std::string film = "neon", to; int runs = 3; bool json = false;
    for (int i = 3; i < n; i++) {
        const std::string k = a[i]; if (k == "--json") { json = true; continue; } if (i + 1 >= n) fail("What for " + k + "?"); const std::string v = a[++i];
        if (k == "-r") all.push_back(renderer(v)); else if (k == "--film") film = v; else if (k == "--stops") o.stops = v; else if (k == "--seed") o.seed = v; else if (k == "-o") to = v; else if (k == "--runs") runs = std::max(1, std::stoi(v)); else fail("No option " + k);
    }
    if (all.empty()) all.push_back(renderer("native")); if (what == "compare" && all.size() < 2) fail("compare needs two renderers: -r FIRST -r OTHER"); if (what == "develop" && to.empty()) fail("Where to? -o OUT.png");
    std::vector<int> films; for (int f = 0; f < 5; f++) if (film == filmNames[f] || film == "all") films.push_back(f); if (films.empty()) fail("film is neon, helium, silver, copper, xenon or all");
    const Folder folder; const Photo p = photo(source, folder.path); const double needed = 450 + p.megapixels * 48;      // measured: 1270 MB at 24 MP, and some to spare
    const bool one = what == "develop" && films.size() == 1 && all.size() == 1 && to.ends_with(".png"); if (!to.empty() && !one) fs::create_directories(to);
    auto file = [&](const Renderer &r, int f) { std::string l = r.label; for (char &c : l) if (!isalnum((unsigned char)c) && !strchr("._-", c)) c = '_'; return fs::path(to) / (std::string(filmNames[f]) + "_" + l + ".png"); };

    if (what == "bench") {
        for (int f : films) {
            struct Times { std::vector<double> whole, first, cpu; double memory = 0; std::map<std::string, std::vector<double>> stages; std::string backend; }; std::vector<Times> t(all.size());
            for (int k = 0; k < runs; k++) for (size_t j = 0; j < all.size(); j++) {
                const size_t i = k % 2 ? all.size() - 1 - j : j; const Turn turn(needed); const Result r = develop(all[i], f, o, p, source, folder.path, false);
                t[i].whole.push_back(r.run.seconds); t[i].first.push_back(r.run.firstRows); t[i].cpu.push_back(r.run.cpu); t[i].memory = std::max(t[i].memory, r.run.megabytes); t[i].backend = r.backend; for (const auto &[s, v] : r.stages) t[i].stages[s].push_back(v);
            }
            if (!json) printf("\n%s, %s, %d runs\n%-36s %8s %15s %8s %8s %8s %7s\n", filmNames[f], source.c_str(), runs, "", "middle", "range", "first", "cpu", "memory", "speed");
            for (size_t i = 0; i < all.size(); i++) {
                const auto [low, high] = std::minmax_element(t[i].whole.begin(), t[i].whole.end()); const double m = middle(t[i].whole);
                if (json) { printf("{\"renderer\":%s,\"film\":\"%s\",\"seconds\":%.3f,\"least\":%.3f,\"most\":%.3f,\"first_rows\":%.3f,\"cpu\":%.3f,\"megabytes\":%.0f,\"stages\":{", inQuotes(all[i].label).c_str(), filmNames[f], m, *low, *high, middle(t[i].first), middle(t[i].cpu), t[i].memory); bool comma = false; for (const auto &[s, v] : t[i].stages) printf("%s%s:%.3f", comma ? "," : "", inQuotes(s).c_str(), middle(v)), comma = true; puts("}}"); continue; }
                printf("%-36s %6.2f s %6.2f - %4.2f s %6.2f s %6.2f s %5.0f MB %6.2fx%s\n", all[i].label.c_str(), m, *low, *high, middle(t[i].first), middle(t[i].cpu), t[i].memory, middle(t[0].whole) / m, t[i].backend.empty() && !all[i].original ? "  (did not say that it used the card)" : "");
                for (const auto &[s, v] : t[i].stages) printf("    %-32s %6.2f s\n", s.c_str(), middle(v));
            }
            fflush(stdout);
        }
        return 0;
    }
    bool same = true;
    for (int f : films) {
        std::vector<Rgb8> pictures;
        for (const auto &r : all) { { const Turn turn(needed); Result d = develop(r, f, o, p, source, folder.path, true); fprintf(stderr, "%-8s %-36s %.2f s\n", filmNames[f], r.label.c_str(), d.run.seconds); pictures.push_back(std::move(d.picture)); } if (!to.empty()) savePng(one ? fs::path(to) : file(r, f), pictures.back()); if (what == "develop") pictures.clear(); }
        if (what == "develop") continue;
        for (size_t i = 1; i < all.size(); i++) {
            const Difference d = difference(pictures[0], pictures[i]); same &= d.most == 0;
            if (json) { printf("{\"film\":\"%s\",\"first\":%s,\"other\":%s,\"same_percent\":%.4f,\"average\":%.4f,\"most\":%d,\"block_average\":%.4f,\"block_most\":%.4f,\"tint\":[%.4f,%.4f,%.4f]}\n", filmNames[f], inQuotes(all[0].label).c_str(), inQuotes(all[i].label).c_str(), d.same, d.average, d.most, d.blocksAverage, d.blocksMost, d.channel[0], d.channel[1], d.channel[2]); continue; }
            printf("\n%s: %s against %s\n", filmNames[f], all[i].label.c_str(), all[0].label.c_str()); if (!d.most) { puts("  the same picture, every byte"); continue; }
            printf("  same values      %.2f %%\n  a value differs  %.2f on average, %d at most (of 255)\n  tone, 32 px      %.2f on average, %.2f at most\n  red green blue   %+.2f %+.2f %+.2f\n", d.same, d.average, d.most, d.blocksAverage, d.blocksMost, d.channel[0], d.channel[1], d.channel[2]);
            if (!p.test) continue;
            printf("  %-11s %-29s %-23s %s\n", "patch", "mean of first, then by how much", "grain, of the first's", "texture, first -> other");
            for (const auto &q : patches(pictures[0].w, pictures[0].h)) {
                const Grain x = grain(pictures[0], q), y = grain(pictures[i], q); printf("  %-9s", q.name.c_str()); for (int c = 0; c < 3; c++) printf(" %5.1f", x.mean[c]); printf("  "); for (int c = 0; c < 3; c++) printf(" %+5.2f", y.mean[c] - x.mean[c]); printf("   ");
                for (int c = 0; c < 3; c++) if (x.strength[c] > .3) printf(" %4.0f%%", 100 * y.strength[c] / x.strength[c]); else printf("    -%s", ""); printf("   "); for (int c = 0; c < 3; c++) printf(" %.2f>%.2f", x.texture[c], y.texture[c]); puts("");
            }
        }
        if (!to.empty()) { const fs::path s = fs::path(to) / (std::string(filmNames[f]) + "_side_by_side.png"); savePng(s, sideBySide(pictures)); if (!json) printf("  %s, from the top: ", s.c_str()); if (!json) for (size_t i = 0; i < all.size(); i++) printf("%s%s", i ? ", " : "", all[i].label.c_str()); if (!json) puts(""); }
        fflush(stdout);
    }
    return what == "compare" && !same;
}

int main(int n, char **a) {
    struct sigaction s{}; s.sa_handler = [](int) { interrupted = 1; }; for (int g : {SIGINT, SIGTERM, SIGHUP}) sigaction(g, &s, nullptr); signal(SIGPIPE, SIG_IGN);
    try { return work(n, a); } catch (const std::exception &e) { fprintf(stderr, "%s\n", e.what()); return 3; }
}
