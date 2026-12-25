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
static int guestProgram(int n, char** a) {
    const std::string what = a[1];
    if (what == "films") return std::puts("One\tthe first\nTwo\tBlack and white, the second"), 0;
    if (what == "small") return 3;
    if (what == "proof") {
        if (std::string(a[4]).ends_with(":0.3")) std::signal(SIGTERM, SIG_IGN), sleep(60);  // it hangs, and won't be told
        if (std::string(a[4]).ends_with(":0.7") && refused("proof")) return 1;
        std::ofstream out(a[3], std::ios::binary);
        std::puts("size 60 40");
        for (int i = 4; i < n; ++i) put(out, 60, 40, std::atoi(a[i]));
        return 0;
    }
    // develop FILM STOPS SEED PHOTO OUT
    std::ifstream in(a[5], std::ios::binary);
    std::string word;
    int w = 0, h = 0;
    if (!(in >> word >> w >> h) || word != "LIGHT1") return 3;
    if (std::atof(a[3]) == 2) return std::fputs("a note\nout of film\n", stderr), 1;
    std::printf("size %d %d\n", w, h);
    std::fflush(stdout);
    if (std::atof(a[3]) == -1 && refused("film")) return 74;
    if (std::atof(a[3]) == 1) sleep(60);  // to be stopped
    {
        std::ofstream out(a[6], std::ios::binary);
        put(out, w, h, std::atoi(a[2]));
    }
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
    CHECK(all.size() == size_t(filmCount) && !all[0].offered && !all[1].offered && all[2].offered && all[3].offered && !all[4].offered);
    CHECK(std::string(all[3].name) == "Two" && std::string(all[3].line) == "Black and white, the second" && all[3].grey && !all[2].grey && std::string(all[0].name) == "Helium");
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
    fs::remove_all(base);
    std::puts("guests ok");
}
