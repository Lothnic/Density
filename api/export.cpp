// api/export.h: 1.0 stills.py, vcodec.py, media.Media.export and lutio.publish.
// Encoding goes through libavcodec/libavformat directly instead of an ffmpeg process; the
// encoder options, pixel formats, colour tags and audio policy are 1.0's.
#include "export.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#include <OpenImageIO/imageio.h>
#include <webp/mux.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <exception>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include "colour.h"
#include "frames.h"
#include "graph.h"

namespace {

// media._EncoderError: only encoder failures trigger a software retry.
struct EncoderError : std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};

const Encoder& encoder(const std::string& key) {
    for (const Encoder& e : encoders())
        if (key == e.key) return e;
    throw std::invalid_argument("Unknown encoder " + key);
}
const Codec* findCodec(const std::string& key) {
    for (const Codec& c : codecs())
        if (key == c.key) return &c;
    return nullptr;
}

// Temporary folder beside the target (tempfile.TemporaryDirectory(dir=...)), removed on exit.
struct TempDir {
    fs::path path;
    explicit TempDir(const fs::path& parent) {
        std::string t = (parent / "tmpXXXXXX").string();
        if (!mkdtemp(t.data())) throw fs::filesystem_error("temporary folder", parent, std::error_code(errno, std::generic_category()));
        path = t;
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// stills.as_float, then the 8-bit level a non-precise render returns (PIL image).
Image finish(Image x, bool precise) {
    if (!precise) return toImage(toRgb8(x));
#pragma omp parallel for
    for (float& v : x.data) v = std::isnan(v) ? 0.f : std::clamp(v, 0.f, 1.f);
    x.luma.clear();
    return x;
}

const std::string& outputSpace(const Settings& s) { return colourOutputs().at(size_t(s.integer("Output space", 0))); }

// `x`: an Image or Rgb8.
template <class Frame>
void writeImage(const fs::path& path, const Frame& x, OIIO::TypeDesc type, const std::vector<uint8_t>& icc,
                const char* compression) {
    auto out = OIIO::ImageOutput::create(path.string());
    if (!out) throw std::invalid_argument("Unsupported still format " + normalExtension(path));
    OIIO::ImageSpec spec(x.width, x.height, 3, type);
    if (!icc.empty()) spec.attribute("ICCProfile", OIIO::TypeDesc(OIIO::TypeDesc::UINT8, int(icc.size())), icc.data());
    if (compression) spec.attribute("Compression", compression);
    if (!out->open(path.string(), spec) || !out->write_image(OIIO::BaseTypeFromC<typename decltype(x.data)::value_type>::value, x.data.data()) || !out->close())
        throw std::runtime_error("could not write " + path.string() + ": " + out->geterror());
}

// OpenImageIO's WebP writer drops the profile; Pillow (1.0) embeds it as an ICCP chunk.
void embedWebpIcc(const fs::path& path, const std::vector<uint8_t>& icc) {
    std::string file;
    {
        std::ifstream f(path, std::ios::binary);
        file.assign(std::istreambuf_iterator<char>(f), {});
    }
    const WebPData in{reinterpret_cast<const uint8_t*>(file.data()), file.size()}, profile{icc.data(), icc.size()};
    WebPData out{};
    WebPMux* mux = WebPMuxCreate(&in, 0);
    const bool ok = mux && WebPMuxSetChunk(mux, "ICCP", &profile, 1) == WEBP_MUX_OK && WebPMuxAssemble(mux, &out) == WEBP_MUX_OK;
    WebPMuxDelete(mux);
    bool written = false;
    if (ok) {  // a short write (disk full, quota) must fail the export, not publish a truncated file
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(out.bytes), std::streamsize(out.size));
        f.close();
        written = !f.fail();
    }
    WebPDataClear(&out);
    if (!ok) throw std::runtime_error("could not embed the ICC profile in " + path.string());
    if (!written) throw std::runtime_error("Cannot write " + path.string());
}

void quietLogs() {
    static std::once_flag once;
    std::call_once(once, [] { av_log_set_level(AV_LOG_ERROR); });  // ffmpeg -v error
}

std::string averror(int e) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(e, buf, sizeof buf);
    return buf;
}

// Output space -> (primaries, transfer) as colour.video_filter; matrix bt601 limited range.
void colourTags(AVCodecContext* c, const Settings& s) {
    static const AVColorPrimaries prim[4] = {AVCOL_PRI_BT709, AVCOL_PRI_BT709, AVCOL_PRI_SMPTE432, AVCOL_PRI_UNSPECIFIED};
    static const AVColorTransferCharacteristic trc[4] = {AVCOL_TRC_IEC61966_2_1, AVCOL_TRC_BT709, AVCOL_TRC_IEC61966_2_1, AVCOL_TRC_GAMMA22};
    const size_t i = size_t(&outputSpace(s) - colourOutputs().data());
    c->color_primaries = prim[i];
    c->color_trc = trc[i];
    c->colorspace = AVCOL_SPC_SMPTE170M;
    c->color_range = AVCOL_RANGE_MPEG;
}

struct CodecCtx {
    AVCodecContext* c = nullptr;
    ~CodecCtx() { avcodec_free_context(&c); }
};

// vcodec.VIDEO arguments applied to a codec context; throws EncoderError when it does not open.
void openEncoder(CodecCtx& ctx, const Encoder& e, int w, int h, Rational fps, const Settings* tags, bool globalHeader) {
    const AVCodec* codec = avcodec_find_encoder_by_name(e.ffmpegName);
    if (!codec) throw EncoderError(std::string(e.key) + " could not encode the selected range");
    AVCodecContext* c = ctx.c = avcodec_alloc_context3(codec);
    c->width = w;
    c->height = h;
    c->time_base = {int(fps.den), int(fps.num)};
    c->framerate = {int(fps.num), int(fps.den)};
    c->pix_fmt = av_get_pix_fmt(e.pixelFormat);
    c->thread_count = 0;  // ffmpeg's -threads auto
    if (tags) colourTags(c, *tags);
    if (globalHeader) c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    AVDictionary* opts = nullptr;
    for (size_t i = 0; i + 1 < e.args.size(); i += 2) {
        std::string name = e.args[i] + 1;  // "-profile:v" -> "profile"
        if (name.ends_with(":v")) name.resize(name.size() - 2);
        if (name == "tag") c->codec_tag = MKTAG(e.args[i + 1][0], e.args[i + 1][1], e.args[i + 1][2], e.args[i + 1][3]);
        else av_dict_set(&opts, name.c_str(), e.args[i + 1], 0);
    }
    int r = avcodec_open2(c, codec, &opts);
    av_dict_free(&opts);
    if (r < 0) throw EncoderError(std::string(e.key) + " could not encode the selected range");
}

// vcodec.works / media.nvenc_available: one black frame must come back as a real packet.
bool probeEncode(const Encoder& e, int w, int h, Rational fps) {
    quietLogs();
    try {
        CodecCtx ctx;
        openEncoder(ctx, e, w + w % 2, h + h % 2, fps, nullptr, false);
        AVFrame* f = av_frame_alloc();
        AVPacket* pkt = av_packet_alloc();
        f->format = ctx.c->pix_fmt;
        f->width = ctx.c->width;
        f->height = ctx.c->height;
        bool ok = av_frame_get_buffer(f, 0) >= 0;
        if (ok) {
            ptrdiff_t lines[4] = {f->linesize[0], f->linesize[1], f->linesize[2], f->linesize[3]};
            av_image_fill_black(f->data, lines, ctx.c->pix_fmt, AVCOL_RANGE_MPEG, f->width, f->height);
            f->pts = 0;
            ok = avcodec_send_frame(ctx.c, f) >= 0 && avcodec_send_frame(ctx.c, nullptr) >= 0;
        }
        int packets = 0;
        while (ok) {
            int r = avcodec_receive_packet(ctx.c, pkt);
            if (r == AVERROR_EOF) break;
            if (r < 0) ok = false;
            else packets += pkt->size > 0, av_packet_unref(pkt);
        }
        av_packet_free(&pkt);
        av_frame_free(&f);
        return ok && packets > 0;
    } catch (const std::exception&) {
        return false;
    }
}

// The source's first audio stream from start to end, re-encoded (ffmpeg -ss start -t len -map 1:a:0?).
class AudioTrack {
public:
    AudioTrack(const fs::path& source, AVFormatContext* out, bool pcm, double start, double end) : out_(out) {
        if (avformat_open_input(&in_, source.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(in_, nullptr) < 0)
            throw std::invalid_argument("Video decoding failed");
        for (unsigned i = 0; i < in_->nb_streams && index_ < 0; ++i)
            if (in_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) index_ = int(i);
        if (index_ < 0) return;
        AVStream* st = in_->streams[index_];
        const AVCodec* dc = avcodec_find_decoder(st->codecpar->codec_id);
        if (!dc) throw std::invalid_argument("Video decoding failed");
        dec_.c = avcodec_alloc_context3(dc);
        avcodec_parameters_to_context(dec_.c, st->codecpar);
        if (avcodec_open2(dec_.c, dc, nullptr) < 0) throw std::invalid_argument("Video decoding failed");
        if (dec_.c->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&dec_.c->ch_layout, dec_.c->ch_layout.nb_channels);

        const AVCodec* ec = avcodec_find_encoder(pcm ? AV_CODEC_ID_PCM_S16LE : AV_CODEC_ID_AAC);
        enc_.c = avcodec_alloc_context3(ec);
        enc_.c->sample_rate = dec_.c->sample_rate;
        av_channel_layout_copy(&enc_.c->ch_layout, &dec_.c->ch_layout);
        enc_.c->sample_fmt = pcm ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_FLTP;
        if (!pcm) enc_.c->bit_rate = 192000;
        enc_.c->time_base = {1, enc_.c->sample_rate};
        if (out->oformat->flags & AVFMT_GLOBALHEADER) enc_.c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (avcodec_open2(enc_.c, ec, nullptr) < 0) throw EncoderError("audio encoder could not open");
        stream_ = avformat_new_stream(out, nullptr);
        avcodec_parameters_from_context(stream_->codecpar, enc_.c);
        stream_->time_base = enc_.c->time_base;
        if (swr_alloc_set_opts2(&swr_, &enc_.c->ch_layout, enc_.c->sample_fmt, enc_.c->sample_rate, &dec_.c->ch_layout,
                                dec_.c->sample_fmt, dec_.c->sample_rate, 0, nullptr) < 0 || swr_init(swr_) < 0)
            throw std::invalid_argument("Video decoding failed");
        fifo_ = av_audio_fifo_alloc(enc_.c->sample_fmt, enc_.c->ch_layout.nb_channels, 4096);
        chunk_ = enc_.c->frame_size > 0 ? enc_.c->frame_size : 1024;
        start_ = start;
        total_ = std::llround((end - start) * enc_.c->sample_rate);
        base_ = in_->start_time == AV_NOPTS_VALUE ? 0 : in_->start_time / double(AV_TIME_BASE);
        av_seek_frame(in_, -1, int64_t((start + base_) * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
        pkt_ = av_packet_alloc();
        frame_ = av_frame_alloc();
    }
    ~AudioTrack() {
        av_frame_free(&frame_);
        av_packet_free(&pkt_);
        av_audio_fifo_free(fifo_);
        swr_free(&swr_);
        avformat_close_input(&in_);
    }
    bool present() const { return stream_; }

    // Encode the trim up to `seconds` of output (all of it with finish()).
    void pump(double seconds) {
        const int64_t until = std::min<int64_t>(total_, std::llround(seconds * enc_.c->sample_rate));
        while (written_ < until) {
            while (av_audio_fifo_size(fifo_) < chunk_ && !decoded_) decode();
            const int n = std::min<int64_t>({chunk_, av_audio_fifo_size(fifo_), total_ - written_});
            if (n <= 0) break;
            AVFrame* f = av_frame_alloc();
            f->nb_samples = n;
            f->format = enc_.c->sample_fmt;
            f->sample_rate = enc_.c->sample_rate;
            av_channel_layout_copy(&f->ch_layout, &enc_.c->ch_layout);
            av_frame_get_buffer(f, 0);
            av_audio_fifo_read(fifo_, reinterpret_cast<void**>(f->data), n);
            f->pts = written_;
            written_ += n;
            send(f);
            av_frame_free(&f);
        }
    }
    void finish() {
        pump(double(total_) / enc_.c->sample_rate);
        send(nullptr);
    }

private:
    void send(AVFrame* f) {
        if (avcodec_send_frame(enc_.c, f) < 0) throw EncoderError("audio encoder stopped during export");
        AVPacket* p = av_packet_alloc();
        while (avcodec_receive_packet(enc_.c, p) >= 0) {
            av_packet_rescale_ts(p, enc_.c->time_base, stream_->time_base);
            p->stream_index = stream_->index;
            if (av_interleaved_write_frame(out_, p) < 0) {
                av_packet_free(&p);
                throw EncoderError("audio could not be written");
            }
        }
        av_packet_free(&p);
    }
    // One decoded frame, converted and trimmed into the FIFO.
    void decode() {
        int r = avcodec_receive_frame(dec_.c, frame_);
        if (r == AVERROR(EAGAIN)) {
            while ((r = av_read_frame(in_, pkt_)) >= 0 && pkt_->stream_index != index_) av_packet_unref(pkt_);
            avcodec_send_packet(dec_.c, r < 0 ? nullptr : pkt_);
            av_packet_unref(pkt_);
            return;
        }
        if (r < 0) {
            decoded_ = true;
            return;
        }
        const AVRational tb = in_->streams[index_]->time_base;
        const int64_t ts = frame_->best_effort_timestamp;
        const double t = ts == AV_NOPTS_VALUE ? start_ + double(queued_) / enc_.c->sample_rate : ts * av_q2d(tb) - base_;
        int64_t skip = std::max<int64_t>(0, std::llround((start_ - t) * frame_->sample_rate));
        uint8_t** buf = nullptr;
        av_samples_alloc_array_and_samples(&buf, nullptr, enc_.c->ch_layout.nb_channels, frame_->nb_samples, enc_.c->sample_fmt, 0);
        const int n = swr_convert(swr_, buf, frame_->nb_samples, const_cast<const uint8_t**>(frame_->extended_data), frame_->nb_samples);
        if (n > skip && queued_ < total_) {
            const int64_t take = std::min<int64_t>(n - skip, total_ - queued_);
            const int bps = av_get_bytes_per_sample(enc_.c->sample_fmt);
            const bool planar = av_sample_fmt_is_planar(enc_.c->sample_fmt);
            const int channels = enc_.c->ch_layout.nb_channels;
            void* at[AV_NUM_DATA_POINTERS];
            for (int c = 0; c < (planar ? channels : 1); ++c) at[c] = buf[c] + skip * bps * (planar ? 1 : channels);
            av_audio_fifo_write(fifo_, at, int(take));
            queued_ += take;
        }
        if (queued_ >= total_) decoded_ = true;
        av_freep(&buf[0]);
        av_freep(&buf);
        av_frame_unref(frame_);
    }

    AVFormatContext* in_ = nullptr;
    AVFormatContext* out_;
    AVStream* stream_ = nullptr;
    CodecCtx dec_, enc_;
    SwrContext* swr_ = nullptr;
    AVAudioFifo* fifo_ = nullptr;
    AVPacket* pkt_ = nullptr;
    AVFrame* frame_ = nullptr;
    int index_ = -1, chunk_ = 1024;
    double start_ = 0, base_ = 0;
    int64_t total_ = 0, queued_ = 0, written_ = 0;
    bool decoded_ = false;
};

// One movie file: video stream from 8-bit RGB frames (padded to even size, BT.601 limited range,
// tagged for the output space) plus the trimmed source audio.
class Movie {
public:
    Movie(const fs::path& path, const Encoder& e, int w, int h, Rational fps, const Settings& s, const fs::path& source,
          double start, double end, bool audio)
        : w_(w), h_(h) {
        quietLogs();
        if (avformat_alloc_output_context2(&fmt_, nullptr, nullptr, path.c_str()) < 0)
            throw std::invalid_argument("Unsupported video format " + normalExtension(path));
        openEncoder(enc_, e, w + w % 2, h + h % 2, fps, &s, fmt_->oformat->flags & AVFMT_GLOBALHEADER);
        stream_ = avformat_new_stream(fmt_, nullptr);
        avcodec_parameters_from_context(stream_->codecpar, enc_.c);
        stream_->time_base = enc_.c->time_base;
        stream_->avg_frame_rate = enc_.c->framerate;
        if (audio) audio_ = std::make_unique<AudioTrack>(source, fmt_, e.mov, start, end);
        AVDictionary* opts = nullptr;
        av_dict_set(&opts, "movflags", "+faststart", 0);
        int r = avio_open(&fmt_->pb, path.c_str(), AVIO_FLAG_WRITE);
        if (r >= 0) r = avformat_write_header(fmt_, &opts);
        av_dict_free(&opts);
        if (r < 0) throw EncoderError(std::string(e.key) + " could not encode the selected range");
        const int W = enc_.c->width, H = enc_.c->height;
        sws_ = sws_getContext(W, H, AV_PIX_FMT_RGB24, W, H, enc_.c->pix_fmt, SWS_BICUBIC, nullptr, nullptr, nullptr);
        sws_setColorspaceDetails(sws_, sws_getCoefficients(SWS_CS_DEFAULT), 1, sws_getCoefficients(SWS_CS_ITU601), 0, 0,
                                 1 << 16, 1 << 16);
        rgb_.assign(size_t(W) * H * 3, 0);  // pad=ceil(iw/2)*2:ceil(ih/2)*2, black
        frame_ = av_frame_alloc();
        frame_->format = enc_.c->pix_fmt;
        frame_->width = W;
        frame_->height = H;
        frame_->color_primaries = enc_.c->color_primaries;
        frame_->color_trc = enc_.c->color_trc;
        frame_->colorspace = enc_.c->colorspace;
        frame_->color_range = enc_.c->color_range;
        if (av_frame_get_buffer(frame_, 0) < 0) throw std::bad_alloc();
        key_ = e.key;
    }
    ~Movie() {
        sws_freeContext(sws_);
        av_frame_free(&frame_);
    }
    // One output frame: display RGB already in the output space.
    void write(const Rgb8& x) {
        const int W = enc_.c->width;
        const bool even = W == w_ && enc_.c->height == h_;
        if (!even) av_image_copy_plane(rgb_.data(), W * 3, x.data.data(), w_ * 3, w_ * 3, h_);
        if (av_frame_make_writable(frame_) < 0) throw std::bad_alloc();
        const uint8_t* src[1] = {even ? x.data.data() : rgb_.data()};
        const int stride[1] = {W * 3};
        sws_scale(sws_, src, stride, 0, enc_.c->height, frame_->data, frame_->linesize);
        frame_->pts = n_++;
        send(frame_);
        if (audio_ && audio_->present()) audio_->pump(double(n_) * enc_.c->time_base.num / enc_.c->time_base.den);
    }
    void finish() {
        send(nullptr);
        if (audio_ && audio_->present()) audio_->finish();
        if (av_write_trailer(fmt_) < 0) throw EncoderError(key_ + " encoder stopped during finalization");
        avio_closep(&fmt_->pb);
    }

private:
    void send(AVFrame* f) {
        if (avcodec_send_frame(enc_.c, f) < 0) throw EncoderError(key_ + " encoder stopped during export");
        AVPacket* p = av_packet_alloc();
        int r;
        while ((r = avcodec_receive_packet(enc_.c, p)) >= 0) {
            av_packet_rescale_ts(p, enc_.c->time_base, stream_->time_base);
            p->stream_index = stream_->index;
            if (av_interleaved_write_frame(fmt_, p) < 0) r = AVERROR(EIO);
            if (r < 0) break;
        }
        av_packet_free(&p);
        if (r != AVERROR(EAGAIN) && r != AVERROR_EOF) throw EncoderError(key_ + " could not encode the selected range: " + averror(r));
    }

    int w_, h_;
    int64_t n_ = 0;
    std::string key_;
    struct Output {
        AVFormatContext* c = nullptr;
        ~Output() {
            if (c && c->pb) avio_closep(&c->pb);
            avformat_free_context(c);
        }
    } out_;
    AVFormatContext*& fmt_ = out_.c;
    AVStream* stream_ = nullptr;
    CodecCtx enc_;
    std::unique_ptr<AudioTrack> audio_;  // after out_: destroyed first
    SwsContext* sws_ = nullptr;
    AVFrame* frame_ = nullptr;
    std::vector<uint8_t> rgb_;
};

}  // namespace

BackendChoice backendFromEnv() {
    const char* v = std::getenv("LUMEN_BACKEND");
    std::string s = v ? v : "auto";
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (s == "auto") return BackendChoice::Auto;
    // ponytail: 1.0's "python" (reference renderer without the native core) has no 2.0 counterpart: CPU.
    if (s == "cpu" || s == "python") return BackendChoice::Cpu;
    if (s == "vulkan") return BackendChoice::Vulkan;
    throw std::invalid_argument("LUMEN_BACKEND must be auto, cpu, vulkan or python");
}

// filmcore._device: lumen_device(0) picks Vulkan only on a hardware device (vulkan.cpp ranks
// discrete GPUs first by device type), lumen_device(2) any Vulkan device or 1.0's error.
std::string backendLabel(BackendChoice b) {
    if (b == BackendChoice::Cpu) return cpuLabel;
    try {
        std::string name = vulkanDevice();
        if (b == BackendChoice::Auto && name.starts_with("Vulkan software")) return cpuLabel;
        return name;
    } catch (const std::exception&) {
        if (b == BackendChoice::Auto) return cpuLabel;
        throw std::runtime_error("Vulkan compute unavailable. Check the driver and the build.");
    }
}

std::string deviceLabel(BackendChoice b, const Settings& s) {
    if (s.integer("Renderer") == 2) {
        const std::string name = backendLabel(b);
        return name == cpuLabel ? "Tube · CPU" : "Tube · " + name;
    }
    if (s.integer("Renderer") == 1) return "Physical · CPU";
    return backendLabel(b);
}

Backend renderBackend() {
    const BackendChoice b = backendFromEnv();
    try {
        return backendLabel(b) != cpuLabel ? Backend::Vulkan : Backend::Cpu;
    } catch (const std::exception&) {
        return Backend::Vulkan;
    }
}

namespace {

// The export graph runs on the backend LUMEN_BACKEND picks, the device batch reports (1.0 batch).
// ponytail: no mid-export fallback to the CPU under Auto (Renderer has one); add it if devices fail mid-run.
Graph exportGraph() {
    return Graph(backendLabel(backendFromEnv()) != cpuLabel ? Backend::Vulkan : Backend::Cpu);
}

bool isDeep(const std::string& ext) {
    for (const StillFormat& f : stillFormats)
        if (ext == f.ext) return f.deep;
    return false;
}

// Graph output for one source frame: tube read (Renderer 2, charge carried) or the film render.
struct Render {
    Graph graph = exportGraph();
    std::unique_ptr<Tube> tube;
    explicit Render(const Settings& p) {
        if (p.integer("Renderer") == 2) tube = std::make_unique<Tube>();
    }
    Rgb8 operator()(const Rgb8& im, const Settings& q, int exposure, double dt) {
        if (tube) return toRgb8(tube->read(InputSpaceStage().apply(toImage(im), q, {}), q, dt, graph.selectedBackend()));
        FrameInfo f;
        f.frame = exposure;
        return graph.run8(im, q, f);
    }
    Image precise(const Rgb8& im, const Settings& q, int exposure, double dt) {
        if (tube) return toImage((*this)(im, q, exposure, dt));
        FrameInfo f;
        f.frame = exposure;
        return finish(graph.run(im, q, f), true);
    }
};

// The 8-bit frame in the output space.
Rgb8 delivered(Rgb8 x, const Settings& s) {
    return outputSpace(s) == "sRGB" ? std::move(x) : toRgb8(toOutput(toImage(x), s));
}

// Hands items from one thread to the next in order, holding at most two.
template <class T>
class Handoff {
public:
    // false: the taker has stopped.
    bool put(T v) {
        std::unique_lock g(lock_);
        wake_.wait(g, [&] { return items_.size() < 2 || closed_; });
        if (closed_) return false;
        items_.push_back(std::move(v));
        wake_.notify_all();
        return true;
    }
    // nullopt: closed and empty.
    std::optional<T> take() {
        std::unique_lock g(lock_);
        wake_.wait(g, [&] { return !items_.empty() || closed_; });
        if (items_.empty()) return std::nullopt;
        T v = std::move(items_.front());
        items_.pop_front();
        wake_.notify_all();
        return v;
    }
    void close() {
        std::lock_guard g(lock_);
        closed_ = true;
        wake_.notify_all();
    }

private:
    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<T> items_;
    bool closed_ = false;
};

// Runs f on its own thread. Its exception waits in `failed`; read it after join().
struct Worker {
    std::exception_ptr failed;
    std::function<void()> stop;  // unblocks f when the caller leaves early
    std::thread thread;
    Worker(std::function<void()> f, std::function<void()> stop)
        : stop(std::move(stop)), thread([this, f = std::move(f)] {
              try {
                  f();
              } catch (...) {
                  failed = std::current_exception();
              }
          }) {}
    void join() {
        if (thread.joinable()) thread.join();
    }
    ~Worker() {
        stop();
        join();
    }
};

// stills.sequence: numbered frames in a new folder that appears complete or not at all.
std::optional<fs::path> sequence(const ExportJob& job, const MediaInfo& info, const fs::path& target, const Settings& p,
                                 const Keyframes& keys, double start, double end, const std::function<void(int)>& progress,
                                 const std::function<bool()>& cancel) {
    const std::string e = normalExtension(target);
    if (std::find(sequenceExtensions.begin(), sequenceExtensions.end(), e) == sequenceExtensions.end() || !stillAvailable(e))
        throw std::invalid_argument("Unsupported sequence format " + e);
    fs::path folder = target;
    folder.replace_extension();
    if (fs::exists(folder) || fs::is_symlink(folder)) throw std::invalid_argument("Choose a new output name");
    const double fps = info.fps.value();
    const int64_t first = std::llround(start * fps);
    TempDir tmp(folder.parent_path());
    const fs::path work = tmp.path / "frames";
    fs::create_directory(work);
    Render render(p);
    VideoDecoder decoder(job.source);
    decoder.open(start, end);
    Rgb8 im;
    int64_t n = 0;
    char name[32];
    // Files are written by several threads: compressing a PNG takes longer than rendering the frame.
    std::deque<std::future<void>> writes;
    const size_t writers = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
    while (decoder.next(im)) {
        ++n;
        if (cancel()) return std::nullopt;
        const Settings q = evaluate(p, keys, start + double(n - 1) / fps);
        const int64_t frame = first + n - 1;
        const int exposure = int(temporal::exposure(frame, info.fps.num, info.fps.den, q));
        std::snprintf(name, sizeof name, "_%06lld", static_cast<long long>(frame));
        const fs::path file = work / (folder.filename().string() + name + e);
        if (writes.size() >= writers) writes.front().get(), writes.pop_front();
        const auto write = [file, q](auto out) { writeStill(file, std::move(out), q); };
        if (isDeep(e)) writes.push_back(std::async(std::launch::async, write, render.precise(im, q, exposure, 1 / fps)));
        else writes.push_back(std::async(std::launch::async, write, render(im, q, exposure, 1 / fps)));
        progress(std::min(99, int(100 * n / fps / std::max(end - start, 1e-9))));
    }
    for (auto& w : writes) w.get();
    if (!n) throw std::invalid_argument("The selected range contains no frames");
    if (cancel()) return std::nullopt;
    // ponytail: rename refuses a non-empty folder but may replace an empty one created in the race window (as 1.0).
    fs::rename(work, folder);
    progress(100);
    return folder;
}

// media.Media._encode: false when cancelled.
bool encodeMovie(const fs::path& tmp, const std::string& key, const ExportJob& job, const MediaInfo& info,
                 const Settings& p, const Keyframes& keys, double start, double end,
                 const std::function<void(int)>& progress, const std::function<bool()>& cancel) {
    const double fps = info.fps.value();
    Movie movie(tmp, encoder(key), info.width, info.height, info.fps, p, job.source, start, end, job.audio && info.audio);
    Render render(p);
    VideoDecoder decoder(job.source);
    decoder.open(start, end);
    const int64_t first = std::llround(start * fps);
    int64_t n = 0, held = -1;
    // Decode, render and encode overlap, each on its own thread and in frame order.
    Handoff<Rgb8> decoded;
    Handoff<std::shared_ptr<const Rgb8>> rendered;
    Worker decoding([&] {
        const struct Close { Handoff<Rgb8>& q; ~Close() { q.close(); } } close{decoded};
        for (Rgb8 im; decoder.next(im) && decoded.put(std::move(im)); im = {}) {}
    }, [&] { decoded.close(); });
    Worker encoding([&] {
        const struct Close { decltype(rendered)& q; ~Close() { q.close(); } } close{rendered};  // it failed: stop the render
        while (auto x = rendered.take()) movie.write(**x);
    }, [&] { rendered.close(); });
    std::shared_ptr<const Rgb8> rgb;
    while (auto im = decoded.take()) {
        ++n;
        if (cancel()) return false;
        const Settings q = evaluate(p, keys, start + double(n - 1) / fps);
        // One film exposure is rendered once and held across the output frames it spans.
        const int64_t e = temporal::exposure(first + n - 1, info.fps.num, info.fps.den, q);
        if (render.tube || e != held) rgb = std::make_shared<const Rgb8>(delivered(render(*im, q, int(e), 1 / fps), q)), held = e;
        if (!rendered.put(rgb)) break;
        progress(std::min(99, int(100 * n / fps / std::max(end - start, 1e-9))));
    }
    rendered.close();
    encoding.join();
    if (encoding.failed) std::rethrow_exception(encoding.failed);
    decoding.join();
    if (decoding.failed) std::rethrow_exception(decoding.failed);
    if (!n) throw std::invalid_argument("The selected range contains no frames");
    movie.finish();
    return true;
}

}  // namespace

std::string normalExtension(const fs::path& p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return e == ".jpeg" ? ".jpg" : e == ".tiff" ? ".tif" : e;
}

bool stillAvailable(const std::string& ext) {
    static std::mutex m;
    static std::map<std::string, bool> cache;
    std::lock_guard lock(m);
    auto it = cache.find(ext);
    if (it != cache.end()) return it->second;
    bool listed = std::any_of(stillFormats.begin(), stillFormats.end(), [&](const StillFormat& f) { return ext == f.ext; });
    return cache[ext] = listed && OIIO::ImageOutput::create("probe" + ext) != nullptr;
}

void writeStill(const fs::path& path, Image rendered, const Settings& s) {
    const std::string e = normalExtension(path);
    if (!stillAvailable(e)) throw std::invalid_argument("Unsupported still format " + e);
    const std::string& space = outputSpace(s);
    if (e == ".tif") return writeImage(path, convertColour(finish(std::move(rendered), true), "sRGB", space), OIIO::TypeDesc::UINT16, iccProfile(space), "none");
    if (e == ".exr") {
        // ponytail: EXR stays scene-linear Rec.709 (the OCIO reference) whatever the output space (as 1.0).
        Image x = finish(std::move(rendered), true);
#pragma omp parallel for
        for (float& v : x.data) v = v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
        return writeImage(path, x, OIIO::TypeDesc::HALF, {}, "zip");
    }
    writeStill(path, toRgb8(rendered), s);
}

void writeStill(const fs::path& path, const Rgb8& rendered, const Settings& s) {
    const std::string e = normalExtension(path);
    if (!stillAvailable(e)) throw std::invalid_argument("Unsupported still format " + e);
    if (isDeep(e)) return writeStill(path, toImage(rendered), s);
    // colour.save(quality=96): the 8-bit render in the output space with its ICC profile.
    const Rgb8 x = delivered(rendered, s);
    const std::vector<uint8_t> icc = iccProfile(outputSpace(s));
    writeImage(path, x, OIIO::TypeDesc::UINT8, icc, e == ".jpg" ? "jpeg:96" : e == ".webp" ? "webp:96" : nullptr);
    if (e == ".webp") embedWebpIcc(path, icc);
}

const std::vector<Encoder>& encoders() {
    static std::vector<Encoder> v = {
        {"x264", "libx264", {"-preset", "veryfast", "-crf", "17"}, "yuv420p", 8, false},
        {"nvenc", "h264_nvenc", {"-preset", "p5", "-rc", "vbr", "-cq", "17", "-b:v", "0"}, "yuv420p", 8, false},
        {"x265", "libx265", {"-preset", "fast", "-crf", "18", "-tag:v", "hvc1", "-x265-params", "log-level=error"}, "yuv420p10le", 10, false},
        {"hevc_nvenc", "hevc_nvenc", {"-preset", "p5", "-rc", "vbr", "-cq", "19", "-b:v", "0", "-tag:v", "hvc1"}, "p010le", 10, false},
        {"prores_hq", "prores_ks", {"-profile:v", "3", "-vendor", "apl0"}, "yuv422p10le", 10, true},
        {"prores_4444", "prores_ks", {"-profile:v", "4", "-vendor", "apl0"}, "yuv444p10le", 10, true},
        {"dnxhr_hq", "dnxhd", {"-profile:v", "dnxhr_hq"}, "yuv422p", 8, true},
        {"dnxhr_hqx", "dnxhd", {"-profile:v", "dnxhr_hqx"}, "yuv422p10le", 10, true},
        {"svtav1", "libsvtav1", {"-preset", "8", "-crf", "30"}, "yuv420p10le", 10, false},
        {"av1_nvenc", "av1_nvenc", {"-preset", "p5", "-rc", "vbr", "-cq", "30", "-b:v", "0"}, "p010le", 10, false},
    };
    return v;
}

const std::vector<Codec>& codecs() {
    static const std::vector<Codec> v = {
        {"auto", "H.264 · Auto", "mp4", {"nvenc", "x264"}},
        {"nvenc", "H.264 · NVENC", "mp4", {"nvenc"}},
        {"x264", "H.264 · x264", "mp4", {"x264"}},
        {"h265", "H.265 / HEVC", "mp4", {"hevc_nvenc", "x265"}},
        {"prores_hq", "ProRes 422 HQ", "mov", {"prores_hq"}},
        {"prores_4444", "ProRes 4444", "mov", {"prores_4444"}},
        {"dnxhr_hq", "DNxHR HQ", "mov", {"dnxhr_hq"}},
        {"dnxhr_hqx", "DNxHR HQX", "mov", {"dnxhr_hqx"}},
        {"av1", "AV1", "mp4", {"av1_nvenc", "svtav1"}},
    };
    return v;
}

bool encoderWorks(const std::string& key, int width, int height, Rational fps) {
    static std::mutex m;
    static std::map<std::tuple<std::string, int, int, int64_t, int64_t>, bool> cache;  // vcodec.works lru_cache
    const auto k = std::make_tuple(key, width, height, fps.num, fps.den);
    {
        std::lock_guard lock(m);
        if (auto it = cache.find(k); it != cache.end()) return it->second;
    }
    const bool ok = probeEncode(encoder(key), width, height, fps);
    std::lock_guard lock(m);
    return cache[k] = ok;
}

bool nvencAvailable(int width, int height, Rational fps) { return encoderWorks("nvenc", width, height, fps); }

std::vector<std::string> encoderCandidates(const std::string& choice, int width, int height, Rational fps) {
    const char* env = std::getenv("LUMEN_ENCODER");
    std::string mode = choice.empty() ? (env ? env : "x264") : choice;
    mode.erase(0, mode.find_first_not_of(" \t\r\n"));
    mode.erase(mode.find_last_not_of(" \t\r\n") + 1);
    std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const Codec* codec = findCodec(mode);
    if (codec && mode != "auto" && mode != "nvenc" && mode != "x264") {  // vcodec.candidates
        std::vector<std::string> found;
        for (const char* e : codec->encoders)
            if (encoderWorks(e, width, height, fps)) found.push_back(e);
        if (found.empty())
            throw std::invalid_argument(std::string(codec->label) + " is not available in this FFmpeg build or at this frame size");
        return found;
    }
    if (mode == "x264") return {"x264"};
    if (mode != "auto" && mode != "nvenc") {
        std::string all;
        for (const Codec& c : codecs()) all += (all.empty() ? "" : ", ") + std::string(c.key);
        throw std::invalid_argument("LUMEN_ENCODER must be one of " + all);
    }
    if (nvencAvailable(width, height, fps)) return mode == "auto" ? std::vector<std::string>{"nvenc", "x264"} : std::vector<std::string>{"nvenc"};
    if (mode == "nvenc")
        throw std::invalid_argument("NVENC probe failed for this clip. Check FFmpeg and the NVIDIA driver or use LUMEN_ENCODER=auto.");
    return {"x264"};
}

std::vector<std::string> availableCodecs(int width, int height, Rational fps) {
    std::vector<std::string> keys;
    for (const Codec& c : codecs())
        if (std::any_of(c.encoders.begin(), c.encoders.end(), [&](const char* e) { return encoderWorks(e, width, height, fps); }))
            keys.push_back(c.key);
    return keys;
}

std::string describeExport(const std::string& key, int width, int height, Rational fps, bool hasAudio, bool audio) {
    const Codec* c = findCodec(key);
    if (!c) throw std::invalid_argument("Unknown codec " + key);
    const char* enc = c->encoders.back();
    for (const char* e : c->encoders)
        if (encoderWorks(e, width, height, fps)) { enc = e; break; }
    const Encoder& e = encoder(enc);
    const std::string sound = !hasAudio ? "None (source has no audio)" : !audio ? "Off" : e.mov ? "PCM 16-bit" : "AAC 192 kb/s";
    char rate[64];
    std::snprintf(rate, sizeof rate, "%.3f", fps.value());
    const std::string fraction = fps.den == 1 ? std::to_string(fps.num) : std::to_string(fps.num) + "/" + std::to_string(fps.den);
    return std::string("Codec  ") + c->label + "  (" + e.ffmpegName + ")\n" +
           "Container  ." + c->container + "\n" +
           "Pixel format  " + e.pixelFormat + "\n" +
           "Bit depth  " + std::to_string(e.depth) + "-bit" + (e.depth > 8 ? "  (from 8-bit RGB render)" : "") + "\n" +
           "Range  Limited (TV)\n" +
           "Frame rate  " + rate + " fps  (" + fraction + ")\n" +
           "Audio  " + sound;
}

ExportResult exportMedia(const ExportJob& job, const std::function<void(int)>& progress, const std::function<bool()>& cancel) {
    // Bypass wins over keyframes, as in the preview: drop keys of bypassed modules (filmlab.bypassed).
    std::set<std::string> off;
    for (const Control& c : controls())
        if (std::string(c.name).starts_with("Bypass ") && job.grade.flag(c.name)) off.insert(c.name + 7);
    Keyframes keys = job.keyframes;
    std::erase_if(keys, [&](const auto& kv) {
        const Control* c = findControl(kv.first);
        return c && off.count(c->module);
    });
    const Settings p = job.grade.effective();
    const fs::path target = fs::weakly_canonical(fs::absolute(job.target));
    if (fs::exists(target) || fs::is_symlink(target)) throw std::invalid_argument("Choose a new output filename");
    if (cancel()) return {};
    const MediaInfo info = probe(job.source);
    const double end = job.end.value_or(info.duration);
    const std::string ext = normalExtension(target);
    if (!info.still && std::find(sequenceExtensions.begin(), sequenceExtensions.end(), ext) != sequenceExtensions.end())
        return {sequence(job, info, target, p, keys, job.start, end, progress, cancel), ""};

    TempDir folder(target.parent_path());
    const fs::path tmp = folder.path / target.filename();
    std::string used;
    if (info.still) {
        const Settings q = evaluate(p, keys, 0);  // stills.save: engine.render(frame 0), float for deep formats
        if (job.developed && !isDeep(ext)) {
            writeStill(tmp, *job.developed, q);
            publish(tmp, target);
            progress(100);
            return {target, ""};
        }
        const Rgb8 source = decodeStill8(job.source);
        struct Stopped {};
        int previous = 0;
        const CrystalWatch crystals = [&](const CrystalProgress& tile) {
            if (cancel()) throw Stopped{};
            if (job.watch) job.watch(tile);
            const int v = std::min(99, int(100 * tile.done));
            if (v > previous) previous = v, progress(v);
        };
        FrameInfo f;
        f.crystals = &crystals;
        try {
            if (isDeep(ext)) writeStill(tmp, exportGraph().run(source, q, f), q);
            else writeStill(tmp, exportGraph().run8(source, q, f), q);
        } catch (const Stopped&) {
            return {};
        }
    } else {
        int previous = -1;
        auto report = [&](int v) {
            if (v > previous) previous = v, progress(v);
        };
        const std::vector<std::string> candidates = encoderCandidates(job.codec, info.width, info.height, info.fps);
        for (const std::string& key : candidates) {
            if (cancel()) return {};
            try {
                if (!encodeMovie(tmp, key, job, info, p, keys, job.start, end, report, cancel)) return {};
                used = key;
                break;
            } catch (const EncoderError&) {
                if (cancel()) return {};
                if (key == candidates.back()) throw;
                // A device can become busy or disappear after a successful probe: restart from the
                // original trim and discard the incomplete file.
                fs::remove(tmp);
            }
        }
    }
    if (cancel()) return {};
    publish(tmp, target);
    progress(100);
    return {target, used};
}

void publish(const fs::path& tmp, const fs::path& target) {
    if (::link(tmp.c_str(), target.c_str()) == 0) return;
    const int e = errno;
    // Filesystems without hard links (FAT/exFAT, many network mounts): reserve the name with O_EXCL.
    if (e != EPERM && e != ENOTSUP && e != EOPNOTSUPP && e != EXDEV && e != EMLINK && e != EINVAL)
        throw fs::filesystem_error("publish", tmp, target, std::error_code(e, std::generic_category()));
    const int fd = ::open(target.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) throw fs::filesystem_error("publish", tmp, target, std::error_code(errno, std::generic_category()));
    ::close(fd);
    std::error_code ec;
    fs::rename(tmp, target, ec);
    if (ec) {
        ::unlink(target.c_str());
        throw fs::filesystem_error("publish", tmp, target, ec);
    }
}
