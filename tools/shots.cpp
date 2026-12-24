// Screenshots of the shell for UI review (docs/2.1-shots), light and dark. Not a test.
//   shots --develop DIR photo|edit.lumen [width height]: the develop view of a photo while it works, and after.
//   QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software build/rel/app/shots docs/2.1-shots [photo]
// With a photo, also on that photo: photo (Film Lab), search (films), split (before/after), keys (the
// shortcuts sheet) and deliver (one finished export).
#include <QDir>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <functional>
#include "app.h"
#include "desk.h"
#include "developing.h"
#include "viewer.h"
#include "workspaces.h"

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
    if (out != "--develop") QDir().mkpath(out);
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
        auto* films = window->findChild<FilmModel*>();
        auto* looks = window->findChild<RecipeModel*>();
        t.restart();
        do settle(100); while (((films && films->rendering()) || (looks && looks->rendering())) && t.elapsed() < 60000);
    };
    if (out == "--develop" && argc > 3) {
        const QDir dir(argv[2]);
        window->resize(argc > 5 ? QSize(QString(argv[4]).toInt(), QString(argv[5]).toInt()) : QSize(1440, 900));
        window->show();
        ready();
        desk->openPath(QString::fromLocal8Bit(argv[3]));
        while (desk->opening()) settle(50);
        ready();
        auto* film = engine.rootContext()->contextProperty("developer").value<FilmDeveloper*>();
        if (!film || !film->available()) return 2;
        window->grabWindow().save(dir.filePath("develop-0.png"));
        film->start();
        settle(60);
        window->grabWindow().save(dir.filePath("develop-1.png"));
        for (double at : {.15, .6}) {
            while (film->running() && film->progress() < at) settle(50);
            window->grabWindow().save(dir.filePath(QString("develop-%1.png").arg(int(at * 100))));
        }
        while (film->running()) settle(50);
        ready();
        window->grabWindow().save(dir.filePath("develop-end.png"));
        settle(1500);
        window->grabWindow().save(dir.filePath("develop-done.png"));
        desk->requestExport();
        const QString target = dir.filePath("develop-export.jpg");
        auto* deliver = window->findChild<DeliverModel*>();
        QElapsedTimer t;
        t.start();
        QFile::remove(target);
        std::printf("%s\n", qPrintable(deliver->enqueue(target)));
        while (deliver->queue()->running()) settle(20);
        std::printf("export after developing: %lld ms\n", static_cast<long long>(t.elapsed()));
        engine.rootContext()->contextProperty("grade").value<GradeModel*>()->adjust("Seed", 7);  // another negative: this export develops it
        deliver->enqueue(dir.filePath("develop-export2.jpg"));
        while (deliver->queue()->running() && film->progress() < .5) settle(50);
        window->grabWindow().save(dir.filePath("develop-exporting.png"));
        deliver->queue()->cancel(1);
        while (deliver->queue()->running()) settle(50);
        return 0;
    }
    // Every shot in both colour sets: pixel-light-<name>-<width>.png and pixel-dark-<name>-<width>.png.
    QObject* theme = engine.singletonInstance<QObject*>("Lumen", "Theme");
    if (!theme) return 1;
    const auto shoot = [&](const char* name, const std::function<void()>& before = [] {}) {
        ready();
        for (bool dark : {false, true}) {
            theme->setProperty("dark", dark);
            for (QSize s : {QSize(1920, 1080), QSize(1280, 720)}) {
                window->setMinimumSize({0, 0});
                window->resize(s);
                before();
                settle(150);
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
    QMetaObject::invokeMethod(filmLab->property("item").value<QObject*>(), "toggle", Q_ARG(QVariant, QVariant::fromValue<QObject*>(expired)), Q_ARG(QVariant, false));
    expired->setProperty("moreOpen", true);
    shoot("filmlab-more");
    desk->setWorkspace(1);
    shoot("develop");
    auto* grade = engine.rootContext()->contextProperty("grade").value<GradeModel*>();
    grade->adjust("Contrast", 20);
    grade->adjust("Highlights", -30);
    for (int v : {25, 20, 15, 10}) grade->adjust("Shadows", v);
    shoot("adjusted", [&] { desk->undo(); });  // and what undo says; one step per picture
    if (argc < 3) return 0;
    QMetaObject::invokeMethod(filmLab->property("item").value<QObject*>(), "toggle", Q_ARG(QVariant, QVariant::fromValue<QObject*>(item(filmLab, "module:Stock"))), Q_ARG(QVariant, false));
    desk->openPath(QString::fromLocal8Bit(argv[2]));
    while (desk->opening()) settle(50);
    desk->setWorkspace(2);
    shoot("photo");
    grade->preset("Sitter 400");
    if (QQuickItem* search = item(window->contentItem(), "filmSearch")) {
        search->setProperty("text", "400");
        shoot("search");
        search->setProperty("text", "");
    }
    desk->setCompare(2);
    shoot("split");
    desk->setCompare(0);
    if (QObject* keys = window->findChild<QObject*>("shortcuts")) {
        QMetaObject::invokeMethod(keys, "open");
        shoot("keys");
        QMetaObject::invokeMethod(keys, "close");
    }
    desk->requestExport();
    QTemporaryDir dir;
    auto* model = item(window->contentItem(), "deliver")->property("model").value<QObject*>();
    QMetaObject::invokeMethod(model, "enqueue", Q_ARG(QString, dir.filePath("Red_Acer-lumen.jpg")));
    do settle(200); while (model->property("queue").value<QObject*>()->property("running").toBool());
    shoot("deliver");
    return 0;
}
