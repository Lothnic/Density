// Viewer lane: zoom maths, scopes and inspector against 1.0 (tests/ref/viewer from tools/ref_viewer.py),
// the inspector crop equal to the export render cropped, latest-only preview, and the QML canvas
// driven offscreen (fit, 100 %, zoom, pan, split, original, histogram, inspector dialog).
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include "app.h"
#include "check.h"
#include "colour.h"
#include "viewer.h"

static void waitFor(const std::function<bool()>& done, int ms = 120000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK(done());
}

static bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }

static void zoomMaths() {
    const QSizeF image(1600, 1100), view(800, 400);
    CHECK(near(fitZoom(image, view), 400. / 1100));
    // Fit: the whole image is visible and centred on the short axis.
    const double fit = fitZoom(image, view);
    const QRectF r = placement(clampCentre({0, 0}, image, view, fit), image, view, fit);
    CHECK(near(r.height(), 400) && near(r.y(), 0) && near(r.x(), (800 - 1600 * fit) / 2));
    // Zooming around an anchor keeps the image point under it.
    const QPointF anchor(130, 270), c0(700, 500);
    const QPointF c1 = zoomAround(c0, view, 1, 4, anchor);
    const QPointF before = (anchor - placement(c0, image, view, 1).topLeft()) / 1;
    const QPointF after = (anchor - placement(c1, image, view, 4).topLeft()) / 4;
    CHECK(near(before.x(), after.x()) && near(before.y(), after.y()));
    // Panned past an edge, the image edge stops at the viewport edge.
    const QPointF c = clampCentre({-500, 99999}, image, view, 1);
    CHECK(near(c.x(), 400) && near(c.y(), 1100 - 200));
    CHECK(near(placement(c, image, view, 1).bottom(), 400));
    std::puts("  zoom maths ok");
}

static void scopesVs10(const QJsonObject& ref) {
    for (const auto& v : ref["scopes"].toArray()) {
        const QJsonObject s = v.toObject();
        const Histogram h = histogram(QImage(s["image"].toString()));
        const QJsonArray bins = s["bins"].toArray();
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 256; ++i) CHECK(h.bins[c][i] == bins[c].toArray()[i].toInteger());
        CHECK(h.low == s["low"].toInteger() && h.high == s["high"].toInteger());
        const QJsonArray texts = s["readouts"].toArray();
        for (int c = -1; c < 3; ++c) CHECK(scopeReadout(&h, c, -1) == texts[c + 1].toString());
        CHECK(scopeReadout(&h, 2, 200) == texts[4].toString());
    }
    // 1.0 test_scopes: endpoints count a pixel once per limit; ARGB input reads as RGB.
    const uchar raw[2][3][3] = {{{0, 0, 0}, {5, 7, 255}, {255, 0, 10}}, {{1, 2, 3}, {255, 255, 255}, {90, 60, 4}}};
    QImage q(3, 2, QImage::Format_RGB888);
    for (int y = 0; y < 2; ++y) std::memcpy(q.scanLine(y), raw[y], 9);
    const Histogram h = histogram(q);
    CHECK(h.low == 2 && h.high == 3);
    CHECK(scopeReadout(&h, -1, -1).contains("33.33%") && scopeReadout(&h, -1, -1).contains("50.00%"));
    CHECK(scopeReadout(&h, 0, -1).contains("16.67%") && scopeReadout(&h, 0, -1).contains("33.33%"));
    QImage white(17, 20, QImage::Format_ARGB32);
    white.fill(Qt::white);
    const Histogram w = histogram(white);
    CHECK(w.low == 0 && w.high == 340 && w.bins[0][255] == 340);
    CHECK(scopeReadout(nullptr, -1, -1).startsWith("Shadows  0"));
    CHECK(scopeReadout(&h, -1, 255).startsWith("Level 255   R 2   G 1   B 2"));
    QImage big(1100, 1000, QImage::Format_RGB888);
    big.fill(QColor(200, 0, 255));
    big.setPixelColor(0, 0, QColor(0, 1, 1));
    const Histogram b = histogram(big);
    CHECK(scopeReadout(&b, -1, 200) == "Level 200   R 1,099,999   G 0   B 0");
    CHECK(scopeReadout(&b, 0, -1).contains("&lt;0.01%"));  // 1 of 1.1 M pixels: not 0.00%
    // Heights: log1p, scaled by the largest shown bin; hidden channels empty.
    const QVariantList hs = scopeHeights(b, 1, true);
    CHECK(hs[0].toList().isEmpty() && hs[2].toList().isEmpty() && near(hs[1].toList()[0].toDouble(), 1));
    std::puts("  scopes match 1.0");
}

static void inspectorVs10(const QJsonObject& ref) {
    GrainInspector ins;
    const QImage a("tests/ref/viewer/pair0.png"), b("tests/ref/viewer/pair1.png");
    ins.updatePair(a.convertToFormat(QImage::Format_RGB888), b.convertToFormat(QImage::Format_RGB888));
    ins.recenter();
    for (const auto& v : ref["inspector"].toArray()) {
        const QJsonObject s = v.toObject();
        const QString op = s["op"].toString();
        if (op == "zoom") ins.setZoomIndex(s["arg"].toInt());
        else if (op == "difference") ins.setDifference(s["arg"].toBool());
        else ins.pan(s["arg"].toArray()[0].toDouble(), s["arg"].toArray()[1].toDouble());
        const QJsonArray box = s["box"].toArray();
        CHECK(ins.box() == QRect(QPoint(box[0].toInt(), box[1].toInt()), QPoint(box[2].toInt() - 1, box[3].toInt() - 1)));
        CHECK(near(ins.rms(), s["rms"].toDouble(), 1e-5));  // 1.0 sums in float32
        CHECK(ins.metrics() == s["metrics"].toString());
        CHECK(ins.rightTitle() == s["title"].toString());
    }
    CHECK(ins.pane(1) == QImage("tests/ref/viewer/difference.png").convertToFormat(QImage::Format_RGB888));
    std::puts("  inspector crop, RMS, metrics and difference match 1.0");
}

// The pair equals the export render (Graph at full size) cropped to the box, at every zoom.
static void inspectorEqualsExport(const Settings& grade) {
    const QImage chart = QImage(LUMEN_SOURCE_DIR "/Test_chart.png").copy(500, 300, 240, 180);
    const Image full = fromQImage(chart), proxy = fromQImage(chart.scaled(120, 90));
    Viewer v;
    v.setSource(toRgb8(proxy), grade, 0, 240, toRgb8(full));
    v.inspectGrain();
    GrainInspector& ins = *v.inspector();
    waitFor([&] { return ins.ready(); });
    CHECK(ins.full(0).size() == QSize(240, 180));  // full-size still, not the proxy
    FrameInfo f;
    f.span = 240;
    const Graph graph(renderBackend());  // the device the app and exports render on
    const QImage without = toQImage(graph.run(full, grade.with("Physical", 1).with("Grain", 0), f));
    const QImage with = toQImage(graph.run(full, grade.with("Physical", 1), f));
    CHECK(ins.full(0) == without && ins.full(1) == with && without != with);
    int widths[3];
    for (int z = 0; z < 3; ++z) {
        ins.setZoomIndex(z);
        widths[z] = ins.box().width();
        CHECK(ins.pane(0) == without.copy(ins.box()) && ins.pane(1) == with.copy(ins.box()));
        CHECK(near(ins.rms(), rmsChange(without.copy(ins.box()), with.copy(ins.box()))) && ins.rms() > 0);
    }
    CHECK(widths[0] >= widths[1] && widths[1] > widths[2]);
    ins.pan(-99999, 99999);
    CHECK(ins.box().x() == 0 && ins.box().bottom() == 179);
    ins.setDifference(true);
    CHECK(ins.pane(1) == amplifiedDifference(without.copy(ins.box()), with.copy(ins.box())));
    CHECK(ins.property("kind").toString().contains("Full-resolution photo   /   240 × 180"));

    // Video (no full still): the preview frame with its exposure index; Grain 0 changes nothing.
    v.setSource(toRgb8(proxy), grade.with("Grain", 0), 107, 240);
    v.inspectGrain();
    waitFor([&] { return ins.ready(); });
    CHECK(ins.full(0).size() == QSize(120, 90) && ins.rms() == 0);
    CHECK(ins.property("kind").toString().startsWith("Video preview   /   Frame 107"));
    CHECK(ins.property("note").toString().startsWith("Grain is zero"));
    std::puts("  inspector equals the export crop");
}

static void preview(const Settings& grade) {
    const Image proxy = fromQImage(QImage(LUMEN_SOURCE_DIR "/Test_chart.png").copy(400, 200, 160, 120));
    Viewer v;
    v.setViewport({800, 400});
    v.setSource(toRgb8(proxy), grade, 0, 640);
    CHECK(v.imageSize() == QSize(640, 480) && v.fit() && near(v.zoom(), 400. / 480));
    // Latest only: three edits in a row show the last one; the original carries the input transform.
    const Settings last = grade.with("Input space", 1).with("Grain", 50);
    v.setGrade(grade.with("Grain", 10));
    v.setGrade(grade.with("Grain", 20));
    v.setGrade(last);
    waitFor([&] { return !v.busy(); });
    FrameInfo f;
    f.span = 640;
    CHECK(v.image(false) == toQImage(Graph(renderBackend()).run(proxy, last, f)));
    CHECK(v.image(true) == toQImage(InputSpaceStage().apply(proxy, last, f)) && v.image(true) != toQImage(proxy));
    CHECK(v.histogram() && v.histogram()->total == 160 * 120);
    // 100 %: one image pixel per device pixel; zoom about a point; pan clamps.
    v.setDpr(2);
    v.actualSize();
    CHECK(near(v.zoom(), .5) && !v.fit());
    v.zoomBy(4, 100, 100);
    CHECK(near(v.zoom(), 2));
    v.pan(1e6, 1e6);
    CHECK(near(v.imageRect().x(), 0) && near(v.imageRect().y(), 0));
    v.fitView();
    CHECK(v.fit() && near(v.imageRect().height(), 400));
    v.setViewport({400, 400});  // fit follows the viewport
    CHECK(near(v.imageRect().width(), 400));
    std::puts("  preview, latest-only, original and view ok");
}

static void zoomDetail(const Settings& grade) {
    const auto crop = QImage(LUMEN_SOURCE_DIR "/Test_chart.png").copy(200, 100, 321, 241);
    const Image proxy = fromQImage(crop.scaled(80, 60)), full = fromQImage(crop);
    Viewer v;
    v.setViewport({80, 60});
    v.setSource(toRgb8(proxy), grade, 0, 321, toRgb8(full));
    waitFor([&] { return !v.busy(); });
    CHECK(v.fit() && v.proxyPreview() && v.imageSize() == crop.size());
    v.pan(10, 10);
    CHECK(v.fit());
    v.actualSize();
    waitFor([&] { return !v.busy(); });
    FrameInfo f;
    f.span = 321;
    CHECK(!v.proxyPreview() && v.image(true) == toQImage(InputSpaceStage().apply(full, grade, f)));
    CHECK(v.image(false) == toQImage(Graph(renderBackend()).run(full, grade, f)));
    const int generation = v.generation();
    const QPointF anchor(14, 32);
    const auto pixel = [&] { return (anchor - v.imageRect().topLeft()) / v.zoom(); };
    const QPointF before = pixel();
    v.setCompare(Viewer::Split);
    v.zoomBy(2, anchor.x(), anchor.y());
    CHECK((before - pixel()).manhattanLength() < 1e-8);
    v.pan(-13, -18);
    CHECK(!v.busy() && v.generation() == generation && v.compare() == Viewer::Split);
    v.setDpr(2);
    CHECK(near(v.zoom(), 1));  // 200% on the new screen
    v.zoomBy(1e20, 40, 30);
    CHECK(near(v.zoom(), 16));
    v.zoomBy(0, 40, 30);
    CHECK(near(v.zoom(), 16));
    v.fitView();
    waitFor([&] { return !v.busy(); });
    CHECK(v.fit() && v.proxyPreview() && v.image(false).size() == QSize(80, 60));
    // A source change must discard a pending full-size pair.
    v.actualSize();
    v.setSource(toRgb8(proxy), grade, 1, 320);
    waitFor([&] { return !v.busy(); });
    CHECK(v.fit() && v.imageSize() == QSize(320, 240) && v.image(true).size() == QSize(80, 60));
    std::puts("  photo detail, proxy, DPI and zoom limits ok");
}

static void qml(const Settings& grade) {
    QQmlApplicationEngine engine;
    auto* viewer = new Viewer(&engine);
    engine.rootContext()->setContextProperty("viewer", viewer);
    engine.addImageProvider("viewer", new ViewerImages(viewer));
    const QImage chart = QImage(LUMEN_SOURCE_DIR "/Test_chart.png").copy(300, 200, 400, 300);
    viewer->setSource(bytesOf(chart.scaled(200, 150)), grade, 0, 400, bytesOf(chart));
    engine.loadData(R"(import QtQuick
import QtQuick.Controls.Basic
import Lumen
ApplicationWindow { width: 1000; height: 700; visible: true
  ViewerCanvas { objectName: "canvas"; anchors.fill: parent }
  ScopePanel { objectName: "scope"; width: 340; anchors.right: parent.right; anchors.top: parent.top; shown: true } })");
    CHECK(engine.rootObjects().size() == 1);
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects()[0]);
    // Repeater delegates are visual children only, so search the item tree as well.
    std::function<QObject*(QQuickItem*, const QString&)> inTree = [&](QQuickItem* item, const QString& name) -> QObject* {
        if (item->objectName() == name) return item;
        for (QQuickItem* c : item->childItems())
            if (QObject* o = inTree(c, name)) return o;
        return nullptr;
    };
    auto find = [&](const char* name) {
        QObject* o = window->findChild<QObject*>(name);
        if (!o) o = inTree(window->contentItem(), name);
        if (!o) std::fprintf(stderr, "missing %s\n", name);
        CHECK(o);
        return o;
    };
    auto click = [&](const char* name) { CHECK(QMetaObject::invokeMethod(find(name), "click")); };
    waitFor([&] { return viewer->generation() > 0 && !viewer->busy(); });
    auto* area = qobject_cast<QQuickItem*>(find("area"));
    CHECK(viewer->viewport() == QSizeF(area->width(), area->height()) && viewer->fit());
    auto* graded = qobject_cast<QQuickItem*>(find("graded"));
    waitFor([&] { return graded->property("status").toInt() == 1; });
    CHECK(near(graded->width(), viewer->imageRect().width()));

    click("actual");
    CHECK(!viewer->fit() && near(viewer->zoom(), 1 / viewer->property("dpr").toDouble()));
    CHECK(find("zoomLabel")->property("text").toString() == "100%");
    waitFor([&] { return !viewer->busy(); });
    CHECK(viewer->image(false).size() == chart.size());
    click("zoomIn");
    click("zoomIn");
    CHECK(find("zoomLabel")->property("text").toString() == "200%");
    click("zoomOut");
    CHECK(find("zoomLabel")->property("text").toString() == "141%");
    click("fit");
    waitFor([&] { return !viewer->busy(); });
    CHECK(viewer->fit() && viewer->proxyPreview());

    // Split: left of the divider shows the original, right of it the graded image.
    QCoreApplication::processEvents();
    const QImage plain = window->grabWindow();
    viewer->setCompare(2);  // the top bar's Before / After (the shell test drives the button)
    QCoreApplication::processEvents();
    CHECK(viewer->compare() == 2 && find("divider")->property("visible").toBool());
    waitFor([&] { return find("original")->property("status").toInt() == 1; });
    const QImage split = window->grabWindow();
    const QPointF mid = area->mapToScene({area->width() / 2, area->height() / 2});
    int leftDiffer = 0, rightDiffer = 0;
    for (int dy = -60; dy <= 60; dy += 6)
        for (int dx = 20; dx <= 120; dx += 10) {
            const int y = int(mid.y()) + dy;
            leftDiffer += split.pixel(int(mid.x()) - dx, y) != plain.pixel(int(mid.x()) - dx, y);
            rightDiffer += split.pixel(int(mid.x()) + dx, y) != plain.pixel(int(mid.x()) + dx, y);
        }
    CHECK(leftDiffer > 20 && rightDiffer == 0);
    viewer->setSplit(.25);
    CHECK(near(find("divider")->property("x").toDouble(), area->width() * .25 - 1));
    viewer->setCompare(1);
    CHECK(viewer->compare() == 1 && viewer->histogram()->total == 200 * 150);

    // Histogram: channel and log buttons drive the scope; the readout is the backend's text.
    click("channelG");
    CHECK(viewer->channel() == 1 && viewer->scope()[0].toList().isEmpty());
    click("log");
    CHECK(viewer->log());
    CHECK(find("readout")->property("text").toString() == viewer->readout());
    CHECK(viewer->readout().startsWith("G &nbsp;"));
    viewer->setLevel(128);
    CHECK(find("readout")->property("text").toString().startsWith("Level 128"));
    click("fold");
    CHECK(!find("plot")->property("visible").toBool());

    // Inspector dialog: opens, renders, panes show the crop at the chosen zoom.
    click("inspect");
    auto* ins = viewer->inspector();
    CHECK(find("inspector")->property("opened").toBool() || find("inspector")->property("visible").toBool());
    waitFor([&] { return ins->ready(); });
    find("zoom")->setProperty("currentIndex", 2);
    QMetaObject::invokeMethod(find("zoom"), "activated", Q_ARG(int, 2));
    CHECK(ins->zoomIndex() == 2);
    auto* pane = qobject_cast<QQuickItem*>(find("pane1"));
    waitFor([&] { return pane->property("status").toInt() == 1 && pane->property("sourceSize").toSize() == ins->box().size(); });
    CHECK(near(pane->width(), ins->box().width() * 4 / ins->property("dpr").toDouble()));
    click("difference");
    CHECK(ins->difference() && find("rightTitle")->property("text").toString().startsWith("Difference"));
    std::puts("  QML canvas, scope and inspector driven offscreen");
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    QFile f("tests/ref/viewer/viewer.json");
    CHECK(f.open(QIODevice::ReadOnly));
    const QJsonObject ref = QJsonDocument::fromJson(f.readAll()).object();
    zoomMaths();
    scopesVs10(ref);
    inspectorVs10(ref);
    const Settings grade = demoGrade();
    preview(grade);
    zoomDetail(grade);
    inspectorEqualsExport(grade);
    qml(grade);
    std::puts("PASS viewer");
}
