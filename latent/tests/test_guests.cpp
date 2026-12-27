// Films from another program (guest.h), from the choice to the saved picture. This test is that program itself: run with
// one of its orders it answers like one.
#include "check.h"
#include "darkroom.h"
#include "guest.h"
#include "negativefile.h"
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
using namespace latent;
namespace fs = std::filesystem;

static uint8_t value(int x, int y, int c, int film) { return uint8_t(x * 3 + y * 7 + c * 50 + film * 11); }
static void put(std::ofstream& out, int w, int h, int film, int from = 0) {
    for (int y = from; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) out.put(char(value(x, y, c, film)));
}
// The first time it is asked for this, it fails, as if it was refused the card.
static bool refused(const char* what) {
    const fs::path mark = fs::temp_directory_path() / ("latent_guests_" + std::to_string(getppid())) / what;
    if (fs::exists(mark)) return false;
    std::ofstream{mark};
    std::fputs("no card\n", stderr);
    return true;
}
static bool known(const std::string& light) {
    return light == "LIGHT1" || (light == "LIGHT2" && fs::exists(fs::temp_directory_path() / ("latent_guests_" + std::to_string(getppid())) / "short"));
}
static int guestProgram(int n, char** a) {
    const std::string what = a[1];
    if (what == "films") return std::puts("One\tthe first\nTwo\tBlack and white, the second\nThree\tFor sun"), 0;
    if (what == "small") return 3;
    if (what == "proof") {
        if (std::string(a[4]).ends_with(":0.3")) std::signal(SIGTERM, SIG_IGN), sleep(60);  // it hangs, and won't be told
        if (std::string(a[4]).ends_with(":0.7") && refused("proof")) return 1;
        std::ofstream out(a[3], std::ios::binary);
        std::puts("size 60 40");
        for (int i = 4; i < n; ++i) put(out, 60, 40, std::atoi(a[i]));
        return 0;
    }
    char line[4096], film[16], stops[32], seed[32], file[4096], order[] = "develop";
    char* asked[] = {a[0], order, film, stops, seed, a[3], file};
    if (what == "ready") {
        std::ifstream in(a[3], std::ios::binary);
        std::string word;
        if (!(in >> word) || !known(word)) return 3;
        std::ofstream{fs::temp_directory_path() / ("latent_guests_" + std::to_string(getppid())) / "waits"};
        std::puts("ready"), std::fflush(stdout);
        if (!std::fgets(line, sizeof line, stdin)) return 0;
        if (std::sscanf(line, "%15s %31s %31s %4095[^\n]", film, stops, seed, file) != 4) return 2;
        std::ofstream{fs::temp_directory_path() / ("latent_guests_" + std::to_string(getppid())) / "ordered"};
        if (std::atof(stops) == -2) return 1;  // it was ready, and then it can't
        a = asked;
    }
    // develop FILM STOPS SEED PHOTO OUT
    std::ifstream in(a[5], std::ios::binary);
    std::string word;
    int w = 0, h = 0;
    if (!(in >> word >> w >> h) || !known(word)) return 3;
    if (word == "LIGHT2") {  // grey 118: .18 of 1, or .425 of 2.42
        double kelvin = 0, most = 0;
        in >> kelvin >> most, in.get();
        std::vector<uint16_t> v(size_t(w) * h);
        if (!in.read(reinterpret_cast<char*>(v.data()), std::streamsize(v.size() * 2)) || in.get() != EOF || std::abs(v[0] / 65535. * most - .18) > .02) return std::fputs("no such light\n", stderr), 1;
    }
    if (std::atof(a[3]) == 2) return std::fputs("a note\nout of film\n", stderr), 1;
    std::printf("size %d %d\n", w, h);
    std::fflush(stdout);
    if (std::atof(a[3]) == -1 && refused("film")) return 74;
    if (std::atof(a[3]) == 1) sleep(60);  // to be stopped
    {
        std::ofstream out(a[6], std::ios::binary);
        put(out, w, h, std::atoi(a[2]));
    }
    if (std::atof(a[3]) == 1.7) return std::printf("rows %d 1\nrows 2 3\n", h - 1), 0;
    if (std::atof(a[3]) == 1.5) std::printf("rows %d %d\nagain\n", h / 2, h - h / 2);
    std::printf("rows %d %d\nrows 0 %d\n", h / 2, h - h / 2, h / 2);
    return 0;
}

int main(int n, char** a) {
    if (n > 1) return guestProgram(n, a);
    char self[4096];
    const ssize_t k = readlink("/proc/self/exe", self, sizeof self);
    setenv("DENSITY_GUEST", std::string(self, size_t(k)).c_str(), 1);
    const fs::path base = fs::temp_directory_path() / ("latent_guests_" + std::to_string(getpid()));
    fs::create_directories(base);

    const auto& all = films();
    CHECK(all.size() == size_t(filmCount) && !all[0].offered && !all[1].offered && all[2].offered && all[3].offered && all[4].offered && !all[5].offered && !all[6].offered);
    CHECK(std::string(all[3].name) == "Two" && std::string(all[3].line) == "Black and white, the second" && all[3].grey && !all[2].grey && !all[4].grey && std::string(all[0].name) == "Helium");
    for (int v = 0; v < 256; ++v) {  // every value comes back, through the light too
        Image one(1, 1);
        one.data = {v / 256.f, v / 256.f, v / 256.f};
        CHECK(printPicture(one, Film::Guest1, {}).data[0] == v && std::lround(stored(Film::Guest1, through(Film::Guest1, v / 256.f)) * 256) == v);
        CHECK(std::abs(printPicture(one, Film::Guest1, {.contrast = 1e-9}).data[0] - v) <= 1);
    }
    const auto throws = [](const auto& f) { try { f(); return false; } catch (const std::exception&) { return true; } };
    CHECK(throws([] { check(Recipe{Film::Guest1, 0, Format::Medium, 0}); }) && throws([] { check(Recipe{Film::Guest1, 0, Format::ThirtyFive, 1}); }));

    Rgb8 grey(300, 201);
    std::fill(grey.data.begin(), grey.data.end(), uint8_t(118));
    writeJpeg(base / "photo.jpg", grey, 95);
    {
        Darkroom d(base / "room");
        const auto finish = [&](Id negative) {
            for (int i = 0; i < 1000; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(10)))
                for (const Ended& e : d.ended()) if (e.negative == negative) return e;
            return Ended{0, Ended::Failed, "never"};
        };
        const auto h = d.hang(base / "photo.jpg", {Film::Guest2});
        CHECK(h.trouble.empty() && h.clip);
        const Id negative = h.clip->negative;
        const Rgb8 proof = d.proof(negative, {Film::Guest2}, 60);
        CHECK(proof.width == 60 && proof.height == 40 && proof.data[0] == value(0, 0, 0, 1) && proof.data[(5 * 60 + 7) * 3 + 2] == value(7, 5, 2, 1));
        CHECK(d.proof(negative, {Film::Guest2}, 30).width == 30);
        guestPatience = 1;
        CHECK(throws([&] { d.proof(negative, {Film::Guest2, .3}, 60); }));
        guestPatience = 20;
        CHECK(d.proof(negative, {Film::Guest2, .7}, 60).data == proof.data);  // refused once

        d.develop(negative);
        const Ended e = finish(negative);
        CHECK(e.how == Ended::Ready);
        const Rgb8 straight = d.preview(negative, {}, 300);
        bool same = straight.width == 300 && straight.height == 201;
        for (int y = 0; same && y < 201; ++y)
            for (int x = 0; x < 300; ++x)
                for (int c = 0; c < 3; ++c) same = same && straight.data[(size_t(y) * 300 + x) * 3 + c] == value(x, y, c, 1);
        CHECK(same);
        CHECK(d.preview(negative, {.brightness = .5}, 300).data != straight.data && d.preview(negative, {}, 100).width == 100);
        CHECK(!d.negativeLook(negative, 200).data.empty());
        const auto clear = [](Film f) { return negativePicture(Image(1, 1), f, films()[size_t(f)].grey).data; };  // film with nothing on it
        CHECK(clear(Film::Guest1)[0] > clear(Film::Guest1)[2] + 80 && clear(Film::Guest2)[0] == 178 && clear(Film::Guest2)[2] == 178);  // Look.GREY
        CHECK(throws([&] { d.closer(negative, .5, .5, 1, 10, 10); }));
        d.save(d.print(h.clip->id, {}).print, SaveAs::Tiff, base / "out.tif");
        CHECK(fs::file_size(base / "out.tif") > 300 * 201 * 6);

        const Id slow = d.hangBeside(h.clip->id, {Film::Guest1, 1}).negative, broken = d.hangBeside(h.clip->id, {Film::Guest1, 2}).negative;
        d.develop(slow);
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        const auto from = std::chrono::steady_clock::now();
        d.stop(slow);
        CHECK(finish(slow).how == Ended::Stopped && std::chrono::steady_clock::now() - from < std::chrono::seconds(3));
        d.develop(broken);
        const Ended f = finish(broken);
        CHECK(f.how == Ended::Failed && f.text.find("out of film") != std::string::npos);
        const Id again = d.hangBeside(h.clip->id, {Film::Guest1, -1}).negative;
        d.develop(again);  // refused once
        CHECK(finish(again).how == Ended::Ready);
        guestPatience = 1;
        d.develop(slow);
        const Ended silent = finish(slow);
        CHECK(silent.how == Ended::Failed && silent.text.find("answer") != std::string::npos);
    }
    // A photo that was opened before it was asked for. As a light, because that is the only photo this program knows.
    {
        std::ofstream out(base / "a light", std::ios::binary);
        out << "LIGHT1 30 20 5000 1\n";
    }
    const auto photo = base / "a light", waits = base / "waits", ordered = base / "ordered";
    const auto wait = [&] { for (int i = 0; i < 300 && !fs::exists(waits); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10)); return fs::remove(waits); };
    const auto developed = [&](const fs::path& from, const std::function<Photo()>& open, int width, int height, Film film, double stops) {
        Image d;
        int top = -1;
        GuestWatch w;
        w.size = [&](int width, int height) { d = Image(width, height), top = height; };
        w.rows = [&](int y, int rows, const Image& part) {
            CHECK(y + rows == top && part.width == d.width && part.height == rows);
            top = y, std::copy(part.data.begin(), part.data.end(), d.data.begin() + y * d.width * 3);
        };
        const bool all = guestDevelop(from, open, {.recipe = {film, stops}}, w);
        bool same = all && !top && d.width == width && d.height == height;
        for (int y = 0; same && y < height; ++y)
            for (int x = 0; x < width; ++x)
                for (int c = 0; c < 3; ++c) same = same && std::lround(d.data[(size_t(y) * width + x) * 3 + c] * 256) == value(x, y, c, int(film) - int(Film::Guest1));
        return same;
    };
    const auto none = []() -> Photo { throw std::runtime_error("no other light"); };
    const auto develop = [&](Film film, double stops) { return developed(photo, none, 30, 20, film, stops); };
    CHECK(develop(Film::Guest1, 0) && !fs::exists(ordered));
    guestExpect(photo, Film::Guest1, none), guestExpect(photo, Film::Guest1, none);
    CHECK(wait() && develop(Film::Guest2, .5) && fs::remove(ordered));  // and with another film than it was opened for
    CHECK(develop(Film::Guest1, 0) && !fs::exists(ordered));            // once
    guestExpect(photo, Film::Guest1, none);
    CHECK(wait() && develop(Film::Guest1, -2) && fs::remove(ordered));  // it failed, the usual way did not
    guestExpect(photo, Film::Guest1, none);
    CHECK(wait());
    guestExpect(base / "photo.jpg", Film::Guest1, none);  // another one, that it can't open
    CHECK(develop(Film::Guest1, 0));  // with the one that is still open, or without
    fs::remove(ordered);
    CHECK(throws([&] { guestDevelop(base / "photo.jpg", []() -> Photo { throw std::runtime_error("no other light"); }, {.recipe = {Film::Guest1}}, {}); }));
    CHECK(develop(Film::Guest1, 1.5) && develop(Film::Guest1, 1.7));  // it begins again half way; it announces rows out of turn, and not all
    // A picture the program can't open, and one that knows the short kind of light.
    int opened = 0;
    const auto jpeg = [&] { return ++opened, openPhoto(base / "photo.jpg"); };
    CHECK(developed(base / "photo.jpg", jpeg, 300, 201, Film::Guest1, 0) && opened == 2);  // the long kind, after the short one was refused
    std::ofstream{base / "short"};
    CHECK(developed(base / "photo.jpg", jpeg, 300, 201, Film::Guest1, 0) && opened == 3);
    guestExpect(base / "photo.jpg", Film::Guest1, jpeg);
    CHECK(wait() && developed(base / "photo.jpg", none, 300, 201, Film::Guest2, .5) && fs::remove(ordered) && opened == 4);
    guestExpect(base / "photo.jpg", Film::Guest1, jpeg);  // taken while it is being opened
    CHECK(developed(base / "photo.jpg", jpeg, 300, 201, Film::Guest1, .5) && opened == 5);
    fs::remove(waits), fs::remove(ordered);
    guestExpect(base / "photo.jpg", Film::Guest1, jpeg);
    CHECK(wait() && developed(base / "photo.jpg", none, 300, 201, Film::Guest1, -2) && fs::remove(ordered) && opened == 6);  // it failed, but the light is there
    for (int i = 0; i < 20; ++i) guestExpect(i % 2 ? photo : base / "photo.jpg", Film::Guest1, jpeg);
    CHECK(develop(Film::Guest1, 0));
    guestExpect(photo, Film::Guest1, none), guestForget(), guestForget();
    fs::remove(ordered);
    CHECK(develop(Film::Guest1, 0) && !fs::exists(ordered));
    guestExpect(photo, Film::Guest1, none);  // and it can begin anew
    CHECK(developed(photo, none, 30, 20, Film::Guest1, 0));
    guestForget();
    CHECK(waitpid(-1, nullptr, WNOHANG) == -1);     // nobody is left behind
    fs::remove_all(base);
    std::puts("guests ok");
}
