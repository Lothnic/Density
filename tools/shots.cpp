// Screenshots of the shell for UI review (docs/2.1-shots), light and dark. Not a test.
//   QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software build/rel/app/shots docs/2.1-shots
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include "app.h"
#include "desk.h"
#include "viewer.h"

static void settle(int ms = 400) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

static QQuickItem* item(QQuickItem* root, const QString& name) {
    if (root->objectName() == name) return root;
    for (QQuickItem* c : root->childItems())
        if (QQuickItem* hit = item(c, name)) return hit;
    return nullptr;
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    const QString out = argc > 1 ? argv[1] : "docs/2.1-shots";
    QDir().mkpath(out);
    QQmlApplicationEngine engine;
    setupEngine(engine);
    engine.loadFromModule("Lumen", "Main");
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
    auto* desk = engine.rootContext()->contextProperty("desk").value<Desk*>();
    auto* viewer = engine.rootContext()->contextProperty("viewer").value<Viewer*>();
    if (!window || !desk || !viewer) return 1;
    const auto ready = [&] {
        QElapsedTimer t;
        t.start();
        do settle(200); while ((viewer->busy() || viewer->generation() == 0) && t.elapsed() < 60000);
        settle(1500);  // look thumbnails
    };
    // Every shot in both colour sets: pixel-light-<name>-<width>.png and pixel-dark-<name>-<width>.png.
    QObject* theme = engine.singletonInstance<QObject*>("Lumen", "Theme");
    if (!theme) return 1;
    const auto shoot = [&](const char* name) {
        for (bool dark : {false, true}) {
            theme->setProperty("dark", dark);
            for (QSize s : {QSize(1920, 1080), QSize(1280, 720)}) {
                window->setMinimumSize({0, 0});
                window->resize(s);
                ready();
                window->grabWindow().save(QString("%1/pixel-%2-%3-%4.png").arg(out, dark ? "dark" : "light", name).arg(s.width()));
            }
        }
    };
    desk->setWorkspace(2);
    shoot("empty");
    desk->demo();
    shoot("filmlab");
    QQuickItem* filmLab = item(window->contentItem(), "filmLab");
    QQuickItem* expired = item(filmLab, "module:Expired");
    QMetaObject::invokeMethod(filmLab, "toggle", Q_ARG(QVariant, QVariant::fromValue<QObject*>(expired)), Q_ARG(QVariant, false));
    expired->setProperty("moreOpen", true);
    shoot("filmlab-more");
    desk->setWorkspace(1);
    shoot("develop");
    return 0;
}
