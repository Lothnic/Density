// Lumen Desk 2.0 QML app.
#include <QGuiApplication>
#include <cstdio>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include "app.h"

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("Lumen Desk");
    app.setApplicationVersion(LUMEN_VERSION);
    if (app.arguments().contains("--version")) {  // after QGuiApplication: also checks the platform plugin loads
        std::printf("Lumen Desk %s\n", LUMEN_VERSION);
        return 0;
    }
    QQuickStyle::setStyle("Basic");
    QQmlApplicationEngine engine;
    setupEngine(engine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Lumen", "Main");
    return app.exec();
}
