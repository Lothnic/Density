#include "motion.h"
#include <QMediaDevices>
#include <QAudioDevice>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include "app.h"
#include "frames.h"
#include "colour.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}

// ---- AudioStream ----------------------------------------------------------------------------

struct AudioStream::State {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    SwrContext* swr = nullptr;
    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    int stream = -1, rate, channels;
    double t0 = 0, tb = 0, start;
    int64_t emitted = 0;  // sample frames produced (queued or read)
    std::deque<int16_t> out;
    bool eof = false;
    ~State() {
        swr_free(&swr);
        av_frame_free(&frame);
        av_packet_free(&pkt);
        avcodec_free_context(&dec);
        avformat_close_input(&fmt);
    }
    bool decodeMore() {
        for (;;) {
            const int r = avcodec_receive_frame(dec, frame);
            if (r == AVERROR_EOF) return false;
            if (r == 0) break;
            if (av_read_frame(fmt, pkt) < 0) {
                avcodec_send_packet(dec, nullptr);
                continue;
            }
            if (pkt->stream_index == stream) avcodec_send_packet(dec, pkt);
            av_packet_unref(pkt);
        }
        std::vector<int16_t> buf(size_t(swr_get_out_samples(swr, frame->nb_samples) + 32) * channels);
        uint8_t* dst[1] = {reinterpret_cast<uint8_t*>(buf.data())};
        const int n = swr_convert(swr, dst, int(buf.size() / channels), const_cast<const uint8_t**>(frame->extended_data),
                                  frame->nb_samples);
        if (n <= 0) return true;
        // Place the block on the file timeline: pad a gap (or a late-starting stream) with silence,
        // drop what lies before `start`. After the first block only drift over 20 ms is corrected.
        const int64_t queued = emitted + int64_t(out.size()) / channels;
        const double at = frame->best_effort_timestamp == AV_NOPTS_VALUE ? start + double(queued) / rate
                                                                          : frame->best_effort_timestamp * tb - t0;
        int64_t offset = std::llround((at - start) * rate) - queued;
        if (queued && std::abs(offset) < rate / 50) offset = 0;
        // A timestamp jump (TS discontinuity, concatenated capture) pads at most 10 s per block;
        // the next block pads again once that has played, so memory stays bounded.
        offset = std::min<int64_t>(offset, int64_t(rate) * 10);
        if (offset > 0) out.insert(out.end(), size_t(offset) * channels, 0);
        const int skip = int(std::min<int64_t>(n, std::max<int64_t>(0, -offset)));
        out.insert(out.end(), buf.begin() + ptrdiff_t(skip) * channels, buf.begin() + ptrdiff_t(n) * channels);
        return true;
    }
};

AudioStream::AudioStream(const std::filesystem::path& path, double start, int rate, int channels) {
    auto* s = new State{};
    s->rate = rate, s->channels = channels, s->start = start;
    state_ = s;
    if (avformat_open_input(&s->fmt, path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(s->fmt, nullptr) < 0 ||
        (s->stream = av_find_best_stream(s->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0)) < 0) {
        delete s;
        state_ = nullptr;
        return;
    }
    AVStream* st = s->fmt->streams[s->stream];
    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    s->dec = avcodec_alloc_context3(codec);
    AVChannelLayout layout;
    av_channel_layout_default(&layout, channels);
    if (!codec || avcodec_parameters_to_context(s->dec, st->codecpar) < 0 || avcodec_open2(s->dec, codec, nullptr) < 0 ||
        swr_alloc_set_opts2(&s->swr, &layout, AV_SAMPLE_FMT_S16, rate, &s->dec->ch_layout, s->dec->sample_fmt,
                            s->dec->sample_rate, 0, nullptr) < 0 ||
        swr_init(s->swr) < 0) {
        delete s;
        state_ = nullptr;
        return;
    }
    s->t0 = s->fmt->start_time == AV_NOPTS_VALUE ? 0 : s->fmt->start_time / double(AV_TIME_BASE);
    s->tb = av_q2d(st->time_base);
    if (start > 0) av_seek_frame(s->fmt, s->stream, int64_t((start + s->t0) / s->tb), AVSEEK_FLAG_BACKWARD);
}

AudioStream::~AudioStream() { delete state_; }

std::vector<int16_t> AudioStream::read(int frames) {
    State& s = *state_;
    const size_t want = size_t(frames) * s.channels;
    while (s.out.size() < want && !s.eof) s.eof = !s.decodeMore();
    const size_t n = std::min(want, s.out.size());
    std::vector<int16_t> r(s.out.begin(), s.out.begin() + ptrdiff_t(n));
    s.out.erase(s.out.begin(), s.out.begin() + ptrdiff_t(n));
    s.emitted += int64_t(n) / s.channels;
    return r;
}

// ---- Transport ------------------------------------------------------------------------------

namespace {
double ms(double t) { return std::round(t * 1000) / 1000; }
}

Transport::Transport(QObject* parent) : QObject(parent) {
    seeker_ = std::thread([this] { seekWorker(); });
    tick_.setInterval(5);
    connect(&tick_, &QTimer::timeout, this, [this] {
        clock_ = clock();
        feedAudio();
    });
}

Transport::~Transport() {
    stopPlayback();
    {
        std::lock_guard g(lock_);
        quit_ = true;
    }
    wake_.notify_all();
    seeker_.join();
    analysis_.waitForDone();
}

QString Transport::readout() const {  // transport.readout
    const double f = info_ ? fps() : 1;
    return QString("%1 s%2   ·   frame %3").arg(position_, 0, 'f', 3).arg(seeking_ ? " …" : "").arg(frameIndex(pts_, f, position_));
}

void Transport::setPosition(double t) {
    position_ = ms(t);
    emit positionChanged();
}

void Transport::setInPoint(double t) {
    in_ = std::clamp(t, 0., duration());
    emit trimChanged();
}

void Transport::setOutPoint(double t) {
    out_ = std::clamp(t, 0., duration());
    emit trimChanged();
}

void Transport::setKeyTimes(const QVariantList& t) {
    keyTimes_ = t;
    emit keyTimesChanged();
}

QImage Transport::image() const {
    std::lock_guard g(imageLock_);
    return image_;
}

Rgb8 Transport::source() const {
    std::lock_guard g(imageLock_);
    return source_;
}

void Transport::regrade() {
    if (!info_ || playing_ || seeking_ || !gradeAt || image().isNull()) return;
    const Settings s = gradeAt(rawTime_);
    if (s.numbers() == shownGrade_.numbers() && s.texts() == shownGrade_.texts()) return;
    seek(rawTime_);
}

void Transport::load(const QString& path) {
    try {
        loadProbed(probe(path.toStdString()));
    } catch (const std::exception& e) {
        emit failed(e.what());
    }
}

void Transport::loadProbed(const MediaInfo& m) {
    stop();
    {
        std::lock_guard g(lock_);
        ++generation_;
        pending_.reset();
        path_ = m.path;
    }
    info_.reset();
    pts_.clear();
    peaks_.clear();
    rawTime_ = in_ = out_ = 0;
    frame_ = 0;
    {
        std::lock_guard g(imageLock_);
        image_ = {};
        source_ = {};
    }
    if (m.still) {  // 1.0 hides the transport for photos
        setPosition(0);
        emit loadedChanged();
        emit trimChanged();
        emit waveChanged();
        return;
    }
    info_ = m;
    out_ = m.duration;
    setPosition(0);
    emit loadedChanged();
    emit trimChanged();
    emit waveChanged();
    const std::string p = m.path;
    analysis_.start([this, p] {
        std::vector<double> pts;
        std::vector<float> wave;
        try { pts = timestamps(p); } catch (const std::exception&) {}
        try { wave = audioPeaks(p); } catch (const std::exception&) {}
        QMetaObject::invokeMethod(this, [this, p, pts = std::move(pts), wave = std::move(wave)] {
            if (!info_ || info_->path != p) return;
            pts_ = pts, peaks_ = wave;
            emit waveChanged();
            emit positionChanged();
        }, Qt::QueuedConnection);
    });
    seek(0);
}

void Transport::scrub(double seconds) {
    position_ = ms(seconds);  // readout follows the handle; the frame waits for release
    emit positionChanged();
}

void Transport::seek(double seconds) {  // main.Desk.seek
    if (!info_) return;
    const double f = fps();
    double t = std::min(seconds, std::max(0., duration() - 1 / f));
    t = ::frameTime(pts_, f, frameIndex(pts_, f, t));
    stop();
    seeking_ = true;
    {
        std::lock_guard g(lock_);
        ++generation_;
        pending_ = t;
    }
    wake_.notify_one();
    setPosition(t);
}

void Transport::step(int n) {  // main.Desk.frame_ms: from the newest target, so keys accumulate
    if (!info_) return;
    const double f = fps();
    seek(ms(::frameTime(pts_, f, frameIndex(pts_, f, position_) + n)));
}

void Transport::stop() {  // main.Desk.stop
    stopPlayback();
    {
        std::lock_guard g(lock_);
        ++generation_;
        pending_.reset();
    }
    if (seeking_) {
        seeking_ = false;
        setPosition(rawTime_);
    }
}

void Transport::show(Shown s, double t) {
    shownGrade_ = std::move(s.grade);
    {
        std::lock_guard g(imageLock_);
        image_ = std::move(s.image);
        source_ = std::move(s.source);
    }
    rawTime_ = t;
    frame_ = int(std::lround(t * fps()));
    ++shown_;
    setPosition(t);
    emit frameChanged();
}

Transport::Shown Transport::render(const Graph& g, Rgb8 img, double t, const MediaInfo& m, Tube* tube) const {
    Shown out{{}, std::move(img), gradeAt ? gradeAt(t) : Settings()};
    const Settings& s = out.grade;
    if (tube && s.effective().integer("Renderer") == 2) {
        const Settings e = s.effective();
        out.image = toQImage(tube->read(InputSpaceStage().apply(toImage(out.source), e, {}), e, 1. / playRate, g.selectedBackend()));
    } else if (!s.isDefault()) {
        FrameInfo f;
        f.frame = int(temporal::exposure(std::lround(t * m.fps.value()), m.fps.num, m.fps.den, s));
        f.span = std::max(m.width, m.height);
        out.image = toQImage(g.run8(out.source, s, f));
    } else {
        out.image = toQImage(Rgb8(out.source));
    }
    return out;
}

void Transport::seekWorker() {  // preview.Seek on preview.Latest
    std::unique_ptr<VideoDecoder> dec;
    std::optional<Graph> seekGraph;
    for (;;) {
        std::unique_lock g(lock_);
        wake_.wait(g, [this] { return quit_ || pending_; });
        if (quit_) return;
        const double t = *pending_;
        const uint64_t gen = generation_;
        const std::string path = path_;
        pending_.reset();
        g.unlock();
        ++seekDecodes;
        Shown q;
        std::string error;
        try {
            if (!dec || dec->info().path != path) dec = std::make_unique<VideoDecoder>(path, seekWidth);
            if (!seekGraph) seekGraph.emplace(renderBackend());
            q = render(*seekGraph, dec->frameAt8(t), t, dec->info());
        } catch (const std::exception& e) {
            error = e.what();
        }
        QMetaObject::invokeMethod(this, [this, gen, t, q = std::move(q), error]() mutable {
            if (gen != generation_) return;  // superseded: drop frames and errors alike
            seeking_ = false;
            if (!error.empty()) {
                setPosition(rawTime_);
                emit failed(QString::fromStdString(error));
                return;
            }
            show(std::move(q), t);
        }, Qt::QueuedConnection);
    }
}

void Transport::togglePlay() {  // main.Desk.toggle
    if (!info_) return;
    if (playing_) {
        stop();
        return;
    }
    if (in_ >= out_) {
        emit failed("Out must follow In");
        return;
    }
    const double t = position_, from = in_ <= t && t < out_ - .09 ? t : in_;
    stop();
    playFrom_ = from;
    clock_ = from;
    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (info_->audio && !device.isNull()) {
        QAudioFormat format = device.preferredFormat();
        format.setSampleFormat(QAudioFormat::Int16);
        if (!device.isFormatSupported(format)) format.setSampleRate(48000), format.setChannelCount(2);
        audio_ = std::make_unique<AudioStream>(info_->path, from, format.sampleRate(), format.channelCount());
        if (audio_->valid()) {
            audioChannels_ = format.channelCount();
            sink_ = new QAudioSink(device, format, this);
            if (qEnvironmentVariableIsSet("LUMEN_MUTE")) sink_->setVolume(0);  // tests: keep the A/V clock, no sound
            audioOut_ = sink_->start();
            feedAudio();
        }
    }
    wall_.start();
    playing_ = true;
    playStop_ = false;
    const uint64_t gen = ++playGen_;
    player_ = std::thread([this, path = info_->path, from, to = out_, gen] { playWorker(path, from, to, gen); });
    tick_.start();
    emit playingChanged();
}

double Transport::clock() const {
    // ponytail: processedUSecs counts audio handed to the device, so the picture leads the sound by
    // the device buffer (tens of ms on PipeWire). Subtract the sink latency here if that shows.
    const bool audible = sink_ && sink_->error() == QAudio::NoError && (sink_->processedUSecs() > 0 || wall_.elapsed() < 500);
    return playFrom_ + (audible ? sink_->processedUSecs() / 1e6 : wall_.elapsed() / 1e3);
}

void Transport::feedAudio() {
    if (!audioOut_) return;
    const int frameBytes = 2 * audioChannels_;
    while (sink_->bytesFree() >= frameBytes * 256) {
        const auto s = audio_->read(int(std::min<qsizetype>(sink_->bytesFree() / frameBytes, 4096)));
        if (s.empty()) break;
        audioOut_->write(reinterpret_cast<const char*>(s.data()), qint64(s.size()) * 2);
    }
}

void Transport::playWorker(std::string path, double from, double to, uint64_t gen) {  // main.Desk.tick, clocked
    const Graph graph(renderBackend());
    Tube tube;  // preview.Preview: Renderer 2 keeps the target's charge across playback frames
    try {
        VideoDecoder dec(path, playWidth);
        dec.open(from, to, {playRate, 1});
        Rgb8 img;
        for (int k = 0; !playStop_ && dec.next(img); ++k) {
            const double t = from + double(k) / playRate;
            if (clock_ > t + 1. / playRate) {  // late: skip rather than drift from the sound
                ++droppedFrames;
                continue;
            }
            Shown q = render(graph, std::move(img), t, dec.info(), &tube);
            while (!playStop_ && clock_ < t) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (playStop_) return;
            QMetaObject::invokeMethod(this, [this, gen, q = std::move(q), t]() mutable {
                if (gen == playGen_ && playing_) show(std::move(q), t);
            }, Qt::QueuedConnection);
        }
        if (playStop_) return;
        QMetaObject::invokeMethod(this, [this, gen] {
            if (gen == playGen_ && playing_) stop();
        }, Qt::QueuedConnection);
    } catch (const std::exception& e) {
        const QString message = e.what();
        QMetaObject::invokeMethod(this, [this, gen, message] {
            if (gen != playGen_ || !playing_) return;
            stop();
            emit failed(message);
        }, Qt::QueuedConnection);
    }
}

void Transport::stopPlayback() {
    playStop_ = true;
    if (player_.joinable()) player_.join();
    tick_.stop();
    if (sink_) {
        sink_->stop();
        delete sink_;
    }
    sink_ = nullptr;
    audioOut_ = nullptr;
    audio_.reset();
    if (playing_) {
        playing_ = false;
        ++playGen_;
        emit playingChanged();
    }
}

QVariantList Transport::waveColumns(int width) const {  // transport.Wave.paintEvent
    QVariantList cols;
    const int n = int(peaks_.size());
    if (!n || width < 2 || !duration()) return cols;
    const int span = std::min(n, std::max(1, int(std::lround(duration() * 8000 / 80))));
    std::vector<int> edges(static_cast<size_t>(width));
    for (int x = 0; x < width; ++x) edges[size_t(x)] = std::min(int(double(span) * x / width), n - 1);
    for (int x = 0; x < width; ++x) {  // numpy.maximum.reduceat
        const int a = edges[size_t(x)], b = x + 1 < width ? edges[size_t(x) + 1] : n;
        cols.append(a < b ? *std::max_element(peaks_.begin() + a, peaks_.begin() + b) : peaks_[size_t(a)]);
    }
    return cols;
}

QImage MotionImageProvider::requestImage(const QString&, QSize* size, const QSize& requested) {
    QImage q = transport->image();
    if (q.isNull()) return {};
    if (requested.isValid()) q = q.scaled(requested, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (size) *size = q.size();
    return q;
}
