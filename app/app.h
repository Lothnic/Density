#pragma once
// Backend bindings for the QML app (docs/2.0.md "Lanes"): image providers and QObject models
// registered on the engine. Shared by lumendesk and the offscreen smoke test.
#include <QQmlEngine>
#include <QQuickImageProvider>
#include "grade.h"
#include "export.h"
#include "graph.h"

// image://graph/chart: Test_chart.png through Graph with 1.0's demo grade (main.Desk.demo), rendered
// as a proxy fitting the requested size (1100 px long side by default) with the full-size grain span.
// image://graph/grade/<revision>: the same with the grade being edited.
class GraphImageProvider : public QQuickImageProvider {
public:
    explicit GraphImageProvider(const GradeModel* grade = nullptr)
        : QQuickImageProvider(QQuickImageProvider::Image), grade(grade) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;

private:
    Graph graph;  // The chart provider never needs a device.
    const GradeModel* grade;
};

// Image <-> QImage (8-bit RGB, values clipped and rounded as 1.0 to_image).
Rgb8 bytesOf(const QImage& q);
Image fromQImage(const QImage& q);
QImage toQImage(Rgb8 x);  // takes the pixels over
QImage toQImage(const Image& x);
// 1.0 main.Desk.demo grade with the stock resolved against the registry.
Settings demoGrade();

class Desk;
// Adds the providers, the `grade` model and the Desk controller ("desk"), owned by the engine,
// before Main.qml loads.
Desk* setupEngine(QQmlEngine& engine);
