#include <QCoreApplication>
#include <QFontDatabase>
#include "app.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <QQmlContext>
#include "desk.h"
#include "developing.h"
#include "lut.h"
#include "motion.h"
#include "viewer.h"

Rgb8 bytesOf(const QImage& q) {
    const QImage rgb = q.convertToFormat(QImage::Format_RGB888);
    Rgb8 x(rgb.width(), rgb.height());
    for (int y = 0; y < x.height; ++y)  // rows are padded to 32 bits
        std::copy_n(rgb.constScanLine(y), size_t(x.width) * 3, &x.data[size_t(y) * x.width * 3]);
    return x;
}

Image fromQImage(const QImage& q) { return toImage(bytesOf(q)); }

QImage toQImage(Rgb8 x) {
    if (x.data.empty()) return {};
    auto* px = new std::vector<uint8_t>(std::move(x.data));
    return QImage(px->data(), x.width, x.height, qsizetype(x.width) * 3, QImage::Format_RGB888,
                  [](void* p) { delete static_cast<std::vector<uint8_t>*>(p); }, px);
}

QImage toQImage(const Image& x) { return toQImage(toRgb8(x)); }

Settings demoGrade() {
    const auto& stocks = appStocks();
    int gold = 0;
    for (size_t i = 0; i < stocks.size(); ++i)
        if (stocks[i].key == "GOLD_200") gold = int(i) + 1;
    // engine.stock_recipe(GOLD_200), then Physical=1, Chroma=35, Size=4, Seed=42 (main.Desk.demo).
    return withStock(Settings({{"Stock", gold}, {"Grain", 32}, {"Size", 4}, {"Chroma", 35}, {"Halation", 18},
                               {"Bloom", 10}, {"Physical", 1}, {"Seed", 42}}),
                     stocks);
}

QImage GraphImageProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
    const QImage chart(QString::fromStdString(shareDir() + "/Test_chart.png"));
    const bool edit = grade && id.startsWith("grade/");
    if ((id != "chart" && !edit) || chart.isNull()) return {};  // no exceptions across the image loader thread
    const QSize box = requestedSize.isValid() ? requestedSize : QSize(1100, 1100);
    const QImage proxy = chart.scaled(box.boundedTo(chart.size()), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    FrameInfo f;
    f.span = std::max(chart.width(), chart.height());
    QImage out;
    try {
        out = toQImage(graph.run8(bytesOf(proxy), edit ? grade->graded() : demoGrade(), f));
    } catch (const std::exception& e) {
        qWarning("graph: %s", e.what());
        return {};
    }
    if (size) *size = out.size();
    return out;
}

Desk* setupEngine(QQmlEngine& engine) {
    // The pixel theme's faces (OFL, app/fonts), and a settings home for Theme's saved colour mode.
    for (const char* f : {":/qt/qml/Lumen/fonts/PixelifySans.ttf", ":/qt/qml/Lumen/fonts/Silkscreen-Regular.ttf"})
        if (QFontDatabase::addApplicationFont(f) < 0) qWarning("Lumen: font %s not loaded", f);
    if (QCoreApplication::organizationName().isEmpty()) QCoreApplication::setOrganizationName("Lumen Desk");
    // The transport first: children are deleted in creation order, and its decode threads (joined in
    // its destructor) call into the grade.
    auto* transport = new Transport(&engine);
    auto* grade = new GradeModel(&engine);
    engine.rootContext()->setContextProperty("grade", grade);
    engine.addImageProvider("graph", new GraphImageProvider(grade));
    auto* viewer = new Viewer(&engine);
    engine.rootContext()->setContextProperty("viewer", viewer);
    engine.addImageProvider("viewer", new ViewerImages(viewer));
    QObject::connect(grade, &GradeModel::changed, viewer, [grade, viewer] { viewer->setGrade(grade->graded()); });
    auto* desk = new Desk(*grade, *viewer, &engine);
    engine.rootContext()->setContextProperty("desk", desk);
    engine.rootContext()->setContextProperty("transport", transport);
    auto* developer = new FilmDeveloper(*desk, *grade, *viewer, &engine);
    engine.rootContext()->setContextProperty("developer", developer);
    engine.addImageProvider("developer", new DeveloperImages(developer));
    engine.addImageProvider("motion", new MotionImageProvider(transport));
    // main.Desk.load: opened media reaches the transport with the edit's trims, the playhead at the
    // in point (a still leaves it unloaded, as 1.0 hides it). Seek and playback frames render with the
    // grade at their time (preview.Preview), and trims edited in the transport are saved with the edit.
    transport->gradeAt = [grade](double t) { return grade->gradedAt(t); };
    QObject::connect(desk, &Desk::opened, transport, [desk, transport] {
        const auto range = desk->range();
        transport->loadProbed(desk->mediaInfo());
        if (!transport->loaded()) return;
        transport->setInPoint(range[0]);
        transport->setOutPoint(range[1]);
        transport->seek(range[0]);
    });
    // main.Desk.warn: "Out must follow In", seek and playback decode failures.
    QObject::connect(transport, &Transport::failed, desk, &Desk::warning);
    QObject::connect(transport, &Transport::trimChanged, desk, [desk, transport] {
        if (transport->loaded()) desk->setRange(transport->inPoint(), transport->outPoint());
    });
    // The playhead is the keyframe time (main.Desk.raw_time: the frame on screen), and the canvas of
    // Develop and Film Lab shows that frame (main.Desk.paint). Playback frames reach it when it stops.
    auto toViewer = [transport, viewer, desk, sent = std::make_shared<std::pair<QString, double>>()] {
        Rgb8 frame = transport->source();
        const std::pair<QString, double> now{desk->mediaPath(), transport->frameTime()};
        if (!frame.width || now == *sent) return;  // a re-render of the same frame: the grade reaches it
        *sent = now;
        viewer->setFrame(std::move(frame), transport->frame(), transport->span());
    };
    QObject::connect(transport, &Transport::frameChanged, grade, [grade, transport, toViewer] {
        grade->setTime(transport->frameTime());
        if (!transport->playing()) toViewer();
    });
    QObject::connect(transport, &Transport::playingChanged, viewer, [transport, toViewer] {
        if (!transport->playing()) toViewer();
    });
    // Keyframe markers on the scrubber (keyframes.times); in Motion an edit re-renders the paused frame.
    QObject::connect(grade, &GradeModel::changed, transport, [grade, transport, desk] {
        QVariantList times;
        for (double t : keyTimes(grade->keyframes())) times.append(t);
        if (times != transport->keyTimes()) transport->setKeyTimes(times);
        if (desk->workspace() == 3) transport->regrade();
    });
    QObject::connect(desk, &Desk::changed, transport, [desk, transport] {
        if (desk->workspace() == 3) transport->regrade();
    });
    // ponytail: until media is opened the canvas shows 1.0's test chart with the demo grade.
    const QImage chart(QString::fromStdString(shareDir() + "/Test_chart.png"));
    if (chart.isNull()) return desk;
    try {
        const QImage proxy = chart.scaled(QSize(1100, 1100).boundedTo(chart.size()), Qt::KeepAspectRatio,
                                          Qt::SmoothTransformation);
        viewer->setSource(bytesOf(proxy), grade->graded(), 0, std::max(chart.width(), chart.height()), bytesOf(chart), true);
    } catch (const std::exception& e) {
        qWarning("viewer: %s", e.what());
    }
    return desk;
}
