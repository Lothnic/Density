#pragma once
// Motion workspace backend (1.0 main.Desk transport, preview.Seek, transport.py): clip scrubber with
// in/out trims, frame stepping by source PTS, seek coalescing, waveform, keyframe markers, and
// proxy playback (720 px at 12 fps, 1.0's preview rate) with audio through QAudioSink as the clock.
#include <QAudioSink>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QQuickImageProvider>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include "frames.h"
#include "export.h"
#include "graph.h"
#include "media.h"

// First audio stream of a file as interleaved int16 at `rate` Hz and `channels`, starting at
// `start` seconds of the file timeline (the -ss origin, as video frames): a stream that starts
// later is padded with silence, so sample i plays at start + i / rate.
class AudioStream {
public:
    AudioStream(const std::filesystem::path& path, double start, int rate, int channels);
    ~AudioStream();
    AudioStream(const AudioStream&) = delete;
    AudioStream& operator=(const AudioStream&) = delete;
    bool valid() const { return state_ != nullptr; }
    std::vector<int16_t> read(int frames);  // up to `frames` sample frames; empty at the end

private:
    struct State;
    State* state_ = nullptr;
};

class Transport : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)
    Q_PROPERTY(double duration READ duration NOTIFY loadedChanged)
    Q_PROPERTY(double fps READ fps NOTIFY loadedChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)  // scrubber, whole milliseconds
    Q_PROPERTY(int frame READ frame NOTIFY frameChanged)               // round(time * fps), as 1.0
    Q_PROPERTY(double frameTime READ frameTime NOTIFY frameChanged)    // time of the frame on screen
    Q_PROPERTY(QString readout READ readout NOTIFY positionChanged)
    Q_PROPERTY(bool seeking READ seeking NOTIFY positionChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(double inPoint READ inPoint WRITE setInPoint NOTIFY trimChanged)
    Q_PROPERTY(double outPoint READ outPoint WRITE setOutPoint NOTIFY trimChanged)
    Q_PROPERTY(QString frameUrl READ frameUrl NOTIFY frameChanged)
    Q_PROPERTY(bool hasWave READ hasWave NOTIFY waveChanged)
    Q_PROPERTY(QVariantList keyTimes READ keyTimes WRITE setKeyTimes NOTIFY keyTimesChanged)  // keyframes.times

public:
    explicit Transport(QObject* parent = nullptr);
    ~Transport() override;

    // The grade at media time t (keyframes evaluated, stock resolved), called on the decode threads.
    // Unset: frames show ungraded. Set it before the first load.
    std::function<Settings(double)> gradeAt;

    bool loaded() const { return info_.has_value(); }
    double duration() const { return info_ ? info_->duration : 0; }
    double fps() const { return info_ ? info_->fps.value() : 0; }
    double position() const { return position_; }
    int frame() const { return frame_; }
    double frameTime() const { return rawTime_; }
    QString readout() const;
    bool seeking() const { return seeking_; }
    bool playing() const { return playing_; }
    double inPoint() const { return in_; }
    double outPoint() const { return out_; }
    void setInPoint(double t);
    void setOutPoint(double t);
    QString frameUrl() const { return "image://motion/" + QString::number(shown_); }
    bool hasWave() const { return !peaks_.empty(); }
    QVariantList keyTimes() const { return keyTimes_; }
    void setKeyTimes(const QVariantList& t);
    QImage image() const;  // the frame on screen (any thread)
    Image source() const;  // the same frame ungraded, as decoded (1100 px after a seek, 720 in playback)
    int span() const { return info_ ? std::max(info_->width, info_->height) : 0; }
    // The grade changed: re-render the frame on screen when its grade differs (main.Desk.paint).
    void regrade();
    const std::vector<double>& pts() const { return pts_; }

    Q_INVOKABLE void load(const QString& path);
    void loadProbed(const MediaInfo& media);
    Q_INVOKABLE void scrub(double seconds);  // slider moved: readout only (1.0 sliderMoved)
    Q_INVOKABLE void seek(double seconds);   // slider released / typed time
    Q_INVOKABLE void step(int n);            // , . and arrows: n source frames from the newest target
    Q_INVOKABLE void goIn() { seek(in_); }
    Q_INVOKABLE void goOut() { seek(out_); }
    Q_INVOKABLE void setInHere() { setInPoint(position_); }
    Q_INVOKABLE void setOutHere() { setOutPoint(position_); }
    Q_INVOKABLE void togglePlay();
    Q_INVOKABLE void stop();
    Q_INVOKABLE QVariantList waveColumns(int width) const;  // transport.Wave column peaks 0..1

    std::atomic<int> seekDecodes{0};  // decodes the seek worker ran (coalescing check)
    std::atomic<int> droppedFrames{0};  // playback frames skipped to hold A/V sync
    double clock() const;               // playback media time (audio when audible, else wall clock)
    static constexpr int playWidth = 720, playRate = 12, seekWidth = 1100;  // main.Desk.toggle / Seek

signals:
    void loadedChanged();
    void positionChanged();
    void frameChanged();
    void playingChanged();
    void trimChanged();
    void waveChanged();
    void keyTimesChanged();
    void failed(const QString& message);  // 1.0 Desk.warn text

private:
    void setPosition(double t);
    struct Shown { QImage image; Image source; Settings grade; };
    void show(Shown s, double t);
    // preview.Preview.process: the graph, or with `tube` (playback) Renderer 2 carrying charge.
    Shown render(const Graph& g, Image img, double t, const MediaInfo& m, Tube* tube = nullptr) const;
    void seekWorker();
    void playWorker(std::string path, double from, double to, uint64_t gen);
    void feedAudio();
    void stopPlayback();

    std::optional<MediaInfo> info_;
    std::vector<double> pts_;
    std::vector<float> peaks_;
    QVariantList keyTimes_;
    double position_ = 0, rawTime_ = 0, in_ = 0, out_ = 0;
    int frame_ = 0;
    bool seeking_ = false, playing_ = false;
    uint64_t shown_ = 0;
    mutable std::mutex imageLock_;
    QImage image_;
    Image source_;
    Settings shownGrade_;  // what the frame on screen was rendered with (UI thread)
    // Seek and playback workers construct their graphs on demand.

    // Seek: preview.Latest, one decode in flight and only the newest target pending.
    std::mutex lock_;
    std::condition_variable wake_;
    std::optional<double> pending_;
    uint64_t generation_ = 0;
    std::string path_;
    bool quit_ = false;
    std::thread seeker_;

    // Playback: video on its own thread, presented against the clock; audio fed from the UI thread.
    std::thread player_;
    uint64_t playGen_ = 0;
    std::atomic<bool> playStop_{false};
    std::atomic<double> clock_{0};
    double playFrom_ = 0;
    QElapsedTimer wall_;
    QTimer tick_;
    QAudioSink* sink_ = nullptr;
    QIODevice* audioOut_ = nullptr;
    std::unique_ptr<AudioStream> audio_;
    int audioChannels_ = 0;
    QThreadPool analysis_;  // timestamps and peaks (transport._analyse)
};

// image://motion/<n>: the transport's current frame.
class MotionImageProvider : public QQuickImageProvider {
public:
    explicit MotionImageProvider(Transport* t) : QQuickImageProvider(QQuickImageProvider::Image), transport(t) {}
    QImage requestImage(const QString&, QSize* size, const QSize& requested) override;

private:
    Transport* transport;
};
