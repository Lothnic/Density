// The whole way: hang, choose, develop, stop, print, reprint, look closer, save, take down. Small pictures on Super 8.
#include "check.h"
#include <algorithm>
#include <fstream>
#include "darkroom.h"
#include "film.h"  // deviceName
#include "negativefile.h"
#include "pace.h"
#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif
namespace fs = std::filesystem;
using namespace latent;
using namespace std::chrono_literals;

static bool refuses(const std::function<void()>& f) {
    try { f(); } catch (const std::exception& e) { std::printf("  refused: %s\n", e.what()); return true; }
    return false;
}

// The time left goes by the last tiles: not by the photo loading, nor the small tiles while the card wakes up.
static void timeLeft() {
    std::vector<Paced> tiles;
    CHECK(secondsLeft(tiles) == -1);
    double done = 0, spent = 0;
    const auto tile = [&](double seconds, double share) { tiles.push_back({seconds, done += share}); };
    tile(2.5, .001);
    for (int i = 0; i < 10; ++i) tile(.05, .0002);
    CHECK(secondsLeft(tiles) == -1);
    while (done < .999) {
        tile(.1, .004), spent += .1;
        const double left = secondsLeft(tiles), right = (1 - done) * 25;
        CHECK((left == -1) == (spent < .45) && (spent < 3.05 || std::fabs(left - right) < 1e-6) && left < 2 * right + 1e-6);
    }
    CHECK(spent > 20);
}

int main() {
    timeLeft();
    bool gpu = true;
    try { deviceName(true); } catch (const std::exception&) { gpu = false; }
    const fs::path base = fs::temp_directory_path() / ("latent-darkroom-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(base);
    Rgb8 picture(240, 160);
    for (int y = 0; y < 160; ++y)
        for (int x = 0; x < 240; ++x) {
            uint8_t* p = &picture.data[(size_t(y) * 240 + x) * 3];
            p[0] = uint8_t(x), p[1] = uint8_t(y + 60), p[2] = uint8_t(200 - x / 2);
        }
    const fs::path file = base / fs::path(u8"सड़क.jpg");
    writeJpeg(file, picture, 95);
    std::ofstream(base / "not.jpg") << "hello";

    std::atomic<int> calls{0};
    // While `held` is set the film waits after every tile until `go` is given, so that it can't be done before the
    // test has looked, however busy the computer is.
    std::atomic<bool> held{false}, go{false};
    const auto news = [&] {
        ++calls;
        while (held && !go.exchange(false)) std::this_thread::sleep_for(1ms);
    };
    Id negative = 0, first = 0, old = 0;
    {
        Darkroom d(base / "room", news, !gpu);
        writeJpeg(base / "tiny.jpg", Rgb8(199, 120));
        CHECK(!d.hang(base / "tiny.jpg").clip);
        CHECK(!d.hang(base / "not.jpg").clip && !d.hang(base / "none.jpg").trouble.empty());
        Recipe r;
        r.format = Format::Super8;
        const auto hung = d.hang(file, r);
        CHECK(hung.clip && hung.clip->day == today() && hung.clip->stage == latent::Stage::Waiting);
        first = hung.clip->id, negative = hung.clip->negative;
        CHECK(d.room().negative(negative)->shot.recipe == r);
        CHECK(d.proof(negative, r).data != d.proof(negative, {Film::Gold, 1, Format::Super8, 0}).data);
        CHECK(refuses([&] { d.preview(negative, {}); }) && refuses([&] { d.print(first, {}); }));

        const auto finish = [&] {
            for (int i = 0; i < 6000 && !d.work().empty(); ++i) std::this_thread::sleep_for(10ms);
            CHECK(d.work().empty());
        };
        // The crystals are in the film before it is developed, and so is what the light did to them.
        const auto crystals = [&] { return d.grains(negative, .5, .5, 300, 200, .1); };  // 12 x 8 pixels at the middle
        const std::vector<Grain> blank = crystals();
        CHECK(blank.size() > 1000);
        CHECK(std::any_of(blank.begin(), blank.end(), [](const Grain& g) { return g.latent; }));
        CHECK(std::none_of(blank.begin(), blank.end(), [](const Grain& g) { return g.reached || g.developed; }));
        CHECK(refuses([&] { d.closer(negative, .5, .5, 1, 10, 10); }));

        // Stopping leaves blank film, and it can be developed after all.
        held = true;
        d.develop(negative);
        Emerging seen;
        const auto look = [&] {  // at the next tile; says how many pixels are developed
            for (int i = 0; i < 20000 && !d.emerging(seen); ++i) go = true, std::this_thread::sleep_for(1ms);
            size_t opaque = 0;
            for (size_t i = 3; i < seen.rgba.size(); i += 4) opaque += seen.rgba[i] == 255;
            CHECK(opaque > 0 && !seen.fresh.empty());
            return opaque;
        };
        const size_t opaque = look();
        CHECK(seen.width == 240 && seen.negative == negative && seen.pitch > 0 && !seen.loupe.data.empty());
        CHECK(opaque < seen.rgba.size() / 4 && d.work().size() == 1 && !d.work()[0].finishing);
        // A loupe on film that is still in the bath shows what is developed; elsewhere it is clear.
        const View early = d.closer(negative, .5, .5, 2, 100, 80);
        size_t there = 0;
        for (int p = 0; p < 8000; ++p) there += early.rgba[size_t(p) * 4 + 3] != 0;
        CHECK(early.width == 100 && there > 0);  // it began in the middle
        CHECK(refuses([&] { d.choose(negative, r); }));
        // Those on developed film say so: no less than was on screen before, no more than after.
        for (int i = 0; i < 3; ++i) {
            look();
            const Emerging before = seen;
            const std::vector<Grain> now = crystals();
            d.emerging(seen);
            CHECK(now.size() == blank.size());
            for (size_t k = 0; k < now.size(); ++k) {
                const size_t at = (size_t(80 + (now[k].y - 100) / (5800. / 240)) * 240 + size_t(120 + (now[k].x - 150) / (5800. / 240))) * 4 + 3;
                CHECK(now[k].x == blank[k].x && now[k].latent == blank[k].latent && now[k].reached >= (before.rgba[at] == 255) && now[k].reached <= (seen.rgba[at] == 255));
            }
        }
        d.stop(negative);
        CHECK(refuses([&] { d.closer(999, .5, .5, 1, 10, 10); }) && refuses([&] { d.grains(999, .5, .5, 10, 10, 1); }));
        d.develop(negative);  // right behind the one that is stopping
        // Everything on it is new, also to someone who has seen more of the last time.
        std::vector<bool> fresh(seen.rgba.size() / 4);
        look();
        for (const auto& t : seen.fresh)
            for (int y = t.y; y < t.y + t.height; ++y)
                for (int x = t.x; x < t.x + t.width; ++x) fresh[size_t(y) * 240 + x] = true;
        for (size_t p = 0; p < fresh.size(); ++p) CHECK(fresh[p] == (seen.rgba[p * 4 + 3] == 255));
        d.develop(negative);  // twice is once
        CHECK(d.work().size() == 1);
        held = false;
        const Clip second = d.hangBeside(first, {Film::Gold, 1, Format::Super8, 2});
        d.develop(second.negative);
        d.busy(.05);
        finish();
        const auto ends = d.ended();
        CHECK(ends.size() == 3 && ends[0].how == Ended::Stopped && ends[1].how == Ended::Ready && ends[2].how == Ended::Ready && calls > 2);
        CHECK(ends[1].negative == negative && ends[2].negative == second.negative && d.ended().empty());
        const auto n = *d.room().negative(negative);
        CHECK(n.stage == latent::Stage::Ready && n.width == 240 && n.crystals > 1000000 && n.developed < n.crystals);
        CHECK(fs::exists(n.look) && fs::exists(n.file));
        CHECK(refuses([&] { d.choose(negative, {}); }) && refuses([&] { d.develop(negative); }));

        const std::vector<Grain> made = crystals();
        CHECK(made.size() == blank.size() && std::all_of(made.begin(), made.end(), [](const Grain& g) { return g.reached; }));
        const auto dyed = std::count_if(made.begin(), made.end(), [](const Grain& g) { return g.developed; });
        const auto exposed = std::count_if(made.begin(), made.end(), [](const Grain& g) { return g.latent; });
        std::printf("  %zu crystals looked at, %td with a latent image, %td developed\n", made.size(), exposed, dyed);
        CHECK(dyed > exposed / 2 && dyed < 1.2 * double(exposed));

        // Printing: the first on its own clip, the next at the end of today's line, from the same grain.
        const Rgb8 straight = d.preview(negative, {});
        CHECK(straight.width == 240);
        const Rgb8 fits = d.preview(negative, {}, 100);
        CHECK(fits.width == 100 && fits.height == 67);
        const Clip one = d.print(first, {});
        CHECK(one.id == first && one.print && one.width == 240);
        const Adjust dark{-.5, .2, .1, {.25, .25, .5, .5}};
        const Clip two = d.print(first, dark);
        CHECK(two.id != first && two.negative == negative && two.width == 120 && two.height == 80);
        CHECK(d.room().print(one.print)->adjust == Adjust{} && d.room().print(two.print)->adjust == dark);
        CHECK(d.room().clipsOfNegative(negative).size() == 2);

        // The very crystals of the negative, at its own pixels.
        const double pitch = 5800. / 240;
        CHECK(std::fabs(d.pixel(negative) - pitch) < 1e-9);
        const Rgb8 table = d.negativeLook(negative, 240);
        const Adjust soft{.2, -.3, .1, {}};
        const Rgb8 printed = d.preview(negative, soft, 240);
        const View spot = d.closer(negative, .5, .5, pitch, 60, 40), paper = d.closer(negative, .5, .5, pitch, 60, 40, &soft);
        int worst = 0, printWorst = 0, twos = 0;
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 60; ++x)
                for (int c = 0; c < 3; ++c) {
                    const size_t at = (size_t(60 + y) * 240 + 90 + x) * 3 + c, p = (size_t(y) * 60 + x) * 4 + c;
                    const int off = std::abs(paper.rgba[p] - printed.data[at]);
                    worst = std::max(worst, std::abs(spot.rgba[p] - table.data[at])), printWorst = std::max(printWorst, off), twos += off == 2;
                }
        std::printf("  closer against the negative: %d of 255, the print: %d\n", worst, printWorst);
        // The file keeps density in steps of 1/256; paper's contrast makes that 2 of 255 for one value in 40 000.
        CHECK(worst <= 1 && printWorst <= 2 && twos <= 3);
        // On the way in the print keeps its brightness: 8 x 6 of its pixels, at 24 points each.
        const View near = d.closer(negative, .5, .5, pitch / 24, 192, 144, &soft);
        double off = 0;
        for (int c = 0; c < 3; ++c) {
            double a = 0, b = 0;
            for (int p = 0; p < 192 * 144; ++p) a += decode(near.rgba[size_t(p) * 4 + c] / 255.f) / (192 * 144);
            for (int y = 77; y < 83; ++y)
                for (int x = 116; x < 124; ++x) b += decode(printed.data[(size_t(y) * 240 + x) * 3 + c] / 255.f) / 48;
            off = std::max(off, 255. * std::fabs(encode(float(a)) - encode(float(b))));
        }
        std::printf("  the print's brightness, close: %.2f of 255 off\n", off);
        CHECK(off < 1.5);
        const View corner = d.closer(negative, 0, 0, 1, 40, 40);
        CHECK(corner.rgba[3] == 0 && corner.rgba[(39 * 40 + 39) * 4 + 3] == 255);
        const std::atomic<bool> enough{true};
        CHECK(d.closer(negative, .5, .5, 1, 400, 300, nullptr, &enough).rgba.empty() && d.grains(negative, .5, .5, 20, 20, 1, &enough).empty());

        d.save(two.print, SaveAs::Jpeg, base / "out.jpg");
        d.save(two.print, SaveAs::Tiff, base / "out.tif");
        CHECK(openPhoto(base / "out.jpg").fullWidth == 120 && openPhoto(base / "out.tif").fullHeight == 80);
        CHECK(refuses([&] { d.save(two.print, SaveAs::Jpeg, base / "out.jpg"); }));
        d.save(one.print, SaveAs::Jpeg, base / "out.jpg", true);
        CHECK(openPhoto(base / "out.jpg").fullWidth == 240);

        d.takeDown(first);
        CHECK(d.preview(negative, {}).data == straight.data);  // the other print still has its negative
        d.putBack(first);
        // Taking blank film down while it waits takes it out of the queue.
        const Clip third = d.hangBeside(first, r);
        d.develop(third.negative);
        d.takeDown(third.id);
        finish();
        CHECK(refuses([&] { d.develop(third.negative); }));
        d.putBack(third.id);
        d.ended();
        CHECK(d.room().negative(third.negative)->stage == latent::Stage::Waiting);
        // A photo that went missing is a sentence, not a crash.
        const Clip fourth = *d.hang(file, r).clip;
        fs::remove(d.room().photo(fourth.photo)->file);
        d.develop(fourth.negative);
        finish();
        auto t = d.ended();
        std::erase_if(t, [](const Ended& e) { return e.how == Ended::Stopped; });  // the third may leave the bath late
        CHECK(t.size() == 1 && t[0].negative == fourth.negative && t[0].how == Ended::Failed);
        std::printf("  trouble: %s\n", t[0].text.c_str());
#ifndef _WIN32
        {  // A disk that takes no more: a sentence without our own file names, nothing left behind, and all is well after.
            const auto files = [&] { return std::distance(fs::recursive_directory_iterator(base / "room"), fs::recursive_directory_iterator()); };
            const Id blank = d.hangBeside(first, r).negative;
            const auto before = files();
            rlimit old{};
            getrlimit(RLIMIT_FSIZE, &old);
            const auto handler = std::signal(SIGXFSZ, SIG_IGN);
            const rlimit tight{3000, old.rlim_max};
            setrlimit(RLIMIT_FSIZE, &tight);
            std::string said = d.hang(base / "out.jpg", r).trouble + "|";
            try { d.print(first, {}); } catch (const std::exception& e) { said += e.what(); }
            d.develop(blank);
            finish();
            setrlimit(RLIMIT_FSIZE, &old);
            std::signal(SIGXFSZ, handler);
            const auto e = d.ended();
            CHECK(e.size() == 1 && e[0].how == Ended::Failed);
            said += "|" + e[0].text;
            std::printf("  %s\n", said.c_str());
            for (const char* ours : {"printing-", ".part", ".negative", "small", "look", "||"}) CHECK(said.find(ours) == std::string::npos);
            CHECK(said.back() != '|' && files() == before);
            d.print(first, {});
        }
#endif
#ifdef WITH_VULKAN
        if (gpu) {  // A card that doesn't come back is not like other trouble; the film stays blank and waits.
            const Id blank = d.hangBeside(first, r).negative;
            loseDevice(5);
            d.develop(blank);
            finish();
            const auto lost = d.ended();
            CHECK(lost.size() == 1 && lost[0].how == Ended::Lost && lost[0].text == "The graphics card stopped answering. Density has to start again to go on.");
            d.develop(blank);
            finish();
            CHECK(d.ended().at(0).how == Ended::Ready);
        }
#endif
        // Stopped, changed and asked for again around the moment it is done: what the room says is what the file holds,
        // and film that made it is not developed again. The moment lies between a negative's last file and its place in
        // the room; how long it lasts is the disk's business, so it is measured first.
        if (gpu) {
            using Clock = std::chrono::steady_clock;
            const auto lastFile = [&](Id id) {
                const fs::path look = d.room().lookPath(id);
                for (auto w = d.work(); !w.empty() && !w[0].finishing; w = d.work()) std::this_thread::sleep_for(50us);
                while (!d.work().empty() && !fs::exists(look)) {}
                return Clock::now();
            };
            std::vector<Clock::duration> gaps;
            for (int k = 0; k < 5; ++k) {
                const Id id = d.hangBeside(first, r).negative;
                d.develop(id);
                const auto start = lastFile(id);
                while (d.room().negative(id)->stage != latent::Stage::Ready) std::this_thread::sleep_for(50us);  // let it have the room
                gaps.push_back(Clock::now() - start);
                finish();
            }
            std::sort(gaps.begin(), gaps.end());
            Recipe silver = r;
            silver.film = Film::Silver;
            int made = 0;
            for (int k = 0; k < 40; ++k) {
                const Id id = d.hangBeside(first, r).negative;
                const fs::path file = d.room().negativePath(id);
                d.develop(id);
                const auto until = lastFile(id) + gaps[2] * (k / 2) / 16;  // to 1.2 times the usual
                while (Clock::now() < until) {}
                d.stop(id);
                if (k % 2) try { d.choose(id, silver); } catch (const std::runtime_error&) {}
                const bool ready = d.room().negative(id)->stage == latent::Stage::Ready;
                const auto written = ready ? fs::last_write_time(file) : fs::file_time_type{};
                try { d.develop(id); } catch (const std::runtime_error&) {}
                finish();
                made += ready;
                const NegativeRecord n = *d.room().negative(id);
                CHECK(n.stage == latent::Stage::Ready && readInfo(n.file).shot.recipe == n.shot.recipe);
                CHECK(!ready || fs::last_write_time(file) == written);
            }
            for (const Ended& e : d.ended()) CHECK(e.how != Ended::Failed);
            std::printf("  stopped within %.1f ms of its end: %d of 40 were already negatives\n", std::chrono::duration<double, std::milli>(gaps[2]).count() * 1.2, made);
        }
        d.develop(third.negative);  // closing with film in the bath
        old = third.negative;
    }
    {  // A negative of another emulsion: this one would show other crystals.
        Room room(base / "room");
        fs::copy_file(room.negativePath(negative), room.negativePath(old));
        fs::copy_file(room.lookPath(negative), room.lookPath(old));
        room.finishNegative(old, 240, 160, emulsionVersion + 1, 1, 1);
    }
    {
        Darkroom d(base / "room", {}, !gpu);
        CHECK(refuses([&] { d.closer(old, .5, .5, 1, 10, 10); }) && refuses([&] { d.grains(old, .5, .5, 10, 10, 1); }));
        CHECK(d.work().empty() && d.room().clip(first)->print && d.room().negative(negative)->stage == latent::Stage::Ready);
    }
    fs::remove_all(base);
    std::puts("darkroom ok");
}
