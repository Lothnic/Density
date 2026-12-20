// Stand-in for the media.h video parts the Motion transport needs (probe, VideoDecoder, timestamps,
// frameIndex/frameTime, audioPeaks) until the media lane lands.
// ponytail: delete this file when w2-media merges; its api/media implementation replaces it. No
// rotation and no stills here.
#include <algorithm>
#include <climits>
#include <cmath>
#include <set>
#include <stdexcept>
#include "media.h"
#include "motion.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

namespace {
constexpr double eps = .0005;  // transport.EPS: the scrubber holds whole milliseconds

struct Demux {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    int stream = -1;
    double t0 = 0, tb = 0;  // file start (ffmpeg -ss origin) and stream time base
    explicit Demux(const std::filesystem::path& path, bool decoder = true) {
        if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) throw std::runtime_error("Unsupported media");
        if (avformat_find_stream_info(fmt, nullptr) < 0) throw std::runtime_error("Unsupported media");
        for (unsigned i = 0; i < fmt->nb_streams; ++i)
            if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                !(fmt->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
                stream = int(i);
                break;
            }
        if (stream < 0) return;
        t0 = fmt->start_time == AV_NOPTS_VALUE ? 0 : fmt->start_time / double(AV_TIME_BASE);
        tb = av_q2d(fmt->streams[stream]->time_base);
        if (!decoder) return;
        const AVCodec* codec = avcodec_find_decoder(fmt->streams[stream]->codecpar->codec_id);
        dec = avcodec_alloc_context3(codec);
        if (!codec || avcodec_parameters_to_context(dec, fmt->streams[stream]->codecpar) < 0 || avcodec_open2(dec, codec, nullptr) < 0)
            throw std::runtime_error("Video decoding failed");
    }
    ~Demux() {
        avcodec_free_context(&dec);
        avformat_close_input(&fmt);
    }
    double time(const AVFrame* f) const { return f->best_effort_timestamp * tb - t0; }
    // Next decoded frame into f; false at the end.
    bool decode(AVFrame* f) {
        AVPacket* pkt = av_packet_alloc();
        for (;;) {
            const int r = avcodec_receive_frame(dec, f);
            if (r == 0) break;
            if (r == AVERROR_EOF) { av_packet_free(&pkt); return false; }
            if (av_read_frame(fmt, pkt) < 0) { avcodec_send_packet(dec, nullptr); continue; }
            if (pkt->stream_index == stream) avcodec_send_packet(dec, pkt);
            av_packet_unref(pkt);
        }
        av_packet_free(&pkt);
        return true;
    }
    void seek(double t) {
        av_seek_frame(fmt, stream, int64_t(std::floor((std::max(0., t) + t0) / tb)), AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec);
    }
};
}  // namespace

MediaInfo probe(const std::filesystem::path& path) {
    Demux d(path, false);
    MediaInfo m;
    m.path = std::filesystem::absolute(path).string();
    for (unsigned i = 0; i < d.fmt->nb_streams; ++i) m.audio |= d.fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
    const std::string demuxer = d.fmt->iformat->name;
    if (d.stream < 0 || demuxer.find("image") != std::string::npos || demuxer.find("_pipe") != std::string::npos) return m;
    const AVStream* s = d.fmt->streams[d.stream];
    m.still = false;
    m.width = s->codecpar->width;
    m.height = s->codecpar->height;
    m.duration = s->duration != AV_NOPTS_VALUE ? s->duration * d.tb : d.fmt->duration / double(AV_TIME_BASE);
    AVRational r = s->avg_frame_rate.num ? s->avg_frame_rate : s->r_frame_rate;
    av_reduce(&r.num, &r.den, r.num, r.den, INT_MAX);
    m.fps = {r.num, r.den};
    for (int64_t d = 1; r.den > 1001 && d <= 1001; ++d) {  // Fraction.limit_denominator(1001)
        const Rational c{std::llround(av_q2d(r) * d), d};
        if (std::abs(c.value() - av_q2d(r)) < std::abs(m.fps.value() - av_q2d(r)) || m.fps.den > 1001) m.fps = c;
    }
    if (!(m.fps.value() > 0 && m.fps.value() <= 240) || !(m.duration > 0)) throw std::runtime_error("Invalid clip timing");
    return m;
}

struct VideoDecoder::State {
    Demux d;
    int w, h;
    SwsContext* sws = nullptr;
    AVFrame *cur = av_frame_alloc(), *ahead = av_frame_alloc();
    bool haveCur = false, haveAhead = false;
    double start = 0, end = 0, rate = 0;
    int64_t k = 0;
    State(const std::filesystem::path& p, int width) : d(p) {
        if (d.stream < 0) throw std::runtime_error("Video decoding failed");
        w = d.dec->width, h = d.dec->height;
        if (width > 0) {  // media.Media.frames scaling
            const double f = std::min(1., double(width) / std::max(w, h));
            w = std::max(1, int(std::lround(w * f))), h = std::max(1, int(std::lround(h * f)));
        }
    }
    ~State() {
        sws_freeContext(sws);
        av_frame_free(&cur);
        av_frame_free(&ahead);
    }
    Image rgb(const AVFrame* f) {
        sws = sws_getCachedContext(sws, f->width, f->height, AVPixelFormat(f->format), w, h, AV_PIX_FMT_RGB24, SWS_BICUBIC,
                                   nullptr, nullptr, nullptr);
        std::vector<uint8_t> buf(size_t(w) * h * 3);
        uint8_t* dst[1] = {buf.data()};
        const int stride[1] = {w * 3};
        sws_scale(sws, f->data, f->linesize, 0, f->height, dst, stride);
        Image x(w, h);
        std::transform(buf.begin(), buf.end(), x.data.begin(), [](uint8_t v) { return v / 255.f; });
        return x;
    }
};

VideoDecoder::VideoDecoder(const std::filesystem::path& path, int width) : info_(probe(path)), state_(new State(path, width)) {}
VideoDecoder::~VideoDecoder() { delete state_; }

Image VideoDecoder::frameAt(double seconds) {
    State& s = *state_;
    const double target = std::max(0., seconds - eps);  // preview.Seek backs off half a millisecond
    s.d.seek(target);
    while (s.d.decode(s.cur))
        if (s.d.time(s.cur) >= target - 1e-6) return s.rgb(s.cur);
    throw std::runtime_error("No frame available at the selected time");
}

void VideoDecoder::open(double start, double end, Rational rate) {
    State& s = *state_;
    s.start = start, s.end = end, s.rate = rate.value(), s.k = 0;
    s.haveCur = s.haveAhead = false;
    s.d.seek(start - eps);
}

bool VideoDecoder::next(Image& frame) {
    State& s = *state_;
    if (s.rate <= 0) {  // source frames in [start, end)
        while (s.d.decode(s.cur)) {
            const double t = s.d.time(s.cur);
            if (t >= s.end) return false;
            if (t >= s.start - eps) return frame = s.rgb(s.cur), true;
        }
        return false;
    }
    // Resampled to `rate`: output k shows the source frame on screen at start + k / rate.
    const double t = s.start + s.k / s.rate;
    if (t >= s.end - 1e-9) return false;
    for (;;) {
        if (!s.haveAhead) {
            if (!s.d.decode(s.ahead)) break;
            s.haveAhead = true;
        }
        if (s.haveCur && s.d.time(s.ahead) > t + eps) break;
        std::swap(s.cur, s.ahead);
        s.haveCur = true, s.haveAhead = false;
    }
    if (!s.haveCur) return false;
    ++s.k;
    frame = s.rgb(s.cur);
    return true;
}

std::vector<double> timestamps(const std::filesystem::path& path) {
    Demux d(path, false);
    std::set<double> pts;
    AVPacket* pkt = av_packet_alloc();
    while (d.stream >= 0 && av_read_frame(d.fmt, pkt) >= 0) {
        if (pkt->stream_index == d.stream && pkt->pts != AV_NOPTS_VALUE) pts.insert(pkt->pts * d.tb - d.t0);
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    return {pts.begin(), pts.end()};
}

int frameIndex(const std::vector<double>& pts, double fps, double t) {
    if (!pts.empty()) return std::max(0, int(std::upper_bound(pts.begin(), pts.end(), t + eps) - pts.begin()) - 1);
    return std::max(0, int((t + eps) * fps));
}

double frameTime(const std::vector<double>& pts, double fps, int index) {
    if (!pts.empty()) return pts[size_t(std::clamp(index, 0, int(pts.size()) - 1))];
    return std::max(0, index) / fps;
}

std::vector<float> audioPeaks(const std::filesystem::path& path) {
    std::vector<float> peaks;
    AudioStream a(path, 0, 8000, 1);  // transport.RATE, mono
    if (!a.valid()) return peaks;
    for (std::vector<int16_t> s; !(s = a.read(80)).empty();) {  // transport.HOP: one peak per 10 ms
        int m = 0;
        for (int16_t v : s) m = std::max(m, std::abs(int(v)));
        peaks.push_back(m / 32768.f);
    }
    return peaks;
}
