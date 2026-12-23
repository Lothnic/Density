// Offscreen smoke tests of the Library, Recipes, Films and Deliver workspaces (app/library): load the component, drive it
// through its model and controls, check the result. `test_ui_library library|recipes|films|deliver`.
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImageReader>
#include <QKeyEvent>
#include <QProcess>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <fstream>
#include "check.h"
#include "workspaces.h"

static void waitFor(const std::function<bool()>& done, int ms = 60000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QCoreApplication::processEvents();
}

static QString role(const QAbstractItemModel* m, int row, const char* name) {
    const int r = m->roleNames().key(name);
    return m->data(m->index(row, 0), r).toString();
}

static int rowOf(const QAbstractItemModel* m, const QString& name) {
    for (int i = 0; i < m->rowCount(); ++i)
        if (role(m, i, "name") == name) return i;
    return -1;
}

static void writeFile(const QString& path, const std::string& text) { std::ofstream(path.toStdString()) << text; }

static void image(const QString& path, QColor c, int w = 64, int h = 48) {
    QImage im(w, h, QImage::Format_RGB888);
    im.fill(c);
    for (int x = 0; x < w; ++x) im.setPixelColor(x, x * h / w, Qt::white);
    CHECK(im.save(path));
}

struct Workspace {
    QQmlEngine engine;
    QQuickWindow window;
    QQuickItem* item = nullptr;
    QString name;
    explicit Workspace(const char* component) : name(component) {
        QQmlComponent c(&engine);
        c.loadFromModule("Lumen", component);
        if (c.isError()) std::fprintf(stderr, "%s\n", qPrintable(c.errorString()));
        item = qobject_cast<QQuickItem*>(c.create());
        CHECK(item);
        window.resize(1100, 700);
        item->setParentItem(window.contentItem());
        item->setSize(window.size());
        window.show();
        QCoreApplication::processEvents();
    }
    ~Workspace() { delete item; }
    void grab() {  // LUMEN_GRAB=<prefix> keeps <prefix><component>.png to look at
        const QImage frame = window.grabWindow();
        CHECK(!frame.isNull() && frame.size() == window.size() * window.devicePixelRatio());
        if (qEnvironmentVariableIsSet("LUMEN_GRAB")) frame.save(qEnvironmentVariable("LUMEN_GRAB") + name + ".png");
    }  // models wait for their workers before the engine goes
    void key(int k) {  // to the focused item
        QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier), release(QEvent::KeyRelease, k, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &press);
        QCoreApplication::sendEvent(&window, &release);
    }
    template <class T> T* model() { return qvariant_cast<T*>(item->property("model")); }
    QObject* child(const char* name) { return item->findChild<QObject*>(name); }
};

static void library(const QString& tmp) {
    const QString media = tmp + "/media";
    QDir().mkpath(media);
    QDir().mkpath(tmp + "/moved");
    image(media + "/a.png", Qt::red);
    image(media + "/b.png", Qt::blue, 48, 64);
    writeFile(media + "/notes.txt", "not media");
    image(tmp + "/moved/gone.png", Qt::green);
    // A 1.0 v5 project whose media is gone.
    writeFile(media + "/edit.lumen", R"({"version": 5, "stock_id": "GOLD_200", "settings": {}, "range": [0, 0],
        "media": {"relative": null, "absolute": ")" + (tmp + "/gone.png").toStdString() + R"("}})");

    Workspace w("LibraryWorkspace");
    auto* lib = w.model<LibraryModel>();
    CHECK(lib);
    waitFor([&] { return !lib->busy(); });
    lib->importPath(QUrl::fromLocalFile(media).toString());
    CHECK(lib->busy() && lib->note() == "Scanning…");
    waitFor([&] { return !lib->busy(); });
    CHECK(lib->folders() == QStringList{QFileInfo(media).canonicalFilePath()});
    // notes.txt is not media; the project's gone media stays listed, missing (1.0 library.scan).
    CHECK(lib->rowCount() == 4);
    CHECK(lib->note() == "4 items");
    CHECK(role(lib, 0, "name") == "edit.lumen");               // projects first, then by name
    CHECK(role(lib, 0, "info") == "MISSING" && role(lib, 0, "missing") == "true");
    CHECK(role(lib, 1, "name") == "a.png" && role(lib, 1, "info") == "64 × 48");
    CHECK(role(lib, 2, "info") == "48 × 64");
    CHECK(role(lib, 3, "name") == "gone.png" && role(lib, 3, "info") == "MISSING");
    CHECK(QUrl(role(lib, 1, "thumb")).isLocalFile() && QFileInfo::exists(QUrl(role(lib, 1, "thumb")).toLocalFile()));
    auto* grid = w.child("grid");
    CHECK(grid->property("count").toInt() == 4);

    // Search field and folder filter.
    w.child("search")->setProperty("text", "b.p");
    CHECK(lib->query() == "b.p" && lib->rowCount() == 1 && grid->property("count").toInt() == 1);
    w.child("search")->setProperty("text", "");
    CHECK(lib->rowCount() == 4);
    lib->setFolder(tmp + "/moved");
    CHECK(lib->rowCount() == 0);
    lib->setFolder(lib->folders()[0]);
    CHECK(lib->rowCount() == 3);
    lib->setFolder("");

    // Open: media goes to the desk, a missing item asks for its new location.
    QString opened, relinkName;
    QObject::connect(lib, &LibraryModel::openMedia, [&](const QString& p) { opened = p; });
    QObject::connect(lib, &LibraryModel::relinkNeeded, [&](int, const QString& n) { relinkName = n; });
    lib->open(1);
    CHECK(opened == role(lib, 1, "path"));
    lib->open(0);
    CHECK(relinkName == "gone.png");
    // Keyboard: Down from the search field focuses the grid, arrows select, Return opens.
    relinkName.clear();
    opened.clear();
    qobject_cast<QQuickItem*>(w.child("search"))->forceActiveFocus();
    w.key(Qt::Key_Down);
    CHECK(grid->property("activeFocus").toBool() && grid->property("currentIndex").toInt() == 0);
    w.key(Qt::Key_Return);
    CHECK(relinkName == "gone.png");
    w.key(Qt::Key_Right);
    w.key(Qt::Key_Return);
    CHECK(grid->property("currentIndex").toInt() == 1 && opened == role(lib, 1, "path"));

    // Relink needs a selected missing item (1.0 note), then rewrites the project.
    grid->setProperty("currentIndex", 1);
    QMetaObject::invokeMethod(w.child("relink"), "clicked");
    CHECK(lib->note() == "Select a missing item to relink");
    QStringList notes;
    QObject::connect(lib, &LibraryModel::noteChanged, [&] { notes << lib->note(); });
    CHECK(lib->relink(0, QUrl::fromLocalFile(tmp + "/moved/gone.png").toString()));
    CHECK(notes.value(0) == "Relinked 1 project(s)" && lib->busy());  // then rescans
    waitFor([&] { return !lib->busy(); });
    const int edit = rowOf(lib, "edit.lumen");
    CHECK(edit >= 0 && role(lib, edit, "missing") == "false" && role(lib, edit, "info") == "Project");
    // Shown again (Ctrl+L or the tab): a rescan lists what was added meanwhile (1.0 showEvent).
    image(media + "/c.png", Qt::yellow);
    w.item->setVisible(false);
    w.item->setVisible(true);
    CHECK(lib->busy());
    waitFor([&] { return !lib->busy(); });
    CHECK(rowOf(lib, "c.png") >= 0);
    w.grab();
    // A library.json that is not JSON (power loss under 1.0) no longer aborts the app through the folders binding.
    writeFile(tmp + "/library/library.json", "");
    CHECK(lib->folders().isEmpty());
}

static void recipes(const QString& tmp) {
    writeFile(tmp + "/recipes/ghost.lrecipe", R"({"format_version": 1, "name": "Ghost", "modules": {"Stock": {"Stock": "NO_SUCH_FILM"}}})");
    writeFile(tmp + "/recipes/bright.lrecipe", R"({"format_version": 1, "name": "Bright", "modules": {"Light": {"Exposure": 7}}})");
    Workspace w("RecipesPanel");
    auto* rec = w.model<RecipeModel>();
    CHECK(rec);
    const int ghost = rowOf(rec, "Ghost"), bright = rowOf(rec, "Bright");
    CHECK(ghost >= 0 && bright >= 0);
    CHECK(role(rec, ghost, "label") == "Ghost ⚠ Missing film stock NO_SUCH_FILM");
    CHECK(role(rec, ghost, "info") == "Ghost   ·   Stock\nNeeds: Missing film stock NO_SUCH_FILM");
    CHECK(role(rec, bright, "info") == "Bright   ·   Light");
    CHECK(!rec->saveModules().contains("Tube") && rec->saveModules().size() == rec->modules().size() - 1);

    // Live thumbnails: the recipe applied to the grade over the chart; a missing stock shows the plain chart.
    w.item->setProperty("grade", QVariantMap{{"Exposure", 2}});
    waitFor([&] { return !rec->rendering(); });
    const auto thumb = [&](int row) { return rec->data(rec->index(row), RecipeModel::ThumbRole).value<QImage>(); };
    CHECK(thumb(bright).width() == 240 && thumb(ghost).width() == 240);
    CHECK(thumb(bright) != thumb(ghost));
    const QImage before = thumb(bright);
    w.item->setProperty("grade", QVariantMap{});
    waitFor([&] { return !rec->rendering(); });
    CHECK(thumb(bright) == before);  // Light owns Exposure: the grade's is replaced...
    QMetaObject::invokeMethod(w.child("preserve"), "toggle");
    QMetaObject::invokeMethod(w.child("preserve"), "toggled");
    CHECK(rec->preserve());
    waitFor([&] { return !rec->rendering(); });
    CHECK(thumb(bright) != before);  // ...unless preserved

    // Apply through the panel: preserve keeps exposure and white balance.
    int applied = 0;
    QObject::connect(rec, &RecipeModel::applied, [&] { ++applied; });
    w.item->setProperty("grade", QVariantMap{{"Exposure", 2}, {"Warmth", 10}, {"Grain", 30}});
    QMetaObject::invokeMethod(w.item, "applyAt", Q_ARG(QVariant, bright));  // a click on the look
    CHECK(applied == 1);
    Settings g = fromVariant(rec->grade());
    CHECK(g.number("Exposure") == 2 && g.number("Warmth") == 10 && g.number("Grain") == 30);
    QMetaObject::invokeMethod(w.child("preserve"), "toggle");
    QMetaObject::invokeMethod(w.child("preserve"), "toggled");
    CHECK(!rec->preserve() && rec->apply(bright));
    g = fromVariant(rec->grade());
    CHECK(g.number("Exposure") == 7 && g.number("Grain") == 30);
    QString warned;
    QObject::connect(rec, &RecipeModel::warning, [&](const QString& m) { warned = m; });
    CHECK(!rec->apply(ghost) && warned.contains("Missing film stock NO_SUCH_FILM") && applied == 2);
    // Keyboard: the focused grid applies the selected recipe on Return.
    auto* recipeGrid = qobject_cast<QQuickItem*>(w.child("recipes"));
    recipeGrid->setProperty("currentIndex", bright);
    recipeGrid->forceActiveFocus();
    w.key(Qt::Key_Return);
    CHECK(recipeGrid->hasActiveFocus() && applied == 3);

    // Save current: the checked modules of the grade; a second save asks before replacing.
    w.child("recipeName")->setProperty("text", "Mine");
    QMetaObject::invokeMethod(w.item, "save", Q_ARG(QVariant, false));
    CHECK(QFileInfo::exists(tmp + "/recipes/Mine.lrecipe"));
    CHECK(w.child("recipeName")->property("text").toString().isEmpty());
    const int mine = rowOf(rec, "Mine");
    CHECK(mine >= 0 && role(rec, mine, "info").startsWith("Mine   ·   "));
    CHECK(rec->save("Mine") == "exists");
    w.child("recipeName")->setProperty("text", "Mine");
    QMetaObject::invokeMethod(w.item, "save", Q_ARG(QVariant, false));
    CHECK(w.child("replace")->property("visible").toBool());
    CHECK(rec->save("Mine", true).isEmpty());
    rec->setSaveModules({"Texture"});
    CHECK(rec->save("Grain only").isEmpty());
    const std::string saved = [&] { std::ifstream f((tmp + "/recipes/Grain only.lrecipe").toStdString()); return std::string(std::istreambuf_iterator<char>(f), {}); }();
    CHECK(saved.find("\"Grain\": 30") != std::string::npos && saved.find("Exposure") == std::string::npos);
    waitFor([&] { return !rec->rendering(); });
    w.grab();
}

// Films: thumbnails of the current edit on each film, found by search and filters, chosen in one undo step.
static void films(const QString& tmp) {
    GradeModel grade;
    grade.load(Settings());
    const size_t all = grade.stocks().size() + 1;  // and "No film"
    Workspace w("FilmsPanel");
    auto* f = w.model<FilmModel>();
    CHECK(f && !f->rendering());  // no edit bound: nothing renders
    image(tmp + "/photo.png", Qt::darkCyan, 480, 320);
    f->setHold(true);
    w.item->setProperty("image", QImage(tmp + "/photo.png"));
    w.item->setProperty("edit", QVariant::fromValue<QObject*>(&grade));
    CHECK(size_t(f->rowCount()) == all && role(f, 0, "name") == "No film" && f->current() == 0);
    waitFor([&] { return !f->rendering(); });
    CHECK(f->renders() == 0);  // the main preview goes first
    f->setHold(false);
    waitFor([&] { return !f->rendering(); });
    CHECK(size_t(f->renders()) == all);
    const auto thumb = [&](int row) { return f->data(f->index(row), FilmModel::ThumbRole).value<QImage>(); };
    const int sitter = rowOf(f, "Sitter 400");
    CHECK(sitter > 0 && thumb(sitter).width() <= 448 && thumb(sitter) != thumb(0));

    // Choosing one equals the stock menu and is one undo step.
    GradeModel menu;
    menu.load(Settings());
    menu.preset("Sitter 400");
    QString told;
    QObject::connect(&grade, &GradeModel::notice, [&](const QString& t) { told = t; });
    QMetaObject::invokeMethod(w.item, "applyAt", Q_ARG(QVariant, sitter));
    for (const Control& c : controls()) CHECK(grade.value(c.name) == menu.value(c.name));
    CHECK(grade.canUndo() && f->current() == sitter && f->data(f->index(sitter), FilmModel::CurrentRole).toBool());
    waitFor([&] { return !f->rendering(); });
    std::printf("  thumbnails: %d, after choosing a film: %d\n", int(all), f->renders() - int(all));
    grade.undo();
    CHECK(!grade.canUndo() && grade.settings().isDefault() && told == QString::fromUtf8("Undid film: Sitter 400 → No film"));
    f->apply(0);
    CHECK(!grade.canUndo());  // already without a film: no empty undo step
    grade.adjust("Contrast", 20);
    grade.undo();
    CHECK(told == QString::fromUtf8("Undid Contrast: 20 → 0"));
    grade.redo();
    f->apply(sitter);
    f->apply(0);  // "No film" keeps the other adjustments
    CHECK(grade.value("Contrast") == 20 && grade.value("Stock") == 0 && grade.value("Grain") == 0 && grade.value("Halation") == 0);

    // An edit while thumbnails render cancels them; the thumbnails end up showing the newest edit.
    waitFor([&] { return !f->rendering(); });
    const QImage flat = thumb(sitter);
    const int before = f->renders();
    grade.adjust("Exposure", 5);
    waitFor([&] { return f->renders() > before; });
    grade.adjust("Exposure", 15);
    waitFor([&] { return !f->rendering(); });
    std::printf("  an edit interrupted by another: %d renders\n", f->renders() - before);
    CHECK(thumb(sitter) != flat && f->renders() - before < 2 * int(all));
    f->setActive(false);
    const int hidden = f->renders();
    grade.adjust("Exposure", 0);
    waitFor([&] { return !f->rendering(); });
    CHECK(f->renders() == hidden);  // hidden: no work
    f->setActive(true);

    // Search and filters; stars and recents are kept between runs.
    w.child("filmSearch")->setProperty("text", "sitter 400");
    CHECK(f->rowCount() == 1 && role(f, 0, "name") == "Sitter 400");
    w.child("filmSearch")->setProperty("text", "nothing like this");
    CHECK(f->rowCount() == 0 && w.child("noFilms")->property("visible").toBool());
    w.child("filmSearch")->setProperty("text", "");
    int kinds = 0;
    for (const char* k : {"colour", "slide", "mono"}) {
        f->setFilter(k);
        CHECK(f->rowCount() > 0);
        kinds += f->rowCount();
    }
    CHECK(size_t(kinds) == all - 1);
    f->setFilter("starred");
    CHECK(f->rowCount() == 0);
    f->setFilter("");
    f->star(0);  // "No film" takes no star
    f->star(sitter);
    f->setFilter("");
    FilmModel next;
    for (const char* kept : {"starred", "recent"}) {
        next.setFilter(kept);
        CHECK(next.rowCount() == 1 && role(&next, 0, "name") == "Sitter 400");
    }

    // Keys: arrows move, Return chooses, F stars.
    auto* grid = qobject_cast<QQuickItem*>(w.child("films"));
    grid->forceActiveFocus();
    grid->setProperty("currentIndex", 1);
    w.key(Qt::Key_Right);
    w.key(Qt::Key_Return);
    CHECK(f->current() == 2);
    w.key(Qt::Key_F);
    CHECK(f->data(f->index(2), FilmModel::StarredRole).toBool());
    waitFor([&] { return !f->rendering(); });
    w.grab();
}

static int stateOf(ExportQueue* q, int row) { return q->data(q->index(row), ExportQueue::StateRole).toInt(); }

static void deliver(const QString& tmp) {
    Workspace w("DeliverWorkspace");
    auto* d = w.model<DeliverModel>();
    CHECK(d);
    CHECK(d->formats().isEmpty() && d->enqueue(tmp + "/x.png") == "Open media first");

    // A still: the still formats this build writes, no codec.
    image(tmp + "/in.png", Qt::darkCyan);
    w.item->setProperty("source", tmp + "/in.png");
    QStringList labels, expected;
    for (const QVariant& f : d->formats()) labels << f.toMap()["label"].toString();
    for (const StillFormat& f : stillFormats)
        if (stillAvailable(f.ext)) expected << f.label;
    CHECK(labels == expected && d->still() && !d->movie());
    CHECK(d->sourceInfo() == "64 × 48");
    CHECK(!w.child("codec")->property("visible").toBool());
    CHECK(d->summary() == "Format  JPEG\nBit depth  8-bit");  // a first export suits sharing
    // The suggested file: beside the source at first, named for what it is, and never one that exists.
    CHECK(d->suggestion().toLocalFile() == tmp + "/in - edit.jpg");
    image(tmp + "/in - edit.jpg", Qt::red);
    CHECK(d->suggestion().toLocalFile() == tmp + "/in - edit 2.jpg");
    d->setFormat(labels.indexOf("PNG"));
    CHECK(d->summary() == "Format  PNG\nBit depth  8-bit" && d->suggestion().toLocalFile() == tmp + "/in - edit.png");
    d->setFormat(labels.indexOf("TIFF 16-bit"));
    CHECK(d->summary().contains("16-bit"));
    d->setFormat(labels.indexOf("PNG"));

    // Queue: the format's extension is added; one export at a time with progress; cancel.
    ExportQueue* q = d->queue();
    std::vector<int> progress;
    QObject::connect(q, &QAbstractItemModel::dataChanged, [&](const QModelIndex& i) {
        if (i.row() == 0) progress.push_back(q->data(i, ExportQueue::ProgressRole).toInt());
    });
    CHECK(d->enqueue(QUrl::fromLocalFile(tmp + "/out").toString()).isEmpty());
    CHECK(q->rowCount() == 1 && q->running() && stateOf(q, 0) == ExportQueue::Running);
    CHECK(d->enqueue(tmp + "/out.png") == "Choose a new output name");  // already queued
    waitFor([&] { return !q->running(); });
    CHECK(stateOf(q, 0) == ExportQueue::Done && QFileInfo::exists(tmp + "/out.png"));
    CHECK(q->data(q->index(0), ExportQueue::StatusRole).toString() == "Saved  /  out.png");
    CHECK(std::ranges::is_sorted(progress) && progress.back() == 100);
    CHECK(d->enqueue(tmp + "/out.png") == "Choose a new output name");  // never replaced
    CHECK(d->enqueue(tmp + "/two.png").isEmpty() && d->enqueue(tmp + "/three.png").isEmpty());
    q->cancel(2);  // queued: never runs
    CHECK(stateOf(q, 2) == ExportQueue::Cancelled);
    waitFor([&] { return !q->running(); });
    CHECK(stateOf(q, 1) == ExportQueue::Done && !QFileInfo::exists(tmp + "/three.png"));
    CHECK(d->enqueue(tmp + "/four.png").isEmpty());
    q->cancel(3);  // running: cancel requested (a still may finish first)
    waitFor([&] { return !q->running(); });
    CHECK(stateOf(q, 3) == ExportQueue::Cancelled || stateOf(q, 3) == ExportQueue::Done);
    CHECK(w.child("queue")->property("count").toInt() == 4);
    // A typed extension among the offered kinds is kept: a JPEG with PNG selected (main.Desk.export).
    CHECK(d->enqueue(tmp + "/print.jpg").isEmpty());
    waitFor([&] { return !q->running(); });
    CHECK(QFileInfo::exists(tmp + "/print.jpg") && !QFileInfo::exists(tmp + "/print.jpg.png"));
    CHECK(QImageReader(tmp + "/print.jpg").format() == "jpeg");
    // The next export starts in the folder used last.
    QDir().mkpath(tmp + "/prints");
    CHECK(d->enqueue(tmp + "/prints/a.png").isEmpty());
    waitFor([&] { return !q->running(); });
    CHECK(QFileInfo(d->suggestion().toLocalFile()).path() == tmp + "/prints");

    // A clip: movie containers, codecs only once probed, the vcodec summary, sequences.
    const QString clip = tmp + "/clip.mp4";
    if (QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", "testsrc=size=64x48:rate=24", "-f", "lavfi",
                                     "-i", "sine=duration=1", "-t", "1", "-pix_fmt", "yuv420p", "-c:a", "aac", clip}) != 0) {
        std::puts("ffmpeg missing: clip part skipped");
        return;
    }
    w.item->setProperty("source", QUrl::fromLocalFile(clip).toString());
    CHECK(!d->still() && d->movie() && d->probing() && d->codecs().isEmpty());
    CHECK(d->summary() == "Testing encoders…");
    waitFor([&] { return !d->probing(); });
    const MediaInfo info = probe(clip.toStdString());
    // Source audio: the box shows has_audio for each clip (vcodec.dialog), and what it shows is exported.
    auto* audio = w.child("audio");
    CHECK(info.audio && d->audio() && audio->property("checked").toBool() && audio->property("enabled").toBool());
    d->setAudio(false);
    CHECK(!d->audio() && !audio->property("checked").toBool());
    w.item->setProperty("source", tmp + "/in.png");
    w.item->setProperty("source", QUrl::fromLocalFile(clip).toString());
    waitFor([&] { return !d->probing(); });
    CHECK(d->audio() && audio->property("checked").toBool());
    CHECK(d->end() == info.duration);
    labels.clear();
    for (const QVariant& f : d->formats()) labels << f.toMap()["label"].toString();
    CHECK(labels.mid(0, 2) == (QStringList{"MP4", "MOV"}) && labels.contains("PNG sequence"));
    QStringList codecs;
    for (const QVariant& c : d->codecs()) codecs << c.toMap()["key"].toString();
    QStringList probed;
    for (const std::string& k : availableCodecs(info.width, info.height, info.fps))
        for (const Codec& c : ::codecs())
            if (k == c.key && std::string(c.container) == "mp4") probed << c.key;
    CHECK(codecs == probed);
    CHECK(w.child("codec")->property("visible").toBool() && w.child("codec")->property("count").toInt() == codecs.size());
    if (!codecs.isEmpty()) {
        CHECK(codecs.contains(d->codec()));
        CHECK(d->summary().toStdString() == describeExport(d->codec().toStdString(), info.width, info.height, info.fps, info.audio, info.audio));
        // The Codec box shows the codec that will be used after each container switch.
        auto* box = w.child("codec");
        auto shown = [&] {
            const QVariantList cs = d->codecs();
            const int i = box->property("currentIndex").toInt();
            return cs.isEmpty() || (i >= 0 && cs[i].toMap()["key"] == d->codec());
        };
        CHECK(shown());
        d->setFormat(1);  // MOV: only .mov codecs
        for (const QVariant& c : d->codecs()) CHECK(c.toMap()["container"] == "mov");
        CHECK(shown());
        d->setFormat(0);
        CHECK(shown() && codecs.contains(d->codec()));
        d->setStart(0.8);
        d->setEnd(0.4);
        CHECK(d->enqueue(tmp + "/movie") == "Out must follow In");
        d->setStart(0);
        d->setEnd(info.duration);
        const int row = q->rowCount();
        CHECK(d->enqueue(tmp + "/movie").isEmpty());
        waitFor([&] { return !q->running(); });
        CHECK(stateOf(q, row) == ExportQueue::Done);
        CHECK(QFileInfo::exists(q->data(q->index(row), ExportQueue::TargetRole).toString()));
    }
    d->setFormat(labels.indexOf("PNG sequence"));
    CHECK(!d->movie() && d->summary().contains("Frame rate"));
    const int row = q->rowCount();
    CHECK(d->enqueue(tmp + "/frames").isEmpty());
    waitFor([&] { return !q->running(); });
    CHECK(stateOf(q, row) == ExportQueue::Done && QFileInfo(tmp + "/frames").isDir());
    w.grab();
    // 1280 x 720 with both sidebars: 608 px. The queue keeps half of it, not 141 px.
    w.item->setWidth(608);
    auto queueWidth = [&] { return w.child("queue")->property("width").toDouble(); };
    waitFor([&] { return queueWidth() >= 270; }, 2000);
    CHECK(queueWidth() >= 270);
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    CHECK(argc == 2);
    QTemporaryDir dir;
    const QString tmp = QFileInfo(dir.path()).canonicalFilePath();
    QDir().mkpath(tmp + "/recipes");
    qputenv("LUMEN_LIBRARY_DIR", (tmp + "/library").toUtf8());
    qputenv("LUMEN_RECIPE_DIR", (tmp + "/recipes").toUtf8());
    qputenv("XDG_CONFIG_HOME", (tmp + "/config").toUtf8());  // stars, recents and export choices
    QCoreApplication::setOrganizationName("Lumen Desk");
    const std::string ws = argv[1];
    if (ws == "library") library(tmp);
    else if (ws == "recipes") recipes(tmp);
    else if (ws == "films") films(tmp);
    else if (ws == "deliver") deliver(tmp);
    else CHECK(!"unknown workspace");
    std::printf("PASS ui_%s\n", ws.c_str());
}
