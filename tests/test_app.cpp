// Offscreen smoke test of the QML app: load Main.qml, render one frame with the chart through
// Graph, and drive the workspace tabs. Run with QT_QPA_PLATFORM=offscreen.
#include <QScreen>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQmlContext>
#include "app.h"
#include "viewer.h"
#include "check.h"

static void waitFor(const std::function<bool()>& done, int ms = 120000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");

    // The provider renders the chart through Graph: the grade changes it, the size follows the request.
    GraphImageProvider provider;
    QSize size;
    const QImage graded = provider.requestImage("chart", &size, QSize(320, 320));
    CHECK(graded.width() == 320 && graded.height() == 220 && size == graded.size());
    const QImage plain = QImage(LUMEN_SOURCE_DIR "/Test_chart.png")
                             .scaled(320, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB888);
    CHECK(graded != plain);
    CHECK(provider.requestImage("other", &size, {}).isNull());

    QQmlApplicationEngine engine;
    setupEngine(engine);
    engine.loadFromModule("Lumen", "Main");
    CHECK(engine.rootObjects().size() == 1);
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects()[0]);
    CHECK(window);
    // 1280 x 820 clamped to the screen's free area (offscreen: 800 x 600), so the status area shows.
    CHECK(window->height() <= window->screen()->availableGeometry().height() && window->height() >= 600);
    window->resize(1280, 820);
    QCoreApplication::processEvents();
    auto* canvas = window->findChild<QQuickItem*>("canvas");
    CHECK(canvas);
    // The viewer canvas shows the demo chart: a 1100 x 756 proxy of the 1600 x 1100 still.
    auto* viewer = engine.rootContext()->contextProperty("viewer").value<Viewer*>();
    CHECK(viewer);
    waitFor([&] { return viewer->generation() > 0 && !viewer->busy(); });
    CHECK(viewer->error().isEmpty() && viewer->image(false).size() == QSize(1100, 756));
    CHECK(viewer->imageSize() == QSize(1600, 1100));
    auto* gradedItem = window->findChild<QQuickItem*>("graded");
    waitFor([&] { return gradedItem->property("status").toInt() == 1; });

    CHECK(canvas->width() > 400 && canvas->height() > 300);  // the shell leaves the canvas the centre
    // One frame: the canvas area shows the chart, not the empty canvas or panel colour (the
    // empty-state card, centred over the demo chart, is set aside for this).
    auto* emptyState = window->findChild<QQuickItem*>("emptyState");
    CHECK(emptyState && emptyState->isVisible());
    emptyState->setVisible(false);
    const QImage frame = window->grabWindow();
    if (qEnvironmentVariableIsSet("LUMEN_GRAB")) frame.save(qEnvironmentVariable("LUMEN_GRAB"));
    CHECK(!frame.isNull());
    QObject* theme = engine.singletonInstance<QObject*>("Lumen", "Theme");
    CHECK(theme);
    const auto token = [&](const char* name) { return theme->property(name).value<QColor>(); };
    const QPointF centre = canvas->mapToScene(QPointF(canvas->width() / 2, canvas->height() / 2));
    int differ = 0;
    for (int dx = -40; dx <= 40; dx += 8)
        for (int dy = -40; dy <= 40; dy += 8)
            {
            const QColor c = frame.pixelColor(int(centre.x()) + dx, int(centre.y()) + dy);
            differ += c != token("canvas") && c != token("panel");
        }
    CHECK(differ > 50);

    // Light and dark: flipping Theme.dark recolours the shell live, each part from its token.
    const auto colourOf = [&](const char* object) {
        QObject* o = window->findChild<QObject*>(object);
        CHECK(o);
        return o->property("color").value<QColor>();
    };
    const char* parts[][2] = {{"topBarBackground", "window"}, {"leftSidebar", "panel"}, {"wordmark", "heading"},
                              {"panelTitle", "text"}, {"looksTitle", "text"}};
    std::vector<QColor> before;
    for (bool dark : {false, true}) {
        theme->setProperty("dark", dark);
        QCoreApplication::processEvents();
        for (auto& [object, name] : parts) CHECK(colourOf(object) == token(name));
        if (!dark) for (auto& [object, name] : parts) before.push_back(colourOf(object));
    }
    for (size_t i = 0; i < before.size(); ++i) CHECK(colourOf(parts[i][0]) != before[i]);
    CHECK(theme->property("canvas").value<QColor>().hslSaturation() == 0);  // the photo's surround stays neutral
    theme->setProperty("dark", false);
    QCoreApplication::processEvents();
    const QImage light = window->grabWindow();
    theme->setProperty("dark", true);
    QCoreApplication::processEvents();
    const QImage dark = window->grabWindow();
    const QPoint corner(window->width() - 20, window->height() / 2);  // the adjustments panel
    CHECK(light.pixelColor(corner) != dark.pixelColor(corner));

    // Drive the shell: each workspace tab selects its page.
    auto* tabs = window->findChild<QObject*>("workspaces");
    auto* stack = window->findChild<QObject*>("workspaceStack");
    CHECK(tabs && stack && tabs->property("count").toInt() == 6 && tabs->property("currentIndex").toInt() == 2);
    for (int i = 0; i < 6; ++i) {
        tabs->setProperty("currentIndex", i);
        QCoreApplication::processEvents();
        CHECK(stack->property("currentIndex").toInt() == i);
    }
    // Microscope at 1280 x 720: the sidebar steps aside and the inspection view keeps its room.
    window->resize(1280, 720);
    tabs->setProperty("currentIndex", 4);
    QCoreApplication::processEvents();
    auto* sample = window->findChild<QQuickItem*>("microscopeImage");
    // The image takes its aspect ratio from the first completed sample. A tab
    // change must return to the event loop while the worker is still rendering.
    CHECK(sample);
    waitFor([&] { return sample->property("status").toInt() == 1 && sample->width() > 300; }, 45000);
    CHECK(sample->property("status").toInt() == 1 && sample->width() > 300 && !window->findChild<QQuickItem*>("workspaceStack")->isVisible());
    std::puts("PASS app");
}
