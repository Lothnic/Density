// Motion transport (1.0 test_seek.py, test_video_ui.py): PTS maths, seek identity, frame stepping
// through the QML transport's keys, go to in/out, seek coalescing, waveform, keyframe markers,
// and A/V offset of clocked playback. Clips are made with the ffmpeg CLI. Run offscreen.
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QTest>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <cstdlib>
#include "app.h"
#include "desk.h"
#include "viewer.h"
#include "check.h"
#include "microscopemodel.h"
#include "motion.h"
#include <QFile>
#include <QFileInfo>

static void waitFor(const std::function<bool()>& done, int ms = 20000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    CHECK(done());
}

static void ffmpeg(const QString& args) {
    CHECK(std::system(("ffmpeg -v error -y " + args).toLocal8Bit().constData()) == 0);
}

static std::vector<QImage> every(const QString& clip) {
    VideoDecoder d(clip.toStdString(), Transport::seekWidth);
    d.open(0, d.info().duration);
    std::vector<QImage> out;
    for (Image x; d.next(x);) out.push_back(toQImage(x));
    return out;
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    QTemporaryDir tmp;
    const QString clip = tmp.filePath("clip.mp4"), ntsc = tmp.filePath("ntsc.mp4"), av = tmp.filePath("av.mp4");
    ffmpeg("-f lavfi -i testsrc2=size=160x96:rate=24 -t 1 -c:v libx264 " + clip);
    ffmpeg("-f lavfi -i testsrc2=size=96x64:rate=30000/1001 -f lavfi -i sine=frequency=440:sample_rate=48000 "
           "-filter_complex \"[1]volume=enable=gte(t\\,.5):volume=0[a]\" -map 0:v -map [a] -t 1 -c:v libx264 -c:a aac " + ntsc);
    // A/V: picture turns white at 1.0 s; the tone starts 0.8 s into an audio stream offset by 0.2 s.
    ffmpeg("-f lavfi -i \"color=black:size=64x48:rate=24,drawbox=c=white:t=fill:enable=gte(t\\,1)\" -itsoffset 0.2 "
           "-f lavfi -i \"aevalsrc=if(gte(t\\,.8)\\,.5*sin(2*PI*1000*t)\\,0):s=48000\" "
           "-map 0:v -map 1:a -t 2 -c:v libx264 -c:a aac " + av);

    // transport.index / time_of at 29.97 fps: whole-millisecond times never skip or repeat a frame.
    const auto pts = timestamps(ntsc.toStdString());
    const MediaInfo ni = probe(ntsc.toStdString());
    const double fps = ni.fps.value();
    CHECK(pts.size() == 30 && pts[0] == 0 && ni.fps == (Rational{30000, 1001}) && ni.audio);
    for (size_t i = 1; i < pts.size(); ++i) CHECK(pts[i] > pts[i - 1]);
    const auto ntscFrames = every(ntsc);
    CHECK(ntscFrames.size() == 30);
    VideoDecoder seeker(ntsc.toStdString(), Transport::seekWidth);
    for (int i = 0; i < 30; ++i) {
        const double t = std::round(pts[size_t(i)] * 1000) / 1000;
        CHECK(frameIndex(pts, fps, t) == i && frameTime(pts, fps, i) == pts[size_t(i)]);
        CHECK(toQImage(seeker.frameAt(pts[size_t(i)])) == ntscFrames[size_t(i)]);  // seek identity
    }
    CHECK(frameIndex(pts, fps, (pts[5] + pts[6]) / 2) == 5 && frameTime(pts, fps, 99) == pts.back() && frameTime(pts, fps, -3) == 0);
    CHECK(frameIndex({}, 24, .5) == 12 && frameIndex({}, 24, .541) == 12 && frameTime({}, 24, 13) == 13 / 24.);
    // transport.peaks: 10 ms peaks of the sine (amplitude 1/8), muted after 0.5 s.
    const auto wave = audioPeaks(ntsc.toStdString());
    CHECK(wave.size() >= 95 && wave.size() <= 110);
    CHECK(*std::min_element(wave.begin() + 10, wave.begin() + 40) > .09 && *std::max_element(wave.begin() + 10, wave.begin() + 40) < .16);
    CHECK(*std::max_element(wave.begin() + 60, wave.end()) < .01);
    std::puts("  pts maths, 29.97 fps seek identity, peaks");

    // The QML shell with the Motion workspace and transport.
    QQmlApplicationEngine engine;
    Desk* desk = setupEngine(engine);
    auto* grade = qobject_cast<GradeModel*>(engine.rootContext()->contextProperty("grade").value<QObject*>());
    engine.loadFromModule("Lumen", "Main");
    CHECK(engine.rootObjects().size() == 1);
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects()[0]);
    auto* tr = qobject_cast<Transport*>(engine.rootContext()->contextProperty("transport").value<QObject*>());
    CHECK(window && tr);
    window->findChild<QObject*>("workspaces")->setProperty("currentIndex", 3);
    auto* bar = window->findChild<QQuickItem*>("transport");
    CHECK(bar && bar->isVisible());
    bar->forceActiveFocus();
    QStringList errors;
    QObject::connect(tr, &Transport::failed, [&](const QString& m) { errors << m; });

    desk->open(QUrl::fromLocalFile(clip));  // reaches the transport with a default grade: frames as decoded
    CHECK(tr->loaded() && tr->duration() == 1 && tr->fps() == 24 && tr->outPoint() == 1);
    waitFor([&] { return tr->pts().size() == 24 && !tr->seeking(); });
    {  // the Microscope inspects the opened media, not the test chart
        auto* scope = engine.singletonInstance<MicroscopeBackend*>("Lumen", "MicroscopeBackend");
        CHECK(scope && QFileInfo(scope->source()) == QFileInfo(clip) && scope->frame().size() == QSize(160, 96));
    }
    window->findChild<QObject*>("leftSidebar")->setProperty("showFilms", false);  // Looks render while shown
    {  // so do the recipe thumbnails (1.0 RecipeBrowser.source: desk.raw), 240 x 144 rather than the chart's 240 x 165
        auto* recipes = qobject_cast<QAbstractItemModel*>(window->findChild<QObject*>("leftSidebar")->property("model").value<QObject*>());
        CHECK(recipes && recipes->rowCount() > 0);
        waitFor([&] { return !recipes->property("rendering").toBool() && recipes->property("image").value<QImage>().size() == QSize(160, 96); });
        waitFor([&] { return !recipes->property("rendering").toBool(); });
        CHECK(recipes->data(recipes->index(0, 0), recipes->roleNames().key("thumb")).value<QImage>().size() == QSize(240, 144));
    }
    const auto frames = every(clip);
    CHECK(frames.size() == 24 && tr->frame() == 0 && tr->image() == frames[0]);
    auto* canvas = window->findChild<QQuickItem*>("motionFrame");
    CHECK(canvas->property("source").toString().startsWith("image://motion/"));
    waitFor([&] { return canvas->property("status").toInt() == 1; });
    CHECK(canvas->property("sourceSize").toSize() == QSize(160, 96));
    tr->seek(.5);
    waitFor([&] { return !tr->seeking(); });
    CHECK(tr->frame() == 12 && tr->image() == frames[12]);
    {  // the Microscope inspects the frame at the playhead, seeded with its frame number
        auto* scope = engine.singletonInstance<MicroscopeBackend*>("Lumen", "MicroscopeBackend");
        waitFor([&] { return scope->exposure() == 12; });
        CHECK(scope->frame() == frames[12]);
    }
    {  // a trim edit that leaves In unchanged shows the In point again, not the typed text
        auto* in = bar->findChild<QObject*>("inField");
        in->setProperty("text", "");
        QMetaObject::invokeMethod(in, "editingFinished");
        CHECK(tr->inPoint() == 0 && in->property("text").toString() == "0.000 s");
        tr->setInPoint(.25);
        CHECK(in->property("text").toString() == "0.250 s");  // still bound
        tr->setInPoint(0);
    }

    // Frame stepping by keys, each result the exact decoded frame (1.0 test_seek).
    auto key = [&](int k, Qt::KeyboardModifiers mod = Qt::NoModifier) {
        QKeyEvent e(QEvent::KeyPress, k, mod);
        QCoreApplication::sendEvent(window, &e);
    };
    auto* readout = bar->findChild<QObject*>("readout");
    for (auto [k, n] : std::vector<std::pair<int, int>>{{Qt::Key_Right, 13}, {Qt::Key_Period, 14}, {Qt::Key_Left, 13},
                                                         {Qt::Key_Comma, 12}, {Qt::Key_Comma, 11}}) {
        key(k);
        waitFor([&] { return !tr->seeking(); });
        CHECK(tr->frame() == n && tr->image() == frames[size_t(n)]);
        CHECK(readout->property("text").toString().endsWith(QString("frame %1").arg(n)));
    }
    // Keys pressed during a pending seek accumulate from the newest target.
    for (int i = 0; i < 3; ++i) key(Qt::Key_Right);
    waitFor([&] { return !tr->seeking(); });
    CHECK(tr->frame() == 14 && tr->image() == frames[14]);
    // Go to in and out; out is clamped to the last frame and stepping stops there.
    tr->setInPoint(.3);
    tr->setOutPoint(1);
    key(Qt::Key_I, Qt::ShiftModifier);
    waitFor([&] { return !tr->seeking(); });
    CHECK(tr->frame() == 7 && tr->image() == frames[7]);
    key(Qt::Key_O, Qt::ShiftModifier);
    waitFor([&] { return !tr->seeking(); });
    CHECK(tr->frame() == 23 && tr->image() == frames[23]);
    for (int i = 0; i < 2; ++i) {
        key(Qt::Key_Right);
        waitFor([&] { return !tr->seeking(); });
    }
    CHECK(tr->frame() == 23 && tr->position() == .958);
    std::puts("  frame stepping, go to in/out");

    // The playhead is the keyframe time; keys show on the scrubber; frames render with the grade at
    // their time, and an edit re-renders the paused frame (1.0 main.Desk.paint, keyframes.py).
    CHECK(grade->time() == tr->frameTime() && tr->keyTimes().isEmpty());
    grade->keyToggle("Saturation");
    CHECK(tr->keyTimes().size() == 1 && std::abs(tr->keyTimes()[0].toDouble() - tr->frameTime()) < 1e-3);
    CHECK(grade->keyState("Saturation") == 2);
    grade->adjust("Saturation", -100);
    waitFor([&] { return !tr->seeking() && tr->image() != frames[23]; });
    const QImage grey = tr->image();
    CHECK(tr->frame() == 23 && qRed(grey.pixel(80, 48)) == qGreen(grey.pixel(80, 48)));
    tr->seek(0);
    waitFor([&] { return !tr->seeking(); });
    CHECK(grade->time() == 0 && grade->keyState("Saturation") == 1 && tr->image() != frames[0]);  // held key
    grade->keyToggle("Saturation");  // a second key at 0, set to the default: the clip ramps
    grade->adjust("Saturation", 0);
    tr->seek(.5);
    waitFor([&] { return !tr->seeking(); });
    CHECK(tr->keyTimes().size() == 2 && grade->value("Saturation") < 0 && grade->value("Saturation") > -100);
    grade->load(Settings{});
    waitFor([&] { return !tr->seeking() && tr->image() == frames[12]; });
    auto* viewer = qobject_cast<Viewer*>(engine.rootContext()->contextProperty("viewer").value<QObject*>());
    CHECK(toQImage(Rgb8(*viewer->frame())) == frames[12]);  // Develop's canvas follows the playhead
    std::puts("  keyframes at the playhead, graded seek frames");

    // Seek coalescing: a burst of seeks runs at most the one in flight and the newest.
    const int before = tr->seekDecodes;
    for (int i = 1; i <= 30; ++i) tr->seek(i / 40.);
    CHECK(tr->seeking() && tr->readout().startsWith("0.750 s …"));
    waitFor([&] { return !tr->seeking(); });
    QCoreApplication::processEvents();
    CHECK(tr->seekDecodes - before <= 3 && tr->frame() == 18 && tr->image() == frames[18]);
    // Stop during a pending seek returns the scrubber to the frame on screen.
    tr->seek(.125);
    tr->stop();
    CHECK(!tr->seeking() && tr->position() == .75);
    for (QElapsedTimer t; !t.isValid() || t.elapsed() < 300;) {  // the abandoned decode's result is dropped
        if (!t.isValid()) t.start();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    CHECK(tr->frame() == 18 && tr->position() == .75 && errors.isEmpty());
    std::puts("  seek coalescing, stop");

    // Trims round-trip: transport In/Out are saved, and a project's range reaches the transport with
    // the playhead at the in point (main.Desk.load bounds, main.Desk.save).
    {
        tr->setInPoint(.25);
        tr->setOutPoint(.75);
        const QString edit = tmp.filePath("trim.lumen");
        desk->save(QUrl::fromLocalFile(edit));
        QFile f(edit);
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        CHECK(text.contains("0.25") && text.contains("0.75"));
        f.close();
        desk->open(QUrl::fromLocalFile(clip));
        CHECK(tr->inPoint() == 0 && tr->outPoint() == 1);
        desk->open(QUrl::fromLocalFile(edit));
        waitFor([&] { return !tr->seeking(); });
        CHECK(tr->inPoint() == .25 && tr->outPoint() == .75 && tr->frame() == 6 && grade->time() == .25);
        CHECK(desk->range() == (std::array<double, 2>{.25, .75}));
        // Deliver exports the edit's In/Out, not the whole clip (main.Desk.export reads the boxes).
        auto* deliver = window->findChild<QObject*>("deliver")->property("model").value<QObject*>();
        CHECK(deliver->property("start").toDouble() == .25 && deliver->property("end").toDouble() == .75);
    }
    // Develop keeps the transport under the canvas: the frame keys step there too, and the hidden
    // Motion overlay is gone (the canvas controls take no keyboard focus).
    window->findChild<QObject*>("workspaces")->setProperty("currentIndex", 1);
    QCoreApplication::processEvents();
    CHECK(bar->isVisible());
    window->contentItem()->forceActiveFocus();
    key(Qt::Key_Right);
    waitFor([&] { return !tr->seeking(); });
    CHECK(tr->frame() == 7);
    window->findChild<QObject*>("workspaces")->setProperty("currentIndex", 3);
    QCoreApplication::processEvents();
    std::puts("  trims round-trip, transport in Develop");

    // Waveform strip and keyframe markers.
    tr->load(ntsc);
    waitFor([&] { return tr->hasWave() && !tr->seeking(); });
    const auto cols = tr->waveColumns(300);
    CHECK(cols.size() == 300 && cols[30].toDouble() > .09 && cols[290].toDouble() < .01);
    tr->setKeyTimes({.25, .5, .75});
    QCoreApplication::processEvents();
    CHECK(window->findChild<QObject*>("markers")->property("count").toInt() == 3);
    const QImage grab = window->grabWindow();  // paints the canvas, waveform and markers
    if (qEnvironmentVariableIsSet("LUMEN_GRAB")) grab.save(qEnvironmentVariable("LUMEN_GRAB"));
    CHECK(!grab.isNull());
    std::puts("  waveform, keyframe markers");

    // A/V offset. Audio placed on the file timeline: the tone starts at 1.0 s from any start.
    for (double start : {0., .5}) {
        AudioStream a(av.toStdString(), start, 48000, 1);
        CHECK(a.valid());
        std::vector<int16_t> s;
        for (std::vector<int16_t> b; !(b = a.read(4800)).empty();) s.insert(s.end(), b.begin(), b.end());
        const auto onset = std::find_if(s.begin(), s.end(), [](int16_t v) { return std::abs(v) > 1500; }) - s.begin();
        std::printf("  audio from %.1f s: tone at %.4f s\n", start, start + onset / 48000.);
        CHECK(std::abs(start + onset / 48000. - 1.0) < .003);
    }
    // A 20000 s timestamp jump pads boundedly: reading 2 s of audio stays small.
    {
        const QString gap = tmp.filePath("gap.mkv");
        ffmpeg("-f lavfi -t 2 -i sine=sample_rate=48000 -af \"asetpts='PTS+if(gte(T,1),20000/TB,0)'\" -c:a pcm_s16le " + gap);
        AudioStream a(gap.toStdString(), 0, 48000, 2);
        CHECK(a.valid());
        size_t total = 0;
        for (int i = 0; i < 50; ++i) total += a.read(4096).size();
        CHECK(total == size_t(50) * 4096 * 2);
        std::puts("  audio timestamp jump padded boundedly");
    }
    // Clocked playback at 12 fps: each frame is presented when the clock reaches it, and the first
    // white frame lands within one preview frame of the tone.
    tr->load(av);
    waitFor([&] { return !tr->seeking() && !tr->pts().empty(); });
    tr->seek(.5);
    waitFor([&] { return !tr->seeking(); });
    struct Shown { double t, clock; bool white; };
    std::vector<Shown> shown;
    QObject::connect(tr, &Transport::frameChanged, [&] {
        const QImage q = tr->image();
        shown.push_back({tr->frameTime(), tr->clock(), qGray(q.pixel(q.width() / 2, q.height() / 2)) > 200});
    });
    tr->togglePlay();
    CHECK(tr->playing() && readout->property("text").toString().startsWith("0.500"));
    waitFor([&] { return !tr->playing(); }, 10000);
    CHECK(errors.isEmpty() && shown.size() >= 6 && tr->image().width() == 64);
    double lag = 0;
    for (size_t i = 0; i < shown.size(); ++i) {
        lag = std::max(lag, shown[i].clock - shown[i].t);
        CHECK(shown[i].clock >= shown[i].t - .002);  // never early
        if (i) CHECK(shown[i].t > shown[i - 1].t);
    }
    const auto white = std::find_if(shown.begin(), shown.end(), [](const Shown& s) { return s.white; });
    CHECK(white != shown.end() && white->t >= 1.0 - 1e-9 && white->t < 1.0 + 1. / 12 + 1e-9);
    std::printf("  playback: %zu frames, %d dropped, max lag %.3f s, first white at %.3f s\n", shown.size(),
                int(tr->droppedFrames), lag, white->t);
    CHECK(lag < .1 && shown.back().t > 1.8);
    // Out must follow In.
    tr->setInPoint(1);
    tr->setOutPoint(.5);
    tr->togglePlay();
    CHECK(!tr->playing() && errors == QStringList{"Out must follow In"});
    QCoreApplication::processEvents();
    auto* warning = window->findChild<QObject*>("warning");  // the user sees it (main.Desk.warn)
    CHECK(warning->property("visible").toBool() && warning->property("text").toString() == "Out must follow In");
    QMetaObject::invokeMethod(warning, "accept");
    // Space is Play's window shortcut (1.0 main.py btn(..., 'Space')): a focused checkable button (a
    // keyframe toggle of Motion's panel) keeps its state.
    tr->setInPoint(0);
    tr->setOutPoint(tr->duration());
    window->requestActivate();
    CHECK(QTest::qWaitForWindowActive(window));
    QQuickItem* toggle = nullptr;  // Repeater rows are in the item tree only
    std::function<void(QQuickItem*)> visit = [&](QQuickItem* i) {
        if (!toggle && i->objectName() == "key" && i->isVisible()) toggle = i;
        for (QQuickItem* c : i->childItems()) visit(c);
    };
    visit(window->findChild<QQuickItem*>("motionGrade"));
    CHECK(toggle);
    toggle->forceActiveFocus();
    const bool keyed = toggle->property("checked").toBool();
    QTest::keyClick(window, Qt::Key_Space);
    CHECK(tr->playing() && toggle->property("checked").toBool() == keyed && toggle->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Space);
    CHECK(!tr->playing());
    std::puts("PASS motion");
}
