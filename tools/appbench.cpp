// App-side timings (docs/performance.md): the real Viewer and Films panel, without a window.
//   QT_QPA_PLATFORM=offscreen appbench PHOTO     a photo of at most 24 MP
#include <QElapsedTimer>
#include <QGuiApplication>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <vector>
#include "app.h"
#include "grade.h"
#include "media.h"
#include "viewer.h"
#include "workspaces.h"

static double until(const std::function<bool()>& done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 60000) QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
    return double(t.nsecsElapsed()) / 1e6;
}
static void report(const char* what, std::vector<double> t) {
    std::sort(t.begin(), t.end());
    std::printf("  %-44s p50 %8.1f ms  max %8.1f ms\n", what, t[t.size() / 2], t.back());
    std::fflush(stdout);
}

int main(int argc, char** argv) {
    setupRendering();
    QGuiApplication app(argc, argv);
    app.setOrganizationName("Lumen Bench");
    if (argc < 2) return 2;
    const Image full = decodeStill(argv[1]);
    const Image px = proxy(full, 1300, 950);
    GradeModel grade;
    grade.load(demoGrade(), {});
    const auto idle = [](Viewer& v) { return [&v] { return !v.busy(); }; };
    Viewer v;
    v.setViewport({1300, 950});
    v.setSource(px, grade.graded(), 0, std::max(full.width, full.height), full);
    std::printf("%s, %dx%d\n", "Viewer", full.width, full.height);
    until(idle(v));
    const auto slide = [&](const char* what, const char* key, int n) {
        std::vector<double> t;
        for (int i = 0; i < n; ++i) {
            v.setGrade(grade.graded().with(key, 5 + i));
            t.push_back(until(idle(v)));
        }
        report(what, t);
    };
    slide("slider, photo fitted", "Exposure", 24);
    v.actualSize();
    until(idle(v));
    slide("slider, zoomed to 100 %", "Exposure", 6);

    FilmModel films;
    films.setEdit(&grade);
    films.setImage(toQImage(px));
    std::vector<double> t;
    films.setActive(true);
    for (int i = 0; i < 4; ++i) {
        t.push_back(until([&] { return !films.rendering(); }) - 300);  // its debounce
        grade.adjust("Exposure", 5 + i);
    }
    films.setActive(false);
    until([&] { return !films.rendering(); });
    report("Films panel, all thumbnails after an edit", t);
    return 0;
}
