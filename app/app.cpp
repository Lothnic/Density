#include "app.h"
#include <algorithm>
#include <cmath>
#include <QQmlContext>
#include "desk.h"
#include "lut.h"

Image fromQImage(const QImage& q) {
    const QImage rgb = q.convertToFormat(QImage::Format_RGB888);
    Image x(rgb.width(), rgb.height());
    for (int y = 0; y < rgb.height(); ++y) {
        const uchar* row = rgb.constScanLine(y);
        for (int i = 0; i < rgb.width() * 3; ++i) x.data[size_t(y) * rgb.width() * 3 + i] = row[i] / 255.f;
    }
    return x;
}

QImage toQImage(const Image& x) {
    QImage q(x.width, x.height, QImage::Format_RGB888);
    for (int y = 0; y < x.height; ++y) {
        uchar* row = q.scanLine(y);
        for (int i = 0; i < x.width * 3; ++i)
            row[i] = uchar(std::clamp(x.data[size_t(y) * x.width * 3 + i] * 255.f + .5f, 0.f, 255.f));
    }
    return q;
}

Settings demoGrade() {
    const auto stocks = loadStocks(shareDir(), profileDir());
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
        out = toQImage(graph.run(fromQImage(proxy), edit ? grade->graded() : demoGrade(), f));
    } catch (const std::exception& e) {
        qWarning("graph: %s", e.what());
        return {};
    }
    if (size) *size = out.size();
    return out;
}

Desk* setupEngine(QQmlEngine& engine) {
    auto* grade = new GradeModel(&engine);
    engine.rootContext()->setContextProperty("grade", grade);
    engine.addImageProvider("graph", new GraphImageProvider(grade));
    auto* desk = new Desk(*grade, &engine);
    engine.rootContext()->setContextProperty("desk", desk);
    return desk;
}
