// Weak stand-ins for the media.h and keyframes.h calls exportMedia makes, so test_export runs
// before those lanes merge. The real lane definitions are strong and win at link time.
// ponytail: delete this file once api/media and api/keyframes are implemented on next.
// Stills are 8-bit RGB through OpenImageIO; video is decoded at source rate and size, no rotation.
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}
#include <OpenImageIO/imageio.h>
#include <stdexcept>
#include "keyframes.h"
#include "media.h"

#define WEAK __attribute__((weak))

WEAK Settings evaluate(const Settings& p, const Keyframes&, double) { return p; }

WEAK MediaInfo probe(const std::filesystem::path& path) {
    MediaInfo m;
    m.path = std::filesystem::absolute(path).string();
    const std::string ext = path.extension().string();
    if (ext != ".mp4" && ext != ".mov" && ext != ".mkv") {
        auto in = OIIO::ImageInput::open(m.path);
        if (!in) throw std::invalid_argument("unreadable " + m.path);
        m.width = in->spec().width;
        m.height = in->spec().height;
        return m;
    }
    AVFormatContext* f = nullptr;
    if (avformat_open_input(&f, m.path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(f, nullptr) < 0)
        throw std::invalid_argument("unreadable " + m.path);
    m.still = false;
    for (unsigned i = 0; i < f->nb_streams; ++i) {
        AVStream* s = f->streams[i];
        if (s->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) m.audio = true;
        if (s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !m.width) {
            m.width = s->codecpar->width;
            m.height = s->codecpar->height;
            m.fps = {s->avg_frame_rate.num, s->avg_frame_rate.den};
            m.duration = s->duration > 0 ? s->duration * av_q2d(s->time_base) : f->duration / double(AV_TIME_BASE);
        }
    }
    avformat_close_input(&f);
    return m;
}

WEAK Image decodeStill(const std::filesystem::path& path) {
    auto in = OIIO::ImageInput::open(path.string());
    if (!in) throw std::invalid_argument("unreadable " + path.string());
    const OIIO::ImageSpec& spec = in->spec();
    std::vector<uint8_t> px(size_t(spec.width) * spec.height * spec.nchannels);
    in->read_image(0, 0, 0, spec.nchannels, OIIO::TypeDesc::UINT8, px.data());
    Image im(spec.width, spec.height);
    for (size_t i = 0; i < size_t(spec.width) * spec.height; ++i)
        for (int c = 0; c < 3; ++c) im.data[i * 3 + c] = px[i * spec.nchannels + std::min(c, spec.nchannels - 1)] / 255.f;
    return im;
}

struct VideoDecoder::State {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    SwsContext* sws = nullptr;
    int index = -1;
    double start = 0, end = 0, base = 0;
    ~State() {
        sws_freeContext(sws);
        av_frame_free(&frame);
        av_packet_free(&pkt);
        avcodec_free_context(&dec);
        avformat_close_input(&fmt);
    }
};

WEAK VideoDecoder::VideoDecoder(const std::filesystem::path& path, int) : info_(probe(path)) {}
WEAK VideoDecoder::~VideoDecoder() { delete state_; }

WEAK void VideoDecoder::open(double start, double end, Rational) {
    delete state_;
    State* s = state_ = new State;
    s->start = start;
    s->end = end;
    if (avformat_open_input(&s->fmt, info_.path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(s->fmt, nullptr) < 0)
        throw std::invalid_argument("Video decoding failed");
    s->index = av_find_best_stream(s->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    AVStream* st = s->fmt->streams[s->index];
    const AVCodec* c = avcodec_find_decoder(st->codecpar->codec_id);
    s->dec = avcodec_alloc_context3(c);
    avcodec_parameters_to_context(s->dec, st->codecpar);
    if (avcodec_open2(s->dec, c, nullptr) < 0) throw std::invalid_argument("Video decoding failed");
    s->base = s->fmt->start_time == AV_NOPTS_VALUE ? 0 : s->fmt->start_time / double(AV_TIME_BASE);
    av_seek_frame(s->fmt, -1, int64_t((start + s->base) * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
}

WEAK bool VideoDecoder::next(Image& out) {
    State* s = state_;
    for (;;) {
        int r = avcodec_receive_frame(s->dec, s->frame);
        if (r == AVERROR(EAGAIN)) {
            while ((r = av_read_frame(s->fmt, s->pkt)) >= 0 && s->pkt->stream_index != s->index) av_packet_unref(s->pkt);
            avcodec_send_packet(s->dec, r < 0 ? nullptr : s->pkt);
            av_packet_unref(s->pkt);
            continue;
        }
        if (r < 0) return false;
        const double t = s->frame->best_effort_timestamp * av_q2d(s->fmt->streams[s->index]->time_base) - s->base;
        if (t < s->start - .0005) continue;
        if (t >= s->end - .0005) return false;
        const int w = s->frame->width, h = s->frame->height;
        s->sws = sws_getCachedContext(s->sws, w, h, AVPixelFormat(s->frame->format), w, h, AV_PIX_FMT_RGB24, SWS_BICUBIC,
                                      nullptr, nullptr, nullptr);
        std::vector<uint8_t> rgb(size_t(w) * h * 3);
        uint8_t* dst[1] = {rgb.data()};
        const int stride[1] = {w * 3};
        sws_scale(s->sws, s->frame->data, s->frame->linesize, 0, h, dst, stride);
        out = Image(w, h);
        for (size_t i = 0; i < rgb.size(); ++i) out.data[i] = rgb[i] / 255.f;
        return true;
    }
}
