// Lumen Desk 2.0 QML app.
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include "app.h"
#include "desk.h"

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("Lumen Desk");
    QQuickStyle::setStyle("Basic");
    QQmlApplicationEngine engine;
    Desk* desk = setupEngine(engine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Lumen", "Main");
    // main.py: --demo opens the test chart; otherwise offer recovery first, then open the argument.
    const QStringList args = app.arguments().mid(1);
    if (args == QStringList{"--demo"}) desk->demo();
    else desk->start(args.value(0));
    return app.exec();
}
