// Offscreen test of the Develop and Film Lab panels (app/qml/Adjustments.qml) and their backend
// (app/grade.cpp): every control round-trips value -> Settings -> render through its row, bypass
// renders as the defaults, reset and undo, curves by keys, HSL, the stock menu, adding a profile,
// keyframe toggles. Run with QT_QPA_PLATFORM=offscreen.
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <fstream>
#include "app.h"
#include "check.h"
#include "stocks_user.h"

static QQuickItem* inTree(QQuickItem* root, const QString& name) {
    if (root->objectName() == name) return root;
    for (QQuickItem* c : root->childItems())
        if (QQuickItem* hit = inTree(c, name)) return hit;
    return nullptr;
}
// The item tree, then the object tree (a module's "…" menu items live in its menu popup).
static QQuickItem* find(QQuickItem* root, const QString& name) {
    if (QQuickItem* hit = inTree(root, name)) return hit;
    return root->findChild<QQuickItem*>(name);
}

static void call(QObject* o, const char* method) { CHECK(QMetaObject::invokeMethod(o, method)); }

static void key(QQuickItem* item, int k, Qt::KeyboardModifiers m = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, k, m);
    QCoreApplication::sendEvent(item, &press);
}

// A value away from the default inside the range.
static int probe(const Control& c) { return c.initial != c.max ? (c.initial + c.max + 1) / 2 : c.min; }

static void writeCube(const QString& path, float scale) {
    std::ofstream f(path.toStdString());
    f << "LUT_3D_SIZE 2\n";
    for (int b = 0; b < 2; ++b)
        for (int g = 0; g < 2; ++g)
            for (int r = 0; r < 2; ++r) f << r * scale << ' ' << g << ' ' << b << '\n';
}

int main(int argc, char** argv) {
    QTemporaryDir profiles;
    qputenv("LUMEN_PROFILE_DIR", profiles.path().toUtf8());
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");

    // filmlab.parse and panel.refresh text, as 1.0 shows and reads it.
    CHECK(parseEntry("Exposure", "+1.5") == 15 && parseEntry("Exposure", " 99 ") == 30 && !parseEntry("Exposure", "abc"));
    CHECK(parseEntry("Grain ISO", "Auto") == 0 && parseEntry("Grain ISO", "400") == 8 && parseEntry("Mix", "50%") == 50);
    CHECK(parseEntry("Frame border", "1.25×") == 25 && parseEntry("Leak spread", "1.00") == 20);
    CHECK(parseEntry("Push", "0.625") == 2 && parseEntry("Push", "0.875") == 4);  // round half to even
    CHECK(!parseEntry("Exposure", "inf") && !parseEntry("Exposure", "0x10") && !parseEntry("Exposure", ""));
    CHECK(displayValue("Exposure", 0) == "+0.0" && displayValue("Exposure", -5) == "-0.5" && displayValue("Grain ISO", 0) == "Auto");
    CHECK(displayValue("Grain ISO", 8) == "400" && displayValue("Mix", 100) == "100%" && displayValue("Push pull", 2) == "+2");
    CHECK(displayValue("Push pull", -1) == "-1" && displayValue("Push pull", 0) == "0" && displayValue("Frame border", 25) == "1.25×");
    CHECK(displayValue("Illuminant", 65) == "6500" && displayValue("Strength", 20) == "0.500" && displayValue("Tube EV", 3) == "0.30");
    CHECK(displayValue("Leak spread", 20) == "1.00" && displayValue("Grain", 7) == "7" && displayValue("Push", 3) == "0.75");
    for (const Control& c : controls())
        if (!*c.choices)
            for (int v = c.min; v <= c.max; v += std::max(1, (c.max - c.min) / 500))
                CHECK(parseEntry(c.name, displayValue(c.name, v)) == v);

    // userstocks.digest of 1.0 for the same metadata and table.
    {
        UserStockMeta m{"My Test", 200, "negative", 1, "User import", 2};
        std::string raw;
        for (int b = 0; b < 2; ++b)
            for (int g = 0; g < 2; ++g)
                for (int r = 0; r < 2; ++r)
                    for (float v : {float(r), float(g), float(b)}) raw.append(reinterpret_cast<const char*>(&v), 4);
        CHECK(stockDigest(m, raw) == "USER_9939ef9609ebdad4361d08427c7f37e898867748c017a9ae5a47c8123a8fe906");
        m = {"Ünï", 400, "mono", .35, "Scan · roll 7", 2, "Calibrated", "measurement"};
        CHECK(stockDigest(validateMeta(m), raw) == "USER_4b81ea8d6f51e0ae0e8f3c91f057876579f4ea2a9182abedc937045765cd6569");
    }

    QQmlApplicationEngine engine;
    setupEngine(engine);
    engine.loadFromModule("Lumen", "Main");
    CHECK(engine.rootObjects().size() == 1);
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects()[0]);
    auto* grade = qobject_cast<GradeModel*>(engine.rootContext()->contextProperty("grade").value<QObject*>());
    CHECK(window && grade);
    QQuickItem* develop = find(window->contentItem(), "develop");
    QQuickItem* filmLab = find(window->contentItem(), "filmLab");
    CHECK(develop && filmLab);
    // Pages are built on their first visit, with only their own modules.
    CHECK(find(filmLab, "module:Stock") && !find(filmLab, "module:Light") && !find(develop, "module:Light"));
    window->findChild<QObject*>("workspaces")->setProperty("currentIndex", 1);
    CHECK(find(develop, "module:Light") && !find(develop, "module:Stock"));
    window->findChild<QObject*>("workspaces")->setProperty("currentIndex", 2);
    QObject* undo = window->findChild<QObject*>("undo");
    QObject* redo = window->findChild<QObject*>("redo");
    CHECK(undo && redo);
    const auto resetAll = [&] { call(find(develop, "resetAll"), "clicked"); };

    // Starts as 1.0's demo grade (main.Desk.demo); "Reset all" is the Clean look.
    CHECK(grade->presetName() == "Harvest 200" && grade->settings().integer("Physical") == 1 && !grade->canUndo());
    resetAll();
    CHECK(grade->settings().isDefault() && grade->presetName() == "Clean" && grade->canUndo());

    const QImage chart(LUMEN_SOURCE_DIR "/Test_chart.png");
    const Image input = fromQImage(chart.scaled(32, 22));
    Graph graph;
    const auto render = [&](const Settings& s) { return graph.run(input, withStock(s, grade->stocks()), FrameInfo{}).data; };
    const auto gold = [&] {
        for (size_t i = 0; i < grade->stocks().size(); ++i)
            if (grade->stocks()[i].key == "GOLD_200") return int(i) + 1;
        return 0;
    }();

    // Every control: its row sets the value through the menu or the typed entry, Settings holds it,
    // nothing else changes, and the render equals the render of that Settings built directly.
    grade->setVideo(true);
    grade->setTime(.5);
    int rows = 0;
    for (const Control& c : controls()) {
        const std::string name = c.name;
        if (std::string(c.panel) == "Curves" || std::string(c.panel) == "Film Lab") continue;  // curve editor, module headers
        if (name == "Stock" || name == "Roll" || name == "Lab correction") continue;            // stock menu, buttons below
        QQuickItem* row = find(develop, QString("control:") + c.name);
        if (!row) row = find(filmLab, QString("control:") + c.name);
        if (!row) std::printf("no row for %s\n", c.name);
        CHECK(row);
        ++rows;
        resetAll();
        const int v = probe(c);
        if (*c.choices) {
            QQuickItem* menu = find(row, "menu");
            CHECK(QMetaObject::invokeMethod(menu, "activated", Q_ARG(int, v)));
            CHECK(menu->property("currentIndex").toInt() == grade->menuIndex(c.name));
        } else {
            QQuickItem* entry = find(row, "entry");
            entry->setProperty("text", QString::fromStdString(displayValue(name, v)));
            call(entry, "editingFinished");
            CHECK(entry->property("text").toString().toStdString() == displayValue(name, v));
            CHECK(find(row, "slider")->property("value").toInt() == v);
        }
        std::map<std::string, double> expected{{name, v}};
        if (name == "Renderer" && v == 1)  // main.Desk.choice: the physical renderer brings its stock
            expected.insert({{"Stock", gold}, {"Grain", 32}, {"Size", 4}, {"Halation", 15}, {"Mix", 100}});
        const Settings want(expected);
        for (const Control& k : controls()) CHECK(grade->settings().number(k.name) == want.number(k.name));
        CHECK(render(grade->settings()) == render(want));
        if (keyable(name)) {  // keyframe toggle at the playhead
            QQuickItem* toggle = find(row, "key");
            call(toggle, "clicked");
            CHECK(grade->keyState(c.name) == 2 && (grade->keyframes().at(name) == Track{{.5, v, Easing::Linear}}));
            call(toggle, "clicked");
            CHECK(grade->keyState(c.name) == 0 && grade->keyframes().empty());
        }
    }
    CHECK(rows == int(controls().size()) - 12 - 8 - 3);
    grade->setVideo(false);

    // A slider drag records one undo step; the typed entry ignores text that is not a number.
    resetAll();
    {
        QQuickItem* row = find(develop, "control:Grain");
        QQuickItem* slider = find(row, "slider");
        grade->remember();  // Slider.onPressedChanged, then onMoved while pressed
        for (int v : {10, 20, 30}) grade->adjust("Grain", v, true);
        call(undo, "clicked");
        CHECK(grade->settings().integer("Grain") == 0);
        QQuickItem* entry = find(row, "entry");
        entry->setProperty("text", "lots");
        call(entry, "editingFinished");
        CHECK(grade->settings().integer("Grain") == 0 && entry->property("text").toString() == "0");
        slider->setProperty("value", 42);
        call(slider, "moved");
        CHECK(grade->settings().integer("Grain") == 42);
        call(undo, "clicked");
        CHECK(grade->settings().integer("Grain") == 0);
    }

    // Bypass renders the module at its defaults and keeps its settings; reset goes through undo.
    for (const char* module : {"Stock", "Expired", "Diffuse", "Prints", "Light", "Color", "Texture", "Optics"}) {
        resetAll();
        for (const Control& c : controls())
            if (std::string(c.module) == module && !std::string(c.name).starts_with("Bypass ")) grade->adjust(c.name, probe(c));
        if (std::string(module) == "Stock") grade->adjust("Mix", 60);  // probe() puts the stock at intensity 0
        CHECK(render(grade->settings()) != input.data);
        QQuickItem* section = find(std::string(module) == "Stock" || std::string(module) == "Expired" ||
                                           std::string(module) == "Diffuse" || std::string(module) == "Prints"
                                       ? filmLab
                                       : develop,
                                   QString("module:") + module);
        CHECK(section);
        QQuickItem* bypass = find(section, "bypass");
        bypass->setProperty("checked", true);
        call(bypass, "clicked");
        CHECK(grade->value(QString("Bypass ") + module) == 1);
        CHECK(render(grade->settings()) == input.data);  // the default grade renders as the input
        CHECK(render(grade->settings()) == render(Settings()));
        const Settings edited = grade->settings();
        call(find(section, "reset"), "clicked");
        CHECK(grade->settings().isDefault() && !bypass->property("checked").toBool());
        call(undo, "clicked");
        CHECK(grade->settings().numbers() == edited.numbers() && bypass->property("checked").toBool());
        call(redo, "clicked");
        CHECK(grade->settings().isDefault());
    }

    // Tube renderer: only the Stock module stays enabled (1.0 disables the other tabs).
    resetAll();
    grade->choice("Renderer", 2);
    CHECK(!find(develop, "module:Light")->isEnabled() && find(filmLab, "module:Stock")->isEnabled());
    CHECK(find(filmLab, "control:Traps")->isVisible() == find(filmLab, "module:Stock")->isVisible());
    resetAll();
    grade->choice("Output", 1);
    CHECK(grade->shown("group:cinema") && !grade->shown("group:scan"));
    grade->choice("Frame style", 4);
    CHECK(grade->shown("Instant margin") && !grade->shown("Gate leaks"));

    // Curves: arrows select the point and change the level; Shift steps by 10; Delete resets.
    resetAll();
    QQuickItem* pad = find(develop, "curvePad");
    QQuickItem* curves = find(develop, "curves");
    CHECK(pad && curves);
    key(pad, Qt::Key_Up);
    key(pad, Qt::Key_Up, Qt::ShiftModifier);
    CHECK(grade->settings().integer("Curve Master 128") == 11);
    key(pad, Qt::Key_Right);
    key(pad, Qt::Key_Down);
    CHECK(grade->settings().integer("Curve Master 192") == -1);
    key(pad, Qt::Key_Right);  // wraps to the first point
    key(pad, Qt::Key_Up);
    CHECK(grade->settings().integer("Curve Master 64") == 1);
    key(pad, Qt::Key_Delete);
    CHECK(grade->settings().integer("Curve Master 64") == 0);
    key(pad, Qt::Key_Left);
    key(pad, Qt::Key_Left);
    CHECK(find(develop, "curveDetail")->property("text").toString() == "In 128   Out 139   /   Drag or use arrows");
    CHECK(std::abs(grade->curve(0)[128].toDouble() - 139 / 255.) < 1e-6 && grade->curve(0)[0].toDouble() == 0);
    CHECK(QMetaObject::invokeMethod(find(curves, "channel"), "activated", Q_ARG(int, 2)));
    key(pad, Qt::Key_Up);
    CHECK(grade->settings().integer("Curve Green 128") == 1 && grade->settings().integer("Curve Master 128") == 11);
    CHECK(render(grade->settings()) == render(Settings({{"Curve Master 128", 11}, {"Curve Master 192", -1}, {"Curve Green 128", 1}})));
    call(find(curves, "curveReset"), "clicked");
    CHECK(grade->settings().integer("Curve Green 128") == 0 && grade->settings().integer("Curve Master 128") == 11);
    call(undo, "clicked");
    CHECK(grade->settings().integer("Curve Green 128") == 1);
    for (int i = 0; i < 6; ++i) call(undo, "clicked");  // one step per key press
    CHECK(grade->settings().isDefault());

    // HSL: each band shows its three rows; band reset through undo.
    QObject* tabs = window->findChild<QObject*>("workspaces");
    tabs->setProperty("currentIndex", 1);  // Develop
    find(develop, "module:Color")->setProperty("open", true);  // the mixer sits under Colour's "More"
    find(develop, "module:Color")->setProperty("moreOpen", true);
    QQuickItem* hsl = find(develop, "hsl");
    call(find(hsl, "band:Blue"), "clicked");
    CHECK(hsl->property("band").toInt() == 5);
    QQuickItem* blue = find(hsl, "control:Blue Saturation");
    CHECK(blue->isVisible() && !find(hsl, "control:Red Saturation")->isVisible());
    find(blue, "entry")->setProperty("text", "-40");
    call(find(blue, "entry"), "editingFinished");
    CHECK(grade->settings().integer("Blue Saturation") == -40);
    call(find(hsl, "hslReset"), "clicked");
    CHECK(grade->settings().integer("Blue Saturation") == 0);
    call(undo, "clicked");
    CHECK(grade->settings().integer("Blue Saturation") == -40);

    // Stock menu: Clean, built-in stocks with their status, looks, a disabled Custom.
    tabs->setProperty("currentIndex", 2);  // Film Lab
    resetAll();
    QQuickItem* menu = find(filmLab, "stockMenu");
    CHECK(menu);
    const QVariantList items = grade->presets();
    CHECK(items.first().toMap()["name"] == "Clean" && items[1].toMap()["separator"].toBool());
    CHECK(items.last().toMap()["name"] == "Custom" && !items.last().toMap()["enabled"].toBool());
    int sitter = -1, amber = -1;
    for (int i = 0; i < items.size(); ++i) {
        const auto m = items[i].toMap();
        if (m["name"] == "Sitter 160") {
            sitter = i;
            CHECK(m["status"] == "Experimental");
        }
        if (m["name"] == "Amber 200") {
            amber = i;
            CHECK(m["status"] == "");
        }
    }
    CHECK(sitter > 0 && amber > sitter);
    CHECK(QMetaObject::invokeMethod(menu, "activated", Q_ARG(int, sitter)));
    CHECK(menu->property("displayText").toString() == "Sitter 160");
    CHECK(grade->settings().integer("Grain") == 32 && grade->settings().integer("Halation") == 13 &&
          grade->settings().integer("Bloom") == 12);  // engine.stock_recipe
    CHECK(QMetaObject::invokeMethod(menu, "activated", Q_ARG(int, amber)));
    CHECK(grade->presetName() == "Amber 200" && grade->settings().integer("Warmth") == 26 && grade->settings().integer("Stock") == 0);
    grade->adjust("Warmth", 27);
    CHECK(menu->property("displayText").toString() == "Custom");

    // Add film profile: the dialog's values install a content-addressed profile that 1.0 can read.
    const QString cube = profiles.filePath("My_Test.cube");
    writeCube(cube, 1);
    QObject* dialog = filmLab->findChild<QObject*>("profileDialog");
    if (!dialog) dialog = window->findChild<QObject*>("profileDialog");
    CHECK(dialog);
    CHECK(QMetaObject::invokeMethod(dialog, "openFor", Q_ARG(QVariant, cube)));
    QQuickItem* form = dialog->property("contentItem").value<QQuickItem*>();
    CHECK(find(form, "name")->property("text") == "My Test");
    find(form, "kind")->setProperty("currentIndex", 1);  // Color negative
    call(dialog, "accept");
    CHECK(dialog->property("error").toString().isEmpty());
    const std::string key = "USER_9939ef9609ebdad4361d08427c7f37e898867748c017a9ae5a47c8123a8fe906";
    CHECK(grade->presetName() == "Custom · My Test" && grade->stocks().back().key == key);
    CHECK(grade->settings().integer("Stock") == int(grade->stocks().size()) && !grade->enabled("Camera"));
    CHECK(QFile::exists(profiles.filePath(QString::fromStdString(key) + ".json")));
    CHECK(loadStocks(LUMEN_SOURCE_DIR, profiles.path().toStdString()).back().key == key);  // passes readUserStock
    // One registry per session: Deliver, Recipes and the grain inspector resolve the same index.
    CHECK(&grade->stocks() == &appStocks() && GradeModel().stocks().back().key == key);
    bool listed = false;
    for (const auto& item : grade->presets())
        listed |= item.toMap()["name"] == "Custom · My Test" && item.toMap()["status"] == "Experimental";
    CHECK(listed);
    render(grade->settings());
    // The same table again is the same profile; another table under the same name is refused.
    CHECK(grade->addProfile(cube, "My Test", 200, "negative", 1, "").isEmpty());
    writeCube(profiles.filePath("Other.cube"), .5);
    CHECK(grade->addProfile(profiles.filePath("Other.cube"), "my test", 200, "negative", 1, "") ==
          "That name is in use. Give the new profile a version or scan name.");
    CHECK(grade->addProfile(profiles.filePath("missing.cube"), "Missing", 200, "negative", 1, "") != "");

    // One control's own reset: the button and Delete, one undo step; Shift+arrow moves ten; Escape drops a typed value.
    {
        resetAll();
        QQuickItem* row = find(develop, "control:Contrast");
        QQuickItem* slider = find(row, "slider");
        QQuickItem* entry = find(row, "entry");
        CHECK(!row->property("changed").toBool());
        ::key(slider, Qt::Key_Right, Qt::ShiftModifier);
        CHECK(grade->value("Contrast") == 10 && row->property("changed").toBool());
        ::key(slider, Qt::Key_Right);
        CHECK(grade->value("Contrast") == 11);
        call(find(row, "resetControl"), "clicked");
        CHECK(grade->value("Contrast") == 0 && !row->property("changed").toBool());
        call(undo, "clicked");
        CHECK(grade->value("Contrast") == 11);
        ::key(row, Qt::Key_Delete);  // test_shell presses it on the focused slider
        CHECK(grade->value("Contrast") == 0);
        entry->forceActiveFocus();
        entry->setProperty("text", "33");
        ::key(entry, Qt::Key_Escape);
        CHECK(grade->value("Contrast") == 0 && entry->property("text") == "0");
        grade->adjust("Contrast", 12);
        CHECK(entry->property("text") == "12");  // still follows the edit
        QQuickItem* storage = find(filmLab, "control:Storage");
        grade->choice("Storage", 2);
        call(storage, "reset");
        CHECK(grade->value("Storage") == findControl("Storage")->initial);
    }

    // Keyframes: a keyed control re-keys at the playhead on edit; easing cycles; undo restores.
    resetAll();
    grade->setVideo(true);
    grade->setTime(1);
    QQuickItem* grain = find(develop, "control:Grain");
    call(find(grain, "key"), "clicked");
    CHECK(find(grain, "key")->property("text").toString() == "◆");
    grade->setTime(2);
    CHECK(find(grain, "key")->property("text").toString() == "◈");
    find(grain, "entry")->setProperty("text", "50");
    call(find(grain, "entry"), "editingFinished");
    CHECK(grade->keyframes().at("Grain").size() == 2);
    grade->setTime(1.25);
    CHECK(grade->value("Grain") == 12);  // linear, round half to even
    grade->setTime(1);
    grade->keyEase("Grain");
    CHECK(grade->keyEasing("Grain") == "ease-in-out");
    grade->setTime(1.25);
    CHECK(grade->value("Grain") == 8);
    call(undo, "clicked");
    CHECK(grade->value("Grain") == 12);
    grade->setVideo(false);
    CHECK(grade->value("Grain") == 0);  // a still is time 0

    std::puts("PASS panels");
}
