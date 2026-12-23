// App-side timings (docs/performance.md): the real Viewer and Films panel, without a window.
//   QT_QPA_PLATFORM=offscreen appbench PHOTO     a photo of at most 24 MP
//   QT_QPA_PLATFORM=offscreen appbench           starting the app
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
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

static int launch() {
    QElapsedTimer t;
    t.start();
    const auto lap = [&](const char* what) {
        std::printf("  %-44s %8.1f ms\n", what, double(t.nsecsElapsed()) / 1e6);
        t.start();
    };
    std::puts("Starting the app");
    QQuickStyle::setStyle("Basic");
    QQmlApplicationEngine engine;
    setupEngine(engine);
    lap("models and settings");
    engine.loadFromModule("Lumen", "Main");
    lap("interface");
    if (engine.rootObjects().isEmpty()) return 1;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    bool shown = false;
    QObject::connect(window, &QQuickWindow::frameSwapped, window, [&] { shown = true; });
    until([&] { return shown; });
    lap("first frame");
    auto* viewer = engine.rootContext()->contextProperty("viewer").value<Viewer*>();
    until([&] { return !viewer->busy(); });
    lap("picture");
    // What a slider step costs the interface before anything renders.
    auto* grade = engine.rootContext()->contextProperty("grade").value<GradeModel*>();
    std::vector<double> step;
    for (int i = 0; i < 40; ++i) {
        t.start();
        grade->adjust("Exposure", 5 + i % 9, true);
        step.push_back(double(t.nsecsElapsed()) / 1e6);
        until([&] { return !viewer->busy(); });
    }
    report("interface work per slider step", step);
    auto* tabs = window->findChild<QObject*>("workspaces");
    for (int k : {2, 3, 4, 0, 5, 1}) {
        t.start();
        tabs->setProperty("currentIndex", k);
        QCoreApplication::processEvents();
        lap(("first visit of workspace " + std::to_string(k)).c_str());
    }
    return 0;
}

int main(int argc, char** argv) {
    setupRendering();
    QGuiApplication app(argc, argv);
    app.setOrganizationName("Lumen Bench");
    if (argc < 2) return launch();
    const Rgb8 full = decodeStill8(argv[1]);
    const Rgb8 px = proxy(full, 1300, 950);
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
    films.setImage(toQImage(Rgb8(px)));
    std::vector<double> t;
    films.setActive(true);
    for (int i = 0; i < 4; ++i) {
        t.push_back(until([&] { return !films.rendering(); }) - 100);  // its debounce
        grade.adjust("Exposure", 5 + i);
    }
    films.setActive(false);
    until([&] { return !films.rendering(); });
    report("Films panel, all thumbnails after an edit", t);
    return 0;
}
