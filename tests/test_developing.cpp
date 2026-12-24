// "Develop film" (FilmDeveloper): what it shows is what the engine does, the picture it leaves is the
// one an export makes, an export reuses it, and Stop and an edit end it. A strip of Super 8: every
// crystal of it is little work even without a graphics card.
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <algorithm>
#include "app.h"
#include "check.h"
#include "desk.h"
#include "developing.h"
#include "viewer.h"
#include "workspaces.h"

template <class F>
static bool until(F done, int ms = 60000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    return done();
}

int main(int argc, char** argv) {
    QTemporaryDir tmp;
    qputenv("LUMEN_RECOVERY_DIR", tmp.filePath("recovery").toUtf8());
    qputenv("LUMEN_AUTOSAVE", "0");
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");

    // A microscope's lamp: the clearest spot is white however dense the film, dye keeps its colour.
    const float dye[] = {2, 2, 2, 3, 2, 2, 2, 3, 2, 2, 2, 3};
    const QImage spot = microscopeView(dye, 2, 2);
    CHECK(spot.pixel(0, 0) == qRgb(255, 255, 255));
    CHECK(qRed(spot.pixel(1, 0)) < 120 && qGreen(spot.pixel(1, 0)) == 255 && qBlue(spot.pixel(1, 1)) < 120);
    const float clear[3] = {0, 0, 0}, dense[3] = {2, 2, 2};
    CHECK(qRed(negativeColour(clear)) > qBlue(negativeColour(clear)) + 60);  // the orange base
    CHECK(qRed(negativeColour(dense)) < qRed(negativeColour(clear)));

    QImage strip(900, 36, QImage::Format_RGB32);
    for (int y = 0; y < strip.height(); ++y)
        for (int x = 0; x < strip.width(); ++x) strip.setPixel(x, y, qRgb(x * 255 / 899, 128, 255 - x * 255 / 899));
    const QString photo = tmp.filePath("strip.png");
    CHECK(strip.save(photo));

    QQmlApplicationEngine engine;
    Desk* desk = setupEngine(engine);
    auto* grade = engine.rootContext()->contextProperty("grade").value<GradeModel*>();
    auto* viewer = engine.rootContext()->contextProperty("viewer").value<Viewer*>();
    auto* film = engine.rootContext()->contextProperty("developer").value<FilmDeveloper*>();
    CHECK(desk && grade && viewer && film);
    engine.loadFromModule("Lumen", "Main");
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
    CHECK(window);
    const auto shown = [&](const char* name) {
        auto* o = window->findChild<QObject*>(name);
        CHECK(o);
        return o->property("visible").toBool();
    };
    const auto idle = [&] { return !viewer->busy() && !desk->opening(); };

    CHECK(!film->available());  // no photo
    film->start();
    CHECK(!film->running());
    desk->openPath(photo);
    CHECK(until([&] { return desk->hasMedia() && idle(); }));
    // The button is there on any film. Without a crystal model it says which film it changes to.
    const auto label = [&] { return window->findChild<QObject*>("developFilm")->property("text").toString(); };
    CHECK(film->available() && shown("developFilm") && film->otherFilm() && label() == "Develop on Harvest 200");
    grade->adjust("Gauge", 3);
    const Settings before = grade->settings();
    film->start();
    CHECK(film->running() && grade->goldStock() && grade->value("Renderer") == 1 && grade->value("Discrete sites") == 3);
    film->cancel();
    grade->undo();  // one step
    CHECK(grade->settings().numbers() == before.numbers() && grade->settings().texts() == before.texts());
    grade->preset("Harvest 200");  // its quick profile, as the Films panel picks it
    grade->adjust("Gauge", 3);
    CHECK(grade->value("Renderer") == 0 && !film->otherFilm() && label() == "Develop film");
    CHECK(until([&] { return idle() && shown("developFilm"); }));

    QString said;
    QObject::connect(film, &FilmDeveloper::finished, [&](const QString& text) { said = text; });
    double last = 0, count = 0;
    int steps = 0;
    bool forward = true, card = false;
    QImage loupe;
    QObject::connect(film, &FilmDeveloper::changed, [&] {
        if (!film->running()) return;
        forward = forward && film->progress() >= last && film->crystals() >= count && film->developed() <= film->crystals();
        steps += film->progress() > last;
        last = film->progress(), count = film->crystals();
        card = card || shown("developingCard");
        if (film->loupeWidth() > 0 && loupe.isNull()) loupe = film->image(true);
    });

    // The whole negative, crystal by crystal.
    film->start();
    CHECK(film->running() && !film->exporting() && film->progress() == 0 && !shown("developFilm"));
    CHECK(grade->value("Discrete sites") == 3 && grade->value("Grain") > 0);
    const QImage blank = film->image(false);
    CHECK(blank.size() == strip.size() && blank.pixel(0, 0) == blank.pixel(899, 35));
    CHECK(until([&] { return !film->running(); }));
    CHECK(said.startsWith("Developed "));
    CHECK(forward && card && steps > 0 && count > 1e7 && film->developed() > 0);
    CHECK(loupe.width() == 200 && loupe.height() == 150);
    const QImage negative = film->image(false);
    CHECK(qGreen(negative.pixel(450, 18)) != qGreen(blank.pixel(450, 18)));
    const auto mean = [&](int from, int channel) {  // of a 100-pixel stretch
        double sum = 0;
        for (int y = 0; y < 36; ++y)
            for (int x = from; x < from + 100; ++x) sum += (negative.pixel(x, y) >> (16 - 8 * channel)) & 255;
        return sum / 3600;
    };
    CHECK(mean(0, 0) > mean(800, 0) + 10);  // more red light there, so more cyan dye and less red through it
    CHECK(until([&] { return idle() && viewer->developed(); }));
    CHECK(until([&] { return shown("developedNote"); }));

    // The export develops the same picture by itself, and writes this one when it is at hand.
    const Settings used = grade->graded();
    const auto kept = film->result(photo, used);
    CHECK(kept && kept->width == 900 && kept->height == 36);
    CHECK(!film->result(photo, used.with("Seed", used.integer("Seed") + 1)) && !film->result("other.png", used));
    ExportJob job;
    job.source = photo.toStdString();
    job.target = tmp.filePath("alone.png").toStdString();
    job.grade = used;
    exportMedia(job, [](int) {}, [] { return false; });
    const QImage alone = QImage(tmp.filePath("alone.png")).convertToFormat(QImage::Format_RGB888);
    CHECK(alone.size() == strip.size());
    int off = 0;
    for (int y = 0; y < 36; ++y)
        for (int x = 0; x < 900 * 3; ++x)
            off = std::max(off, std::abs(int(alone.constScanLine(y)[x]) - int(kept->data[(size_t(y) * 2700) + size_t(x)])));
    CHECK(off == 0);
    auto* deliver = window->findChild<DeliverModel*>();
    CHECK(deliver && deliver->developer() == film);
    const auto deliverTo = [&](const QString& name) {
        const QString path = tmp.filePath(name);
        CHECK(deliver->enqueue(path).isEmpty());
        CHECK(until([&] { return !deliver->queue()->running(); }));
        return QImage(path).convertToFormat(QImage::Format_RGB888);
    };
    bool exported = false;
    QObject::connect(film, &FilmDeveloper::changed, [&] { exported = exported || film->exporting(); });
    CHECK(deliverTo("reused.png") == alone && !exported);  // nothing developed again
    grade->adjust("Seed", grade->value("Seed") + 1);
    CHECK(!viewer->developed());  // an edit: back to the preview
    CHECK(deliverTo("other.png") != alone && exported);  // and that export shows its negative
    CHECK(!film->running() && !film->exporting());

    // An edit while it works, then Stop: no picture, no leftovers, and it can start again.
    CHECK(until(idle));
    film->start();
    CHECK(film->running());
    grade->adjust("Seed", grade->value("Seed") + 1);
    CHECK(!film->running() && said.startsWith("The edit changed"));
    said.clear();
    film->start();
    film->cancel();
    CHECK(!film->running() && said.isEmpty());
    until([] { return false; }, 300);
    CHECK(!viewer->developed() && !film->result(photo, grade->graded()));
    film->start();
    CHECK(until([&] { return !film->running(); }) && film->result(photo, grade->graded()));
    std::puts("PASS develop film: live negative and crystal count, loupe, same picture as an export, reuse, edit and stop");
}
