#pragma once
// Backend bindings for the QML app (docs/2.0.md "Lanes"): image providers and QObject models
// registered on the engine. Shared by lumendesk and the offscreen smoke test.
#include <QQmlEngine>
#include <QQuickImageProvider>
#include "graph.h"

// image://graph/chart: Test_chart.png through Graph with 1.0's demo grade (main.Desk.demo), rendered
// as a proxy fitting the requested size (1100 px long side by default) with the full-size grain span.
class GraphImageProvider : public QQuickImageProvider {
public:
    GraphImageProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;

private:
    Graph graph;
};

// Image <-> QImage (8-bit RGB, values clipped and rounded as 1.0 to_image).
Image fromQImage(const QImage& q);
QImage toQImage(const Image& x);
// 1.0 main.Desk.demo grade with the stock resolved against the registry.
Settings demoGrade();

class Desk;
// Adds the providers and the Desk controller ("desk", owned by the engine) before Main.qml loads.
Desk* setupEngine(QQmlEngine& engine);
