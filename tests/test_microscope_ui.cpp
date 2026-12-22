// Offscreen smoke test of the Microscope workspace (app/qml/Microscope.qml, app/microscopemodel.*):
// load the component, pick a region, switch every mode and check what it shows, the 3D instance
// table and its limit, layer isolation, before/after development and the image provider.
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickStyle>
#include <QPointingDevice>
#include <QQuickWindow>
#include <QWheelEvent>
#include <functional>
#include "app.h"
#include "check.h"
#include "microscopemodel.h"

struct Probe : CrystalInstances {
    using CrystalInstances::getInstanceBuffer;
};

static void waitIdle(MicroscopeBackend* b) {
    QElapsedTimer t;
    t.start();
    do QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    while ((b->busy() || b->imageUrl().isEmpty()) && t.elapsed() < 300000);
    CHECK(!b->busy());
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    QQmlApplicationEngine engine;
    setupEngine(engine);
    QQmlComponent component(&engine);
    component.loadFromModule("Lumen", "Microscope");
    if (component.isError()) qWarning() << component.errors();
    std::unique_ptr<QObject> root(component.create());
    CHECK(root);
    // LUMEN_GRAB=<prefix>: shows the workspace in a window and saves <prefix>-<mode>.png per mode.
    const QString grab = qEnvironmentVariable("LUMEN_GRAB");
    QQuickWindow window;
    auto* item = qobject_cast<QQuickItem*>(root.get());
    item->setParentItem(window.contentItem());  // a parentless item cannot be shown again once hidden
    window.resize(1280, 720);
    item->setSize(window.size());
    if (!grab.isEmpty()) window.show();
    auto* b = engine.singletonInstance<MicroscopeBackend*>("Lumen", "MicroscopeBackend");
    CHECK(b && b->fullWidth() == 1600 && b->fullHeight() == 1100);

    // Shown at creation: renders the frame centre.
    waitIdle(b);
    std::printf("  device %s\n", qPrintable(b->device()));
    CHECK(b->error().isEmpty() && b->imageSize() == QSize(256, 256) && b->region() == QRect(792, 542, 16, 16));
    CHECK(std::fabs(b->umPerPixel() - 36000. / 1600 / 16) < 1e-9 && b->scaleBarUm() == 50);
    CHECK(b->info().contains("seed 3523") && b->info().contains("crystals"));  // demo Seed 42
    auto* provider = static_cast<QQuickImageProvider*>(engine.imageProvider("microscope"));
    QSize size;
    CHECK(provider && provider->requestImage("1", &size, {}).size() == QSize(256, 256) && size == QSize(256, 256));
    auto* kind = root->findChild<QObject*>("sampleKind");
    CHECK(kind && kind->property("text").toString().startsWith("Rendered sample"));

    // The frame and sample have independent display transforms. Neither resamples the film.
    for (auto* i : root->findChildren<QQuickItem*>()) i->ensurePolished();
    auto pane = [&](const char* name) {
        auto* p = root->findChild<QQuickItem*>(name);
        CHECK(p && p->width() > 0 && p->height() > 0);
        return p;
    };
    auto click = [&](const char* name) { CHECK(QMetaObject::invokeMethod(pane(name), "click")); };
    auto zoom = [](QQuickItem* p) { return p->property("zoom").toDouble(); };
    auto* frame = pane("framePane");
    auto* detail = pane("detailPane");
    const auto original = b->imageUrl();
    const double fitWidth = frame->property("drawWidth").toDouble();
    const double x = frame->property("offsetX").toDouble() + fitWidth * .25, y = frame->height() * .5;
    CHECK(QMetaObject::invokeMethod(frame, "zoomAt", Q_ARG(QVariant, 4.), Q_ARG(QVariant, x), Q_ARG(QVariant, y)));
    CHECK(zoom(frame) == 4 && zoom(detail) == 1);
    CHECK(QMetaObject::invokeMethod(frame, "pan", Q_ARG(QVariant, -fitWidth / 2), Q_ARG(QVariant, 0.)));
    click("detailIn");
    CHECK(zoom(frame) == 4 && zoom(detail) == 2);
    CHECK(b->magnification() == 16 && b->imageUrl() == original && !b->busy());
    auto* bar = pane("micronBar");
    const double microns = pane("scaleBar")->property("lengthUm").toDouble();
    CHECK(std::fabs(bar->width() * b->umPerPixel() / detail->property("ratio").toDouble() - microns) < 1e-6);
    CHECK(bar->width() <= detail->width() / 4 + 1e-6);
    click("detailFit");
    CHECK(zoom(detail) == 1);
    // At the same anchor, half a fitted width of pan at 4× advances from 25% to 37.5%.
    CHECK(QMetaObject::invokeMethod(frame, "selectAt", Q_ARG(QVariant, x), Q_ARG(QVariant, y)));
    CHECK(b->region() == QRect(592, 542, 16, 16));
    auto* locator = pane("locator");
    CHECK(std::fabs(locator->x() + locator->width() / 2 - x) < 1e-5);
    click("frameFit");
    CHECK(zoom(frame) == 1);
    waitIdle(b);

    // Picking: fractions of the frame, clamped to it.
    b->pick(0, 0);
    waitIdle(b);
    CHECK(b->region() == QRect(0, 0, 16, 16));
    b->setMagnification(256);
    waitIdle(b);
    CHECK(b->region().width() == 1 && b->imageSize() == QSize(256, 256));
    b->setMagnification(16);
    b->pick(.5, .5);
    waitIdle(b);

    auto* loader = root->findChild<QObject*>("microscope3d");
    CHECK(loader);
    QImage photo = b->image();
    for (const QString& m : b->modes()) {
        b->setMode(m);
        waitIdle(b);
        std::printf("  %-14s %s  %d instances of %llu\n", qPrintable(m), qPrintable(b->error()), b->instanceCount(),
                    b->crystalTotal());
        CHECK(b->mode() == m && b->error().isEmpty());
        CHECK(b->layer() == (m == "Density" || m == "Developed" ? 0 : b->layer()));
        if (m == "Density") {  // "All layers" is refused here: the combo returns to the layer kept
            auto* combo = root->findChild<QObject*>("layer");
            combo->setProperty("currentIndex", 0);  // what a click does before `activated`
            QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, 0));
            CHECK(b->layer() == 0 && combo->property("currentIndex").toInt() == 1);
        }
        if (!grab.isEmpty()) {
            for (int i = 0; i < 30; ++i) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            window.grabWindow().save(grab + "-" + QString(m).replace(' ', '_') + ".png");
        }
        CHECK(loader->property("active").toBool() == b->threeD());
        if (b->threeD()) {
            CHECK(kind->property("text").toString().startsWith("Illustrative geometry"));
            CHECK(b->instanceCount() > 0 && b->instanceCount() <= MicroscopeBackend::limit);
            CHECK(qulonglong(b->instanceCount()) == b->crystalTotal() || b->instanceCount() == MicroscopeBackend::limit);
        } else {
            CHECK(kind->property("text").toString().startsWith("Rendered sample") && b->instanceCount() == 0);
            CHECK(b->imageSize() == QSize(m == "Compare" ? 512 : 256, 256));
        }
        if (m == "Photo" || m == "Crystals") CHECK(b->image() == photo);  // same region, same render
        if (m == "Dye clouds" || m == "Negative" || m == "Density") CHECK(b->image() != photo);
    }

    // Layer: offered only where it isolates one, and Density's forced first layer does not stick.
    {
        auto* combo = root->findChild<QObject*>("layer");
        b->setLayer(-1);
        b->setMode("Photo");
        QCoreApplication::processEvents();
        CHECK(!combo->property("enabled").toBool());
        b->setMode("Developed");
        waitIdle(b);
        CHECK(b->layer() == 0 && combo->property("enabled").toBool() && combo->property("currentIndex").toInt() == 1);
        b->setMode("Dye clouds");
        waitIdle(b);
        CHECK(b->layer() == -1 && combo->property("currentIndex").toInt() == 0);
    }
    // Crystals: box, layer isolation, instance table, before/after development.
    b->setLayer(-1);
    b->setMode("Crystals");
    waitIdle(b);
    CHECK(b->boxSize() == QVector3D(8, 8, 11));
    click("detailIn");
    CHECK(zoom(pane("crystalPane")) == 2 && zoom(detail) == 1 && !b->busy());
    click("detailFit");
    CHECK(zoom(pane("crystalPane")) == 1);
    {  // The 3D controls stay inside the window: the view buttons once pushed "+" past its edge.
        for (int i = 0; i < 5; ++i) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        window.grabWindow();  // polishes the layouts
        std::function<void(QQuickItem*)> inside = [&](QQuickItem* i) {
            const QString n = i->objectName();
            if (i->isVisible() && (n.startsWith("detail") || n.startsWith("view") || n == "mode" || n == "layer")) {
                const QRectF r = i->mapRectToItem(item, i->boundingRect());
                if (r.right() > item->width()) std::printf("  %s ends at %.0f of %.0f\n", qPrintable(n), r.right(), item->width());
                CHECK(r.width() > 0 && r.right() <= item->width());
            }
            for (QQuickItem* c : i->childItems()) inside(c);
        };
        inside(item);
        // Real input at the pane: wheel, then a touchpad pinch.
        auto* crystals = pane("crystalPane");
        const QPointF at = crystals->mapToScene(QPointF(crystals->width() / 2 + 40, crystals->height() / 2));
        QWheelEvent wheel(at, at, {}, {0, 360}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&window, &wheel);
        CHECK(std::fabs(zoom(crystals) - 2) < 1e-9);
        for (auto [type, value] : {std::pair{Qt::BeginNativeGesture, 0.}, {Qt::ZoomNativeGesture, .5}, {Qt::EndNativeGesture, 0.}}) {
            QNativeGestureEvent pinch(type, QPointingDevice::primaryPointingDevice(), 2, at, at, at, value, {});
            QCoreApplication::sendEvent(&window, &pinch);
        }
        std::printf("  pinch zoom %.2f\n", zoom(crystals));
        CHECK(zoom(crystals) > 2.5);
        click("detailFit");
    }
    const int all = b->instanceCount();
    Probe probe;
    probe.setBackend(b);
    int n = 0;
    QByteArray table = probe.getInstanceBuffer(&n);
    CHECK(n == all && table.size() == qsizetype(n * sizeof(QQuick3DInstancing::InstanceTableEntry)));
    const auto* e = reinterpret_cast<const QQuick3DInstancing::InstanceTableEntry*>(table.constData());
    int opaque = 0;
    for (int i = 0; i < n; ++i) {
        CHECK(std::fabs(e[i].row0.w()) <= 40.5f && std::fabs(e[i].row2.w()) <= 40.5f && std::fabs(e[i].row1.w()) <= 55.5f);
        opaque += e[i].color.w() == 1.f;
    }
    b->setDeveloped(false);
    table = probe.getInstanceBuffer(&n);
    e = reinterpret_cast<const QQuick3DInstancing::InstanceTableEntry*>(table.constData());
    int latent = 0;
    for (int i = 0; i < n; ++i) latent += e[i].color.w() == 1.f;
    std::printf("  developed %d, latent %d of %d\n", opaque, latent, n);
    CHECK(opaque > 0 && latent >= opaque * 0.5);
    b->setLayer(1);
    CHECK(b->instanceCount() > 0 && b->instanceCount() < all);
    b->setLayer(-1);
    CHECK(b->layer() == -1 && b->instanceCount() == all);
    b->setMode("Cross-section");
    waitIdle(b);
    CHECK(b->boxSize() == QVector3D(24, 1, 11) && b->instanceCount() > 0);
    root->setProperty("view", "Side");
    QCoreApplication::processEvents();
    {  // the active view stays checked when clicked again (Repeater delegates: search the item tree)
        std::function<QQuickItem*(QQuickItem*)> side = [&](QQuickItem* i) -> QQuickItem* {
            if (i->objectName() == "viewSide") return i;
            for (QQuickItem* c : i->childItems())
                if (QQuickItem* o = side(c)) return o;
            return nullptr;
        };
        QQuickItem* button = side(qobject_cast<QQuickItem*>(root.get()));
        CHECK(button && QMetaObject::invokeMethod(button, "click"));
        CHECK(root->property("view").toString() == "Side" && button->property("checked").toBool());
    }

    // Negative / positive toggle.
    b->setMode("Negative");
    waitIdle(b);
    const QImage negative = b->image();
    b->setPositive(true);
    waitIdle(b);
    CHECK(b->image() == photo && negative != photo);
    // A B&W stock while the third layer is isolated: its one layer, not "Layer out of range".
    b->setMode("Density");
    b->setLayer(2);
    waitIdle(b);
    b->setGrade(Settings({{"profile.is_bw", 1}}));
    waitIdle(b);
    QCoreApplication::processEvents();
    CHECK(b->layer() == 0 && b->error().isEmpty() && !b->info().contains("\n:"));
    CHECK(root->findChild<QObject*>("layer")->property("currentText").toString() == "Panchromatic silver");
    // Mode changes while a render runs: the dropped queued render must not leave busy stuck.
    b->setMode("Photo");
    b->setMode("Statistical");
    b->setMode("Density");
    waitIdle(b);
    // Hidden: a grade edit does not start a render; showing the Microscope again renders it.
    const QString before = b->imageUrl();
    root->setProperty("visible", false);
    CHECK(!b->active());
    b->setGrade(Settings({{"profile.is_bw", 0}}));
    CHECK(!b->busy() && b->imageUrl() == before);
    root->setProperty("visible", true);
    CHECK(b->active() && b->busy());
    waitIdle(b);
    CHECK(b->imageUrl() != before);
    root.reset();
    std::puts("PASS microscope_ui");
}
