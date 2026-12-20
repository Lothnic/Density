#pragma once
// Microscope workspace backend (api/microscope.h): the region picked on the frame, the mode, and the
// latest render, served as image://microscope/<generation>. Renders run on a worker, latest only.
#include <QImage>
#include <QMutex>
#include <QQmlEngine>
#include <QRect>
#include <QThreadPool>
#include <QVector3D>
#include <QtQuick3D/QQuick3DInstancing>
#include "microscope.h"

class MicroscopeBackend : public QObject {
    Q_OBJECT
    QML_SINGLETON
    QML_ELEMENT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(int fullWidth READ fullWidth NOTIFY sourceChanged)
    Q_PROPERTY(int fullHeight READ fullHeight NOTIFY sourceChanged)
    Q_PROPERTY(QStringList modes READ modes CONSTANT)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(bool threeD READ threeD NOTIFY changed)
    Q_PROPERTY(QString sampleKind READ sampleKind NOTIFY changed)
    Q_PROPERTY(QList<int> magnifications READ magnifications CONSTANT)
    Q_PROPERTY(int magnification READ magnification WRITE setMagnification NOTIFY changed)
    Q_PROPERTY(QRect region READ region NOTIFY changed)
    Q_PROPERTY(QStringList layerNames READ layerNames NOTIFY changed)
    Q_PROPERTY(int layer READ layer WRITE setLayer NOTIFY changed)
    Q_PROPERTY(bool positive READ positive WRITE setPositive NOTIFY changed)
    Q_PROPERTY(bool developed READ developed WRITE setDeveloped NOTIFY changed)
    Q_PROPERTY(double umPerPixel READ umPerPixel NOTIFY changed)
    Q_PROPERTY(double scaleBarUm READ scaleBarUm NOTIFY changed)
    Q_PROPERTY(QVector3D boxSize READ boxSize NOTIFY rendered)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY rendered)
    Q_PROPERTY(QString device READ device NOTIFY rendered)
    Q_PROPERTY(QString imageUrl READ imageUrl NOTIFY rendered)
    Q_PROPERTY(QSize imageSize READ imageSize NOTIFY rendered)
    Q_PROPERTY(QString info READ info NOTIFY rendered)
    Q_PROPERTY(int instanceCount READ instanceCount NOTIFY instancesChanged)
    Q_PROPERTY(qulonglong crystalTotal READ crystalTotal NOTIFY rendered)
    Q_PROPERTY(int crystalLimit READ crystalLimit CONSTANT)

public:
    static constexpr int limit = 20000;  // instanced crystals at most; the box total is still reported
    static constexpr int view = 256;     // output pixels across the inspected region

    explicit MicroscopeBackend(QQmlEngine* engine);  // not default-constructible, so QML uses create()
    ~MicroscopeBackend() override;
    static MicroscopeBackend* create(QQmlEngine* engine, QJSEngine*);  // also adds image://microscope

    QString source() const { return source_; }
    void setSource(const QString& path);
    int fullWidth() const { return linear.width; }
    int fullHeight() const { return linear.height; }
    QStringList modes() const;
    QString mode() const { return mode_; }
    void setMode(const QString& m);
    bool threeD() const { return mode_ == "Crystals" || mode_ == "Cross-section"; }
    QString sampleKind() const;
    QList<int> magnifications() const { return {4, 16, 64, 256}; }
    int magnification() const { return scale; }
    void setMagnification(int m);
    QRect region() const;
    QStringList layerNames() const;
    int layer() const { return layer_; }
    void setLayer(int l);
    bool positive() const { return positive_; }
    void setPositive(bool p);
    bool developed() const { return developed_; }
    void setDeveloped(bool d);
    double umPerPixel() const;
    double scaleBarUm() const;
    QVector3D boxSize() const;
    bool busy() const { return pending > 0; }
    QString error() const { return error_; }
    QString device() const { return QString::fromStdString(result.device); }
    QString imageUrl() const { return generation ? QString("image://microscope/%1").arg(generation) : QString(); }
    QSize imageSize() const { return shown.size(); }
    QString info() const;
    int instanceCount() const { return int(visible().size()); }
    qulonglong crystalTotal() const { return result.inspect.total; }
    int crystalLimit() const { return limit; }

    void setGrade(const Settings& g);
    // Picks the region centred at (u, v), fractions of the full frame, and renders it.
    Q_INVOKABLE void pick(double u, double v);
    // The listed crystals the 3D view shows: the isolated layer (or all), in the box.
    std::vector<const Crystal*> visible() const;
    const float* box() const { return result.inspect.box; }
    QImage image() const;

signals:
    void sourceChanged();
    void changed();
    void rendered();
    void busyChanged();
    void instancesChanged();

private:
    void render();
    QImage compose(const MicroscopeResult& r) const;

    QString source_;
    Image linear;  // full frame, linear RGB
    Settings grade;
    QString mode_ = "Photo";
    int scale = 16, layer_ = -1;
    double cx = -1, cy = -1;  // region centre, image pixels; negative until picked
    bool positive_ = false, developed_ = true;
    MicroscopeResult result;
    QImage shown;
    mutable QMutex lock;  // shown, read by the image provider
    QString error_;
    int generation = 0, pending = 0;
    QThreadPool pool;
};

// Instance table of the listed crystals: position and size in the box (1 um = 10 scene units),
// coloured by layer, dimmed unless latent (before development) or developed (after).
class CrystalInstances : public QQuick3DInstancing {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(MicroscopeBackend* backend READ backend WRITE setBackend NOTIFY backendChanged)

public:
    MicroscopeBackend* backend() const { return backend_; }
    void setBackend(MicroscopeBackend* b);

signals:
    void backendChanged();

protected:
    QByteArray getInstanceBuffer(int* instanceCount) override;

private:
    MicroscopeBackend* backend_ = nullptr;
};
