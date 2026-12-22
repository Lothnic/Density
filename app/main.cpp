// Lumen Desk 2.0 QML app.
#include <QGuiApplication>
#include <cstdio>
#include <cstring>
#include <QElapsedTimer>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include "workspaces.h"
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include "app.h"
#include "desk.h"
#include "image.h"

int main(int argc, char** argv) {
    // Qt chooses its scene graph before the first window exists.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--safe-mode") == 0) {
            qputenv("LUMEN_BACKEND", "cpu");
            qputenv("QT_QUICK_BACKEND", "software");
            qputenv("QSG_RENDER_LOOP", "basic");
        }
    }
    setupRendering();
    QGuiApplication app(argc, argv);
    app.setApplicationName("Lumen Desk");
    app.setApplicationVersion(LUMEN_VERSION);
    if (app.arguments().contains("--version")) {  // after QGuiApplication: also checks the platform plugin loads
        std::printf("Lumen Desk %s\n", LUMEN_VERSION);
        return 0;
    }
    QQuickStyle::setStyle("Basic");
    QQmlApplicationEngine engine;
    Desk* desk = setupEngine(engine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Lumen", "Main");
    // main.py: --demo opens the test chart; otherwise offer recovery first, then open the argument.
    QStringList args = app.arguments().mid(1);
    args.removeAll("--safe-mode");
    // The release smoke test must prove event delivery after the first frame.
    // Merely staying alive cannot distinguish a usable window from a hung process.
    QTimer pulse;
    QElapsedTimer elapsed;
    int beats = 0;
    qint64 last = 0, longest = 0;
    if (args == QStringList{"--check-startup"}) {
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
        auto* viewer = engine.rootContext()->contextProperty("viewer").value<Viewer*>();
        auto* recipes = window ? window->findChild<RecipeModel*>() : nullptr;
        if (!viewer || !recipes) return 2;
        elapsed.start();
        QObject::connect(&pulse, &QTimer::timeout, &app, [&, window, viewer, recipes] {
            const auto now = elapsed.elapsed();
            longest = std::max(longest, now - last);
            last = now;
            ++beats;
            if (now >= 30000 || longest > 4000 || !viewer->error().isEmpty()) {
                std::fprintf(stderr, "Startup stalled or failed. Longest pause %lld ms. %s\n",
                             static_cast<long long>(longest), qPrintable(viewer->error()));
                app.exit(3);
                return;
            }
            if (now < 6000 || !window->isExposed() || viewer->busy() || recipes->rendering() ||
                viewer->image(false).isNull()) return;
            std::printf("Startup responsive. %d callbacks, longest pause %lld ms, %d looks, %s\n",
                        beats, static_cast<long long>(longest), recipes->rowCount(), qPrintable(desk->renderer()));
            app.quit();
        });
        pulse.start(50);
        return app.exec();
    }
    if (args == QStringList{"--demo"}) desk->demo();
    else desk->start(args.value(0));
    return app.exec();
}
