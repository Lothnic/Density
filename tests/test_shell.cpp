// Offscreen test of the shell (Main.qml + Desk): every 1.0 shortcut, Tab outside and inside text
// fields, compare, undo/redo, open by drop, save and reopen, relink with a mismatch, and the
// recovery prompt (restore, and a failed restore that keeps the snapshot).
#include <QAbstractItemModel>
#include <QDir>
#include <QImage>
#include <QMimeData>
#include <QQmlContext>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <fstream>
#include "app.h"
#include "check.h"
#include "desk.h"

static QQuickWindow* window;

static QObject* find(const char* name) {
    QObject* o = window->findChild<QObject*>(name);
    if (!o) std::fprintf(stderr, "missing %s\n", name);
    CHECK(o);
    return o;
}
static bool shown(const char* name) { return find(name)->property("visible").toBool(); }
static QQuickItem* row(QQuickItem* root, const QString& name) {  // a repeater's row: only in the visual tree
    if (root->objectName() == name) return root;
    for (QQuickItem* c : root->childItems())
        if (QQuickItem* hit = row(c, name)) return hit;
    return nullptr;
}
static void settle() {
    for (int i = 0; i < 10; ++i) QTest::qWait(20);
}
static void key(Qt::Key k, Qt::KeyboardModifiers m = Qt::NoModifier) {
    QTest::keyClick(window, k, m);
    settle();
}
static void answer(const char* name, const char* method) {  // accept/reject a prompt or dialog
    CHECK(QMetaObject::invokeMethod(find(name), method));
    settle();
    // A file dialog is its own window here; offscreen has no window manager to hand focus back.
    if (QGuiApplication::focusWindow() != window) {
        window->requestActivate();
        CHECK(QTest::qWaitForWindowActive(window));
    }
}
static QString warningText() { return find("warning")->property("text").toString(); }
static void write(const QString& path, const std::string& text) { std::ofstream(path.toStdString()) << text; }

int main(int argc, char** argv) {
    QTemporaryDir tmp;
    qputenv("LUMEN_RECOVERY_DIR", tmp.filePath("recovery").toUtf8());
    qputenv("LUMEN_AUTOSAVE", "0");
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    QQmlApplicationEngine engine;
    Desk* desk = setupEngine(engine);
    engine.loadFromModule("Lumen", "Main");
    CHECK(engine.rootObjects().size() == 1);
    window = qobject_cast<QQuickWindow*>(engine.rootObjects()[0]);
    CHECK(window);
    window->requestActivate();
    CHECK(QTest::qWaitForWindowExposed(window) && QTest::qWaitForWindowActive(window));
    settle();
    const QString chart = QDir(LUMEN_SOURCE_DIR).filePath("Test_chart.png");

    // Startup state: Film Lab, no media, status texts as 1.0.
    CHECK(desk->workspace() == 2 && find("workspaces")->property("currentIndex").toInt() == 2);
    CHECK(find("projectName")->property("text").toString() == "Untitled");
    CHECK(find("status")->property("text").toString() == "LOCAL   /   Originals stay untouched");
    CHECK(find("playbackRate")->property("text").toString() == "Still");
    CHECK(find("colourSpace")->property("text").toString() == QString::fromUtf8("sRGB  →  sRGB"));
    CHECK(!find("renderer")->property("text").toString().isEmpty());
    CHECK(!find("undo")->property("enabled").toBool() && !find("redo")->property("enabled").toBool());

    // The welcome card and shortcut must open the same non-blocking picker.
    auto* open = qobject_cast<QQuickItem*>(find("emptyOpen"));
    CHECK(open && open->isVisible());
    // Held down, the button must not grow: 2.1.2 and earlier grew every layout pass, which froze on Wayland.
    const double resting = open->height();
    QTest::mousePress(window, Qt::LeftButton, {}, open->mapToScene(open->boundingRect().center()).toPoint());
    QTest::qWait(300);
    CHECK(open->property("down").toBool() && open->height() == resting);
    QTest::mouseRelease(window, Qt::LeftButton, {}, QPoint(2, 2));  // outside: no click
    CHECK(!shown("openDialog"));
    QTest::mouseClick(window, Qt::LeftButton, {}, open->mapToScene(open->boundingRect().center()).toPoint());
    CHECK(QTest::qWaitFor([] { return shown("openDialog"); }, 3000));
    answer("openDialog", "reject");
    CHECK(!shown("openDialog") && !desk->opening() && !desk->hasMedia());

    // Ctrl+L: Library. Tabs, stack and desk agree both ways.
    key(Qt::Key_L, Qt::ControlModifier);
    CHECK(desk->workspace() == 0 && find("workspaces")->property("currentIndex").toInt() == 0);
    CHECK(find("workspaceStack")->property("currentIndex").toInt() == 0);
    // Ctrl+PgDown / Ctrl+Tab and Ctrl+PgUp step through the workspaces, wrapping.
    key(Qt::Key_PageDown, Qt::ControlModifier);
    CHECK(desk->workspace() == 1);
    key(Qt::Key_Tab, Qt::ControlModifier);
    CHECK(desk->workspace() == 2);
    key(Qt::Key_PageUp, Qt::ControlModifier);
    key(Qt::Key_PageUp, Qt::ControlModifier);
    key(Qt::Key_PageUp, Qt::ControlModifier);
    CHECK(desk->workspace() == 5 && find("workspaces")->property("currentIndex").toInt() == 5);
    find("workspaces")->setProperty("currentIndex", 4);
    CHECK(desk->workspace() == 4 && find("workspaceStack")->property("currentIndex").toInt() == 4);
    CHECK(!window->findChild<QObject*>("bottomPanel"));  // no empty filmstrip band: 1.0 has none
    desk->setWorkspace(3);
    CHECK(find("workspaces")->property("currentIndex").toInt() == 3);

    // Ctrl+S and Ctrl+E without media: 1.0's warning, no dialog.
    key(Qt::Key_S, Qt::ControlModifier);
    CHECK(shown("warning") && warningText() == "Open media first" && !shown("saveDialog"));
    answer("warning", "accept");
    CHECK(!shown("warning"));
    key(Qt::Key_E, Qt::ControlModifier);
    CHECK(shown("warning") && warningText() == "Open media first" && desk->workspace() == 3);
    answer("warning", "accept");

    // Ctrl+O: the open dialog.
    key(Qt::Key_O, Qt::ControlModifier);
    CHECK(shown("openDialog"));
    answer("openDialog", "reject");
    CHECK(!shown("openDialog"));

    // Drop a file on the canvas: it opens.
    {
        auto* canvas = qobject_cast<QQuickItem*>(find("canvas"));
        const QPoint at = canvas->mapToScene(QPointF(canvas->width() / 2, canvas->height() / 2)).toPoint();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(chart)});
        QDragEnterEvent enter(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &enter);
        QDragMoveEvent move(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &move);
        QDropEvent drop(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &drop);
        CHECK(desk->opening());
        CHECK(QTest::qWaitFor([desk] { return !desk->opening(); }, 15000));
        settle();
    }
    CHECK(desk->hasMedia() && QFileInfo(desk->mediaPath()) == QFileInfo(chart));
    CHECK(find("projectName")->property("text").toString() == "Test_chart.png");
    CHECK(find("resolution")->property("text").toString() == QString::fromUtf8("1600 × 1100"));
    CHECK(find("playbackRate")->property("text").toString() == "Still");
    // The opened media reaches the viewer: 1.0's 1300 x 950 still thumbnail, full size as the span.
    auto* viewer = engine.rootContext()->contextProperty("viewer").value<Viewer*>();
    for (int i = 0; i < 500 && (viewer->busy() || viewer->image(false).size() != QSize(1300, 894)); ++i) QTest::qWait(10);
    CHECK(viewer->image(false).size() == QSize(1300, 894) && viewer->imageSize() == QSize(1600, 1100));
    // A failed background open must keep the current photo usable.
    desk->openMedia(QUrl::fromLocalFile(tmp.filePath("missing.png")));
    CHECK(desk->opening() && desk->status().contains("missing.png"));
    CHECK(QTest::qWaitFor([desk] { return !desk->opening() && shown("warning"); }, 10000));
    CHECK(QFileInfo(desk->mediaPath()) == QFileInfo(chart));
    answer("warning", "accept");

    // Library, Microscope and Deliver cover the viewer: a double-click on them leaves its view alone.
    for (int ws : {0, 4, 5}) {
        desk->setWorkspace(ws);
        settle();
        auto* canvas = qobject_cast<QQuickItem*>(find("canvas"));
        QTest::mouseDClick(window, Qt::LeftButton, {}, canvas->mapToScene(QPointF(3, canvas->height() / 2)).toPoint());
        settle();
        CHECK(viewer->fit());
    }
    desk->setWorkspace(3);
    settle();

    // B toggles the original; the Before / After button toggles the split view (holding it shows the
    // original while held).
    key(Qt::Key_B);
    CHECK(desk->compare() == 1 && find("compare")->property("checked").toBool());
    CHECK(viewer->compare() == 1);  // one compare state: the viewer shows the original
    key(Qt::Key_B);
    CHECK(desk->compare() == 0 && !find("compare")->property("checked").toBool());
    answer("compare", "click");
    CHECK(desk->compare() == 2 && find("compare")->property("checked").toBool());
    answer("compare", "click");
    CHECK(desk->compare() == 0);
    answer("compare", "pressAndHold");
    CHECK(desk->compare() == 1);
    answer("compare", "released");
    CHECK(desk->compare() == 0);
    answer("compare", "click");
    key(Qt::Key_B);
    CHECK(desk->compare() == 1);
    key(Qt::Key_B);

    // Undo/redo (Ctrl+Z, Ctrl+Shift+Z), one step per edit; a new edit clears redo.
    const int grain = desk->value("Grain");
    desk->setValue("Grain", grain + 7);
    desk->setValue("Nope", 3);  // not a control: ignored
    CHECK(find("undo")->property("enabled").toBool() && !find("redo")->property("enabled").toBool());
    key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(desk->value("Grain") == grain && desk->canRedo() && !desk->canUndo());
    key(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(desk->value("Grain") == grain + 7 && !desk->canRedo() && desk->canUndo());

    // Tab collapses both sidebars, and brings them back.
    CHECK(shown("leftSidebar") && shown("workspaceStack"));
    key(Qt::Key_Tab);
    CHECK(window->property("collapsed").toBool() && !shown("leftSidebar") && !shown("workspaceStack"));
    key(Qt::Key_Tab);
    CHECK(!window->property("collapsed").toBool() && shown("leftSidebar"));
    // Undo says what it undid.
    desk->undo();
    CHECK(shown("toast") && find("toast")->property("text").toString().startsWith("Undid Grain: "));
    desk->redo();
    // F6 reaches the panels; inside one Tab moves on instead of hiding it; Escape and a third F6 leave.
    {
        const auto inside = [&](const char* panel) {
            auto* p = qobject_cast<QQuickItem*>(find(panel));
            return window->activeFocusItem() && p->isAncestorOf(window->activeFocusItem());
        };
        key(Qt::Key_F6);
        CHECK(inside("leftSidebar"));
        const QQuickItem* first = window->activeFocusItem();
        key(Qt::Key_Tab);
        CHECK(inside("leftSidebar") && window->activeFocusItem() != first && !window->property("collapsed").toBool());
        key(Qt::Key_F6);
        CHECK(inside("workspaceStack"));
        key(Qt::Key_Tab);
        CHECK(inside("workspaceStack") && !window->property("collapsed").toBool());
        key(Qt::Key_F6);
        CHECK(!inside("workspaceStack") && !inside("leftSidebar"));
        key(Qt::Key_F6);
        key(Qt::Key_Escape);
        CHECK(!inside("leftSidebar"));
        desk->setWorkspace(1);
        settle();
        desk->setValue("Contrast", 20);
        auto* slider = row(row(window->contentItem(), "control:Contrast"), "slider");
        CHECK(slider);
        slider->forceActiveFocus(Qt::TabFocusReason);
        key(Qt::Key_Right, Qt::ShiftModifier);
        CHECK(desk->value("Contrast") == 30);
        key(Qt::Key_Delete);
        CHECK(desk->value("Contrast") == 0);
        key(Qt::Key_Escape);
        for (int i = 0; i < 3; ++i) desk->undo();
        desk->setWorkspace(2);
        settle();
        key(Qt::Key_F1);
        CHECK(shown("shortcuts"));
        key(Qt::Key_Escape);
        CHECK(!shown("shortcuts"));
    }
    // In a text field Tab moves focus instead, and B types rather than toggling compare.
    {
        QQmlComponent c(&engine);
        c.setData("import QtQuick; import QtQuick.Controls.Basic; Column { TextField { objectName: 'a' } TextField { objectName: 'b' } }", {});
        auto* fields = qobject_cast<QQuickItem*>(c.create());
        CHECK(fields);
        fields->setParentItem(window->contentItem());
        auto* a = fields->findChild<QQuickItem*>("a");
        a->forceActiveFocus();
        settle();
        CHECK(a->hasActiveFocus());
        key(Qt::Key_B);
        CHECK(desk->compare() == 0 && a->property("text").toString() == "b");
        key(Qt::Key_Tab);
        CHECK(!window->property("collapsed").toBool() && !a->hasActiveFocus());
        CHECK(fields->findChild<QQuickItem*>("b")->hasActiveFocus());
        delete fields;
        settle();
    }

    // At its minimum width nothing in the centre column hides under the adjustments, and the
    // status texts keep their width; collapsed, the minimum drops by both sidebars.
    {
        const int before = window->width(), workspace = desk->workspace();
        desk->setWorkspace(1);
        window->setWidth(window->minimumWidth());
        settle();
        std::printf("  minimum width %d, collapsed ", window->minimumWidth());
        auto right = [](QObject* o) {
            auto* i = qobject_cast<QQuickItem*>(o);
            return i->mapToScene({i->width(), 0}).x();
        };
        auto* stack = qobject_cast<QQuickItem*>(find("workspaceStack"));
        auto* transportBar = qobject_cast<QQuickItem*>(find("transport"));
        CHECK(window->width() == window->minimumWidth() && stack->isVisible());
        CHECK(right(find("inspect")) <= stack->mapToScene({0, 0}).x());
        CHECK(transportBar->width() >= transportBar->implicitWidth());
        auto* renderer = qobject_cast<QQuickItem*>(find("renderer"));
        CHECK(renderer->width() >= renderer->implicitWidth() && right(renderer) <= window->width());
        CHECK(find("projectName")->property("width").toDouble() >= 100);
        key(Qt::Key_Tab);
        std::printf("%d\n", window->minimumWidth());
        CHECK(window->minimumWidth() < 960 + 300);
        key(Qt::Key_Tab);
        window->setWidth(before);
        desk->setWorkspace(workspace);
        settle();
    }

    // Ctrl+E with media: Deliver and the export request.
    int exports = 0;
    QObject::connect(desk, &Desk::exportRequested, [&] { ++exports; });
    key(Qt::Key_E, Qt::ControlModifier);
    CHECK(exports == 1 && desk->workspace() == 5 && !shown("warning"));
    // The Deliver workspace is the real one: the media, the edit, an export that runs.
    {
        CHECK(shown("deliver") && shown("deliverFilm") && shown("format") && shown("export"));
        auto* model = find("deliver")->property("model").value<QObject*>();
        CHECK(model && model->property("source").toString() == desk->mediaPath() && model->property("still").toBool());
        QString message;
        const QString out = tmp.filePath("export.png");
        CHECK(QMetaObject::invokeMethod(model, "enqueue", Q_RETURN_ARG(QString, message), Q_ARG(QString, out)));
        CHECK(message.isEmpty());
        auto* queue = model->property("queue").value<QObject*>();
        for (int i = 0; i < 3000 && (queue->property("running").toBool() || !QFileInfo::exists(out)); ++i) QTest::qWait(10);
        CHECK(QFileInfo::exists(out) && QImage(out).size() == QSize(1600, 1100));
    }
    // Each workspace's sidebar lists its modules in order, starting on 1.0's page (shell.PAGES): Deliver on Prints, Motion on Texture.
    auto above = [](const char* panel, const char* first, const char* second) {
        auto* p = find(panel);
        auto* a = p->findChild<QQuickItem*>(first);
        auto* b = p->findChild<QQuickItem*>(second);
        CHECK(a && b && a->isVisible() && b->isVisible());
        const double gap = b->mapToScene({0, 0}).y() - a->mapToScene({0, a->height()}).y();
        return gap >= 0 && gap <= 11;  // next in line, the hidden modules leave no space
    };
    CHECK(above("deliverFilm", "module:Prints", "module:Stock"));
    desk->setWorkspace(3);
    settle();
    CHECK(above("motionGrade", "module:Texture", "module:Light"));
    CHECK(above("motionGrade", "module:Light", "module:Color") && above("motionGrade", "module:Color", "module:Optics"));
    // Ctrl+L: the Library workspace; the recipe browser applies a recipe as one undo step.
    key(Qt::Key_L, Qt::ControlModifier);
    CHECK(shown("library") && !shown("deliver") && shown("folders"));
    CHECK(find("recipeName")->property("width").toDouble() >= 200);  // a name fits in the 260 px sidebar
    {
        auto* recipes = find("leftSidebar")->property("model").value<QAbstractItemModel*>();
        CHECK(recipes && recipes->rowCount() > 0);
        const QVariantMap before = recipes->property("grade").toMap();
        bool ok = false;
        CHECK(QMetaObject::invokeMethod(recipes, "apply", Q_RETURN_ARG(bool, ok), Q_ARG(int, 0)) && ok);
        settle();
        CHECK(recipes->property("grade").toMap() != before);
        key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(recipes->property("grade").toMap() == before);
    }

    // Ctrl+S opens the save dialog; saving adds .lumen and names the project.
    key(Qt::Key_S, Qt::ControlModifier);
    CHECK(shown("saveDialog"));
    answer("saveDialog", "reject");
    QFile::link(chart, tmp.filePath("link.lumen"));  // an edit path that resolves to the media itself
    desk->save(QUrl::fromLocalFile(tmp.filePath("link.lumen")));
    CHECK(shown("warning") && warningText() == "Choose a separate edit file");
    answer("warning", "accept");
    const QString edit = tmp.filePath("edit.lumen");
    desk->save(QUrl::fromLocalFile(tmp.filePath("edit")));
    CHECK(QFileInfo::exists(edit) && QFileInfo(desk->projectPath()) == QFileInfo(edit));
    CHECK(find("projectName")->property("text").toString() == "edit");
    CHECK(find("status")->property("text").toString() == "Saved edit  /  edit.lumen");

    // Reopen: the saved grade comes back, history starts empty.
    desk->setValue("Grain", grain + 9);
    desk->open(QUrl::fromLocalFile(edit));
    CHECK(desk->value("Grain") == grain + 7 && !desk->canUndo() && !shown("warning"));

    // An edit whose media is missing: prompt, locate, fingerprint mismatch, use anyway.
    const QString moved = tmp.filePath("moved.lumen");
    write(moved, R"({"version": 5, "stock_id": "", "settings": {"Grain": 12}, "range": [0, 0],
        "media": {"relative": "gone.png", "absolute": "/nonexistent/gone.png", "size": 1, "sha256": "00"}})");
    desk->open(QUrl::fromLocalFile(moved));
    CHECK(shown("relinkPrompt") && find("relinkPrompt")->property("text").toString().contains("/nonexistent/gone.png"));
    answer("relinkPrompt", "accept");
    CHECK(shown("locateDialog") && find("locateDialog")->property("title").toString() == "Locate gone.png");
    // The dialog's choice cannot be set from outside; pick the file as its onAccepted would.
    desk->relink(QUrl::fromLocalFile(chart));
    CHECK(shown("mismatchPrompt"));
    answer("mismatchPrompt", "accept");
    answer("locateDialog", "reject");  // closing it afterwards cancels nothing
    CHECK(desk->value("Grain") == 12 && QFileInfo(desk->projectPath()) == QFileInfo(moved));
    // Declining the prompt leaves the desk as it was.
    desk->open(QUrl::fromLocalFile(edit));
    desk->open(QUrl::fromLocalFile(moved));
    answer("relinkPrompt", "reject");
    CHECK(desk->value("Grain") == grain + 7 && QFileInfo(desk->projectPath()) == QFileInfo(edit));

    // A bad edit file: 1.0's message.
    write(tmp.filePath("bad.lumen"), R"({"version": 9})");
    desk->open(QUrl::fromLocalFile(tmp.filePath("bad.lumen")));
    CHECK(shown("warning") && warningText() == "Unsupported project version");
    answer("warning", "accept");

    // Recovery on launch: the prompt restores the snapshot and its project path.
    QDir().mkpath(tmp.filePath("recovery"));
    const QString snap = tmp.filePath("recovery/01700000000000000001.lumen");
    write(snap, R"({"version": 5, "stock_id": "", "settings": {"Grain": 21}, "range": [0, 0], "keyframes": {},
        "media": {"relative": null, "absolute": ")" + chart.toStdString() + R"("}, "project": "/edits/original.lumen"})");
    desk->start({});
    CHECK(desk->recoveryPending() && shown("recoveryPrompt"));
    answer("recoveryPrompt", "accept");
    CHECK(!desk->recoveryPending() && desk->value("Grain") == 21 && desk->projectPath() == "/edits/original.lumen");
    CHECK(QFileInfo::exists(tmp.filePath("recovery/handled")));
    desk->start({});
    CHECK(!desk->recoveryPending());  // handled: not offered again

    // A restore that fails (media gone, locate declined) keeps the snapshot aside and says where.
    const QString lost = tmp.filePath("recovery/01700000000000000002.lumen");
    write(lost, R"({"version": 5, "stock_id": "", "settings": {}, "range": [0, 0], "keyframes": {},
        "media": {"relative": null, "absolute": "/nonexistent/gone.png"}})");
    desk->start(edit);  // the command-line file waits for the answer
    CHECK(shown("recoveryPrompt"));
    answer("recoveryPrompt", "accept");
    answer("relinkPrompt", "reject");
    CHECK(QFileInfo::exists(tmp.filePath("recovery/kept-01700000000000000002.lumen")) && !QFileInfo::exists(lost));
    CHECK(shown("warning") && warningText().contains("kept-01700000000000000002.lumen"));
    answer("warning", "accept");
    // Declined: the command-line file opens instead.
    write(tmp.filePath("recovery/01700000000000000003.lumen"), "{}");
    desk->open(QUrl::fromLocalFile(moved));
    answer("relinkPrompt", "reject");
    desk->start(edit);
    answer("recoveryPrompt", "reject");
    CHECK(QFileInfo(desk->projectPath()) == QFileInfo(edit));

    // Test chart (File menu): the Gold demo grade, one undo step.
    desk->demo();
    CHECK(desk->value("Physical") == 1 && desk->value("Seed") == 42 && desk->value("Stock") > 0 && desk->canUndo());
    CHECK(find("renderer")->property("text").toString().size() > 0);

    // The histogram sits folded at the top of the right panel.
    CHECK(!window->property("histogram").toBool());
    answer("fold", "click");
    CHECK(window->property("histogram").toBool());
    std::puts("PASS shell");
}
