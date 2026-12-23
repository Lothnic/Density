// Lumen Desk 2.0 QML app.
#include <QGuiApplication>
#include <cstdio>
#include <cstring>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QQuickItem>
#include "lut.h"
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include "workspaces.h"
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include "app.h"
#include "desk.h"
#include "image.h"

// Find a rendered entry, including delegates owned by the list's visual tree.
static QQuickItem* fileEntry(QQuickItem* item, const QUrl& url) {
    if (!item || !item->isVisible()) return nullptr;
    if (item->property("fileUrl").toUrl() == url) return item;
    for (auto* child : item->childItems())
        if (auto* entry = fileEntry(child, url)) return entry;
    return nullptr;
}

int main(int argc, char** argv) {
    // Qt chooses its scene graph before the first window exists.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--safe-mode") == 0) {
            qputenv("LUMEN_BACKEND", "cpu");
            qputenv("QT_QUICK_BACKEND", "software");
            qputenv("QSG_RENDER_LOOP", "basic");
        }
    }
#ifdef Q_OS_LINUX
    // Never wait on an external GTK/portal picker in a bundled Linux build.
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#endif
    if (argc > 1 && std::strcmp(argv[argc - 1], "--check-open") == 0) qputenv("LUMEN_AUTOSAVE", "0");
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
    const bool checkOpen = args == QStringList{"--check-open"};
    int openStep = 0;
    qint64 clickedAt = 0;
    if (checkOpen || args == QStringList{"--check-startup"}) {
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
        auto* viewer = engine.rootContext()->contextProperty("viewer").value<Viewer*>();
        auto* films = window ? window->findChild<FilmModel*>() : nullptr;
        if (!viewer || !films) return 2;
        auto* button = window->findChild<QObject*>("emptyOpen");
        auto* picker = window->findChild<QObject*>("openDialog");
        if (checkOpen && (!button || !picker)) return 2;
        QTemporaryDir folder;
        const QFileInfo chart(folder.filePath("Open test.png"));
        if (checkOpen && (!folder.isValid() ||
            !QFile::copy(QString::fromStdString(shareDir() + "/Test_chart.png"), chart.absoluteFilePath()))) return 2;
        elapsed.start();
        QObject::connect(&pulse, &QTimer::timeout, &app, [&, window, viewer, films, button, picker, chart] {
            const auto now = elapsed.elapsed();
            longest = std::max(longest, now - last);
            last = now;
            ++beats;
            if (now >= 30000 || longest > (checkOpen ? 2000 : 4000) || !viewer->error().isEmpty()) {
                std::fprintf(stderr, "%s stalled or failed. Longest pause %lld ms. %s\n",
                             checkOpen ? "Open" : "Startup",
                             static_cast<long long>(longest), qPrintable(viewer->error()));
                app.exit(3);
                return;
            }
            if (checkOpen) {
                if (!window->isExposed()) return;
                if (openStep == 0) {
                    // Exercise the same button as the welcome screen, even during startup.
                    if (!chart.exists() || !button->property("visible").toBool() ||
                        !picker->setProperty("currentFolder", QUrl::fromLocalFile(chart.absolutePath())) ||
                        !QMetaObject::invokeMethod(button, "click")) return app.exit(4);
                    clickedAt = now;
                    ++openStep;
                    return;
                }
                if (openStep == 1) {
                    if (!picker->property("visible").toBool() || now - clickedAt < 500) return;
                    const QUrl url = QUrl::fromLocalFile(chart.absoluteFilePath());
                    QQuickItem* entry = nullptr;
                    for (auto* w : QGuiApplication::allWindows()) {
                        auto* quick = qobject_cast<QQuickWindow*>(w);
                        if (quick && quick->isExposed() && (entry = fileEntry(quick->contentItem(), url))) break;
                    }
                    if (!entry) return;
                    if (!QMetaObject::invokeMethod(entry, "click") ||
                        !QMetaObject::invokeMethod(picker, "accept") || !desk->opening()) return app.exit(5);
                    ++openStep;
                    return;
                }
                if (desk->opening() || picker->property("visible").toBool()) return;
                if (QFileInfo(desk->mediaPath()) != chart) return app.exit(6);
            }
            if (now < 6000 || !window->isExposed() || viewer->busy() || films->rendering() || !films->renders() ||
                viewer->image(false).isNull()) return;
            std::printf("%s responsive. %d callbacks, longest pause %lld ms, %d films, %s\n",
                        checkOpen ? "Open" : "Startup",
                        beats, static_cast<long long>(longest), films->rowCount() - 1, qPrintable(desk->renderer()));
            app.quit();
        });
        pulse.start(50);
        return app.exec();
    }
    if (args == QStringList{"--demo"}) desk->demo();
    else desk->start(args.value(0));
    return app.exec();
}
