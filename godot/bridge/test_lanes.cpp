// What the bridge has of its own that needs no Godot: the queue, and the stain on developing film. By hand under the sanitizers, from the repository:
//   g++ -std=c++20 -g -O1 -fsanitize=thread godot/bridge/test_lanes.cpp -o /tmp/lanes && /tmp/lanes      (or =address,undefined)
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>
#include "lanes.h"
#include "soak.h"
using namespace std::chrono_literals;
using bridge::Lanes;
using Stop = std::atomic<bool>;

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

// Delivers until `done` or five seconds have passed.
template <class F>
static bool until(Lanes& l, F done) {
    for (const auto end = std::chrono::steady_clock::now() + 5s; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(200us)) {
        l.deliver();
        if (done()) return true;
    }
    return false;
}

int main() {
    const auto main = std::this_thread::get_id();
    std::vector<int> seen;
    const auto say = [&](int i) -> Lanes::Answer { return [&, i] { CHECK(std::this_thread::get_id() == main); seen.push_back(i); }; };
    const auto quick = [&](int i) { return [&, i](const Stop&) { return say(i); }; };
    struct Gate {  // holds a task until it is opened
        std::atomic<bool> in{false}, open{false};
        void pass() { in = true; while (!open) std::this_thread::sleep_for(100us); }
        void reached() { while (!in) std::this_thread::sleep_for(100us); }
    };
    const auto held = [&](Gate& g, int i) { return [&, i](const Stop&) { return g.pass(), say(i); }; };
    const auto stopped = [&](Gate& g, int i) { return [&, i](const Stop& stop) { g.in = true; while (!stop) std::this_thread::sleep_for(100us); return say(i); }; };
    using Seen = std::vector<int>;

    {  // Jobs: all of them, in order, one lane beside another; `ahead` passes those that wait.
        std::atomic<int> ready{0};
        Lanes l(2, [&] { ++ready; });
        Gate g;
        l.add(0, held(g, 0));
        g.reached();
        for (int i = 1; i < 5; ++i) l.add(0, quick(i));
        l.add(0, quick(10), true), l.add(0, quick(11), true);
        l.add(1, quick(20));
        CHECK(until(l, [&] { return seen == Seen{20}; }));  // while lane 0 is busy
        g.open = true;
        CHECK(until(l, [&] { return seen.size() == 8; }) && ready == 2);
        CHECK((seen == Seen{20, 0, 10, 11, 1, 2, 3, 4}));
    }
    seen.clear();
    {  // A burst about one thing: the one that runs and the last. About another thing: only that.
        Lanes l(2);
        Gate g, last;
        l.ask(0, "main", "a", held(g, 0));
        g.reached();
        for (int i = 1; i < 199; ++i) l.ask(0, "main", "a", quick(i));
        l.ask(0, "other", "a", quick(1000));
        l.ask(0, "main", "a", held(last, 199));  // takes the place of the others, before "other"
        g.open = true;
        CHECK(until(l, [&] { return !seen.empty(); }) && seen == Seen{0});
        last.open = true;
        CHECK(until(l, [&] { return seen.size() == 3; }) && (seen == Seen{0, 199, 1000}));

        seen.clear();
        for (int i = 0; i < 3; ++i) {  // three answers before the frame that shows them: the newest will do
            l.ask(0, "main", "a", quick(i));
            std::this_thread::sleep_for(20ms);
        }
        l.deliver();
        CHECK(seen == Seen{2});

        seen.clear();
        Gate h;
        l.ask(0, "main", "a", held(h, 0));
        h.reached();
        l.ask(0, "main", "a", quick(1));
        l.ask(1, "main", "b", quick(2));  // on another lane: its answer is here before the old one
        CHECK(until(l, [&] { return !seen.empty(); }));
        l.ask(1, "main", "c", quick(3));
        std::this_thread::sleep_for(20ms);
        h.open = true;
        std::this_thread::sleep_for(20ms);  // the late answer must not cost the new one
        CHECK(until(l, [&] { return seen.size() == 2; }));
        std::this_thread::sleep_for(20ms);
        l.deliver();
        CHECK((seen == Seen{2, 3}));
    }
    seen.clear();
    {  // Close-ups are about nothing twice: each stops the one before. forget() stops, and drops what has arrived.
        Lanes l(1);
        Gate g[3];
        l.ask(0, "eye", "", stopped(g[0], 0));
        g[0].reached();
        l.ask(0, "eye", "", stopped(g[1], 1));
        g[1].reached();
        l.forget("eye");
        l.ask(0, "eye", "", quick(2));
        CHECK(until(l, [&] { return !seen.empty(); }) && seen == Seen{2});
        l.ask(0, "eye", "", held(g[2], 3));
        g[2].reached(), g[2].open = true;
        std::this_thread::sleep_for(20ms);
        l.forget("eye");
        l.add(0, quick(4));
        CHECK(until(l, [&] { return seen.size() == 2; }) && (seen == Seen{2, 4}));
    }
    seen.clear();
    {  // Answers that ask, forget and close.
        Lanes l(1);
        l.add(0, [&](const Stop&) -> Lanes::Answer { return [&] { l.forget("x"), l.ask(0, "y", "2", quick(2)); }; });
        l.ask(0, "x", "1", quick(0));
        l.ask(0, "y", "1", quick(1));
        std::this_thread::sleep_for(20ms);  // all three arrive in one frame
        CHECK(until(l, [&] { return !seen.empty(); }) && seen == Seen{2});
        l.add(0, [&](const Stop&) -> Lanes::Answer { return [&] { l.close(); }; });
        l.add(0, quick(5));
        std::this_thread::sleep_for(20ms);
        l.deliver(), l.deliver();
        CHECK(seen == Seen{2});
    }
    {  // Closed in the middle: what runs is told, the rest never happens.
        Gate g;
        std::atomic<int> ran{0};
        Lanes l(1);
        l.ask(0, "eye", "", stopped(g, 0));
        for (int i = 0; i < 50; ++i) l.add(0, [&](const Stop&) { return ++ran, Lanes::Answer(); });
        g.reached();
        l.close();
        CHECK(ran == 0);
    }
    {  // Everything at once for a while. On every channel the numbers only climb, and the last question is answered.
        struct Channel { std::string name; int asked = 0, shown = 0; };
        std::vector<Channel> channels;
        for (int i = 0; i < 6; ++i) channels.push_back({"channel " + std::to_string(i)});
        std::minstd_rand random(1);
        int jobs = 0, done = 0, number = 0;
        Lanes l(4);
        for (int i = 0; i < 20000; ++i) {
            const unsigned r = random();
            Channel& c = channels[r % channels.size()];
            if (r / 8 % 50 == 0) {
                ++jobs;
                l.add(3, [&, n = jobs](const Stop&) -> Lanes::Answer { return [&, n] { CHECK(n == ++done); }; });
            } else if (r / 8 % 50 == 1) {
                l.forget(c.name), c.asked = 0;
            } else {
                const int lane = r / 1024 % 3, n = c.asked = ++number;
                const std::string about = lane == 2 ? "" : std::to_string(lane) + char('a' + r / 4096 % 2);
                l.ask(lane, c.name, about, [&, n, wait = r / 65536 % 30](const Stop& stop) -> Lanes::Answer {
                    for (unsigned k = 0; k < wait && !stop; ++k) std::this_thread::sleep_for(5us);
                    return [&, n] {
                        CHECK(n > c.shown && n <= c.asked);
                        c.shown = n;
                    };
                });
            }
            if (r / 8 % 7 == 0) l.deliver();
        }
        CHECK(until(l, [&] { return done == jobs && std::all_of(channels.begin(), channels.end(), [](const Channel& c) { return !c.asked || c.shown == c.asked; }); }));
        std::printf("%d questions and %d jobs\n", number, jobs);
    }
    std::puts("lanes ok");

    for (const auto [w, h] : {std::pair{1200, 800}, {601, 1200}, {1200, 37}, {5, 3}}) {
        bridge::Soak s;
        CHECK(!s.step(1));
        s.start(w, h);
        CHECK(s.step(0) && std::max(s.width, s.height) == 128 && std::all_of(s.cells.begin(), s.cells.end(), [](int c) { return c == 0; }));
        // Tiles in any order, with edges anywhere: only cells that are all developed show, and none beside one that isn't
        // developed at all. Nothing fades, and in the end all is done.
        const int xs[] = {0, w / 5, w / 3, w * 4 / 5, w}, ys[] = {0, h / 4, h * 5 / 7, h};
        std::vector<int> order(12);
        std::iota(order.begin(), order.end(), 0);
        std::shuffle(order.begin(), order.end(), std::mt19937(unsigned(w)));
        std::vector<double> share(s.cells.size());
        const auto common = [](double a, double b, double c, double d) { return std::max(0., std::min(b, d) - std::max(a, c)); };
        for (const int t : order) {
            const int x0 = xs[t % 4], x1 = xs[t % 4 + 1], y0 = ys[t / 4], y1 = ys[t / 4 + 1];
            s.add(x0, y0, x1 - x0, y1 - y0);
            for (int j = 0; j < s.height; ++j)
                for (int i = 0; i < s.width; ++i)
                    share[size_t(j) * s.width + i] += common(i, i + 1, double(x0) * s.width / w, double(x1) * s.width / w) * common(j, j + 1, double(y0) * s.height / h, double(y1) * s.height / h);
            const auto before = s.cells;
            CHECK(s.step(.2));
            for (int j = 0; j < s.height; ++j)
                for (int i = 0; i < s.width; ++i) {
                    const size_t p = size_t(j) * s.width + i;
                    CHECK(s.cells[p] >= before[p] && (share[p] > .999 || !s.cells[p]));
                    for (int b = std::max(j - 1, 0); b <= std::min(j + 1, s.height - 1); ++b)
                        for (int a = std::max(i - 1, 0); a <= std::min(i + 1, s.width - 1); ++a) CHECK(share[size_t(b) * s.width + a] > 0 || !s.cells[p]);
                }
        }
        CHECK(s.step(9) && !s.step(9) && std::all_of(s.cells.begin(), s.cells.end(), [](int c) { return c == 255; }));
    }
    for (const uint32_t film : {1u, 2u, 3u, 77u}) {  // rows from the bottom up, as other programs develop: the stain doesn't end in a line
        bridge::Soak s;
        s.start(1200, 800, film);
        for (int y = 790; y >= 400; y -= 10) s.add(0, y, 1200, 10), s.step(.02);
        std::vector<int> ends(size_t(s.height));  // in how many columns it can be seen up to each line
        for (int i = 0; i < s.width; ++i) {
            int j = 0;
            while (j < s.height && s.cells[size_t(j) * s.width + i] < 40) ++j;
            CHECK(j > s.height / 2 && j < s.height);
            ++ends[size_t(j)];
        }
        CHECK(*std::max_element(ends.begin(), ends.end()) < s.width / 3 && std::count_if(ends.begin(), ends.end(), [](int n) { return n > 0; }) >= 6);
    }
    std::puts("soak ok");
}
