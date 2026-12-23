// api/media.h: stills through OpenImageIO, camera RAW through LibRaw, video and audio through
// FFmpeg. Video frames run the same libavfilter chain the 1.0 ffmpeg command line built
// (autorotate, fps, scale, rgb24, output trim), so decoded pixels match 1.0 exactly.
#include "media.h"

#include <OpenImageIO/imagebuf.h>
#include <OpenImageIO/imagebufalgo.h>
#include <libraw/libraw.h>

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <charconv>
#include <cmath>
#include <deque>
#include <memory>
#include <mutex>
#include <numeric>
#include <stdexcept>

#include <jpeglib.h>

#include "pil.h"
#include "resample.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

using namespace std;
namespace fs = std::filesystem;

namespace {

[[noreturn]] void fail(const string& message) { throw runtime_error(message); }

bool isRaw(const fs::path& path) {
    string e = path.extension().string();
    transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return tolower(c); });
    return find(rawExtensions.begin(), rawExtensions.end(), e) != rawExtensions.end();
}

// ffprobe prints times with 6 decimals; 1.0 parsed those strings.
double round6(double x) { return nearbyint(x * 1e6) / 1e6; }

// 1.0 passed times to ffmpeg as str(float); av_parse_time keeps 6 decimals, truncating.
int64_t micros(double x) {
    char buf[64];
    auto end = to_chars(buf, buf + sizeof buf, x, chars_format::fixed).ptr;
    string s(buf, end);
    bool negative = !s.empty() && s[0] == '-';
    if (negative) s.erase(0, 1);
    size_t dot = s.find('.');
    int64_t us = stoll(s.substr(0, dot)) * 1000000;
    if (dot != string::npos)
        for (int i = 0, n = 100000; i < 6 && dot + 1 + i < s.size(); ++i, n /= 10) us += n * (s[dot + 1 + i] - '0');
    return negative ? -us : us;
}

// Python Fraction(n, d).limit_denominator(maxDen).
Rational limitDenominator(int64_t n, int64_t d, int64_t maxDen) {
    if (d < 0) n = -n, d = -d;
    int64_t g = gcd(n, d);
    n /= g, d /= g;
    if (d <= maxDen) return {n, d};
    int64_t p0 = 0, q0 = 1, p1 = 1, q1 = 0, nn = n, dd = d;
    for (;;) {
        int64_t a = nn / dd - ((nn % dd != 0) && ((nn < 0) != (dd < 0)));  // floor division
        int64_t q2 = q0 + a * q1;
        if (q2 > maxDen) break;
        int64_t p2 = p0 + a * p1;
        p0 = p1, q0 = q1, p1 = p2, q1 = q2;
        int64_t r = nn - a * dd;
        nn = dd, dd = r;
    }
    int64_t k = (maxDen - q0) / q1;
    int64_t bp = p0 + k * p1, bq = q0 + k * q1;
    // |p1/q1 - n/d| <= |bp/bq - n/d|, compared exactly.
    __int128 e2 = (__int128)p1 * d - (__int128)n * q1, e1 = (__int128)bp * d - (__int128)n * bq;
    if (e2 < 0) e2 = -e2;
    if (e1 < 0) e1 = -e1;
    return e2 * bq <= e1 * q1 ? Rational{p1, q1} : Rational{bp, bq};
}

// ---- FFmpeg ----------------------------------------------------------------------------------

struct Format {
    AVFormatContext* ctx = nullptr;
    explicit Format(const fs::path& path) {
        if (avformat_open_input(&ctx, path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(ctx, nullptr) < 0) {
            avformat_close_input(&ctx);
            fail("Cannot open media file: " + path.string());
        }
    }
    ~Format() { avformat_close_input(&ctx); }
    Format(const Format&) = delete;
    Format& operator=(const Format&) = delete;
    // ffprobe "V:0": the first video stream that is not an attached picture.
    int video() const {
        for (unsigned i = 0; i < ctx->nb_streams; ++i)
            if (ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !(ctx->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC))
                return int(i);
        return -1;
    }
    int audio() const {
        for (unsigned i = 0; i < ctx->nb_streams; ++i)
            if (ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) return int(i);
        return -1;
    }
    double start() const { return ctx->start_time == AV_NOPTS_VALUE ? 0 : round6(ctx->start_time / 1e6); }
};

const int32_t* displayMatrix(const AVStream* st) {
    const AVPacketSideData* sd = av_packet_side_data_get(st->codecpar->coded_side_data, st->codecpar->nb_coded_side_data,
                                                         AV_PKT_DATA_DISPLAYMATRIX);
    return sd && sd->size >= 9 * 4 ? reinterpret_cast<const int32_t*>(sd->data) : nullptr;
}

AVCodecContext* openDecoder(const AVStream* st) {
    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    AVCodecContext* dec = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (dec) {
        avcodec_parameters_to_context(dec, st->codecpar);
        dec->pkt_timebase = st->time_base;
        dec->thread_count = 0;
        if (avcodec_open2(dec, codec, nullptr) >= 0) return dec;
        avcodec_free_context(&dec);
    }
    fail("Video decoding failed");
}

// buffer/abuffer source -> chain -> sink. The source takes its format from `par`.
struct Graph {
    AVFilterGraph* graph = nullptr;
    AVFilterContext *src = nullptr, *sink = nullptr;
    Graph(bool video, AVBufferSrcParameters* par, const string& chain) {
        graph = avfilter_graph_alloc();
        av_opt_set(graph, "scale_sws_opts", "flags=bicubic", 0);  // ffmpeg's default sws_flags
        src = avfilter_graph_alloc_filter(graph, avfilter_get_by_name(video ? "buffer" : "abuffer"), "in");
        sink = avfilter_graph_alloc_filter(graph, avfilter_get_by_name(video ? "buffersink" : "abuffersink"), "out");
        AVFilterInOut* outputs = avfilter_inout_alloc();
        AVFilterInOut* inputs = avfilter_inout_alloc();
        outputs->name = av_strdup("in"), outputs->filter_ctx = src;
        inputs->name = av_strdup("out"), inputs->filter_ctx = sink;
        bool ok = src && sink && av_buffersrc_parameters_set(src, par) >= 0 && avfilter_init_dict(src, nullptr) >= 0 &&
                  avfilter_init_dict(sink, nullptr) >= 0 &&
                  avfilter_graph_parse_ptr(graph, chain.c_str(), &inputs, &outputs, nullptr) >= 0 &&
                  avfilter_graph_config(graph, nullptr) >= 0;
        avfilter_inout_free(&inputs);
        avfilter_inout_free(&outputs);
        av_channel_layout_uninit(&par->ch_layout);
        av_free(par);
        if (!ok) {
            avfilter_graph_free(&graph);
            fail("Video decoding failed");
        }
    }
    ~Graph() { avfilter_graph_free(&graph); }
    Graph(const Graph&) = delete;
    Graph& operator=(const Graph&) = delete;
};

MediaInfo videoInfo(const Format& f, const fs::path& path) {
    int v = f.video();
    if (v < 0) fail("Unsupported media file: " + path.string());
    const AVStream* st = f.ctx->streams[v];
    MediaInfo m;
    m.path = path.string();
    m.still = false;
    m.duration = st->duration != AV_NOPTS_VALUE ? round6(st->duration * av_q2d(st->time_base))
                 : f.ctx->duration != AV_NOPTS_VALUE ? round6(f.ctx->duration / 1e6) : 0;
    AVRational r = st->avg_frame_rate.num || st->avg_frame_rate.den ? st->avg_frame_rate : st->r_frame_rate;
    if (r.den) m.fps = limitDenominator(r.num, r.den, 1001);
    if (!(r.den && m.fps.value() > 0 && m.fps.value() <= 240) || !(m.duration > 0)) fail("Invalid clip timing");
    if (const int32_t* dm = displayMatrix(st)) {
        double a = av_display_rotation_get(dm);
        m.rotation = isnan(a) ? 0 : int(a);  // ffprobe's "rotation"
    }
    m.width = st->codecpar->width, m.height = st->codecpar->height;
    if (m.rotation % 180) swap(m.width, m.height);
    m.audio = f.audio() >= 0;
    return m;
}

// ffmpeg's autorotate (fftools get_rotation and the transpose/flip filters it inserts).
string rotationFilters(const AVStream* st) {
    const int32_t* dm = displayMatrix(st);
    if (!dm) return "";
    double theta = -round(av_display_rotation_get(dm));
    theta -= 360 * floor(theta / 360 + 0.9 / 360);
    if (fabs(theta - 90) < 1) return dm[3] > 0 ? "transpose=cclock_flip," : "transpose=clock,";
    if (fabs(theta - 180) < 1) return string(dm[0] < 0 ? "hflip," : "") + (dm[4] < 0 ? "vflip," : "");
    if (fabs(theta - 270) < 1) return dm[3] < 0 ? "transpose=clock_flip," : "transpose=cclock,";
    if (fabs(theta) > 1) return "rotate=" + to_string(theta) + "*PI/180,";
    return dm[4] < 0 ? "vflip," : "";
}

// ---- Stills ----------------------------------------------------------------------------------

// media._rgb8: one channel value at the image's own depth -> 8-bit level.
uint8_t level(uint8_t v) { return v; }
uint8_t level(uint16_t v) { return uint8_t(v >> 8); }
uint8_t level(uint32_t v) { return uint8_t(min<uint32_t>(v, 65535) >> 8); }
uint8_t level(float v) { return isnan(v) ? 0 : uint8_t(clamp(v, 0.f, 1.f) * 255 + .5f); }

// The first three of n channels, or grey (and LA) three times, as 8-bit levels.
template <class T>
void levels(const vector<unsigned char>& px, int n, Rgb8& out) {
    const T* p = reinterpret_cast<const T*>(px.data());
#pragma omp parallel for
    for (size_t i = 0; i < size_t(out.width) * out.height; ++i)
        for (int c = 0; c < 3; ++c) out.data[i * 3 + c] = level(p[i * n + (n >= 3 ? c : 0)]);
}

// The pixel type 1.0 saw: PIL keeps 8 bits, scales 16-bit (and 32-bit integer) grey down, clips float.
OIIO::TypeDesc readType(OIIO::TypeDesc t) {
    switch (t.basetype) {
    case OIIO::TypeDesc::UINT8: case OIIO::TypeDesc::INT8: return OIIO::TypeDesc::UINT8;
    case OIIO::TypeDesc::UINT16: case OIIO::TypeDesc::INT16: return OIIO::TypeDesc::UINT16;
    case OIIO::TypeDesc::UINT32: case OIIO::TypeDesc::INT32: return OIIO::TypeDesc::UINT32;
    default: return OIIO::TypeDesc::FLOAT;
    }
}

// ImageOps.exif_transpose
Rgb8 upright(Rgb8 x, int orientation) {
    if (orientation <= 1 || orientation > 8) return x;
    OIIO::ImageBuf buf(OIIO::ImageSpec(x.width, x.height, 3, OIIO::TypeDesc::UINT8), x.data.data());
    buf.specmod().attribute("Orientation", orientation);
    buf = OIIO::ImageBufAlgo::reorient(buf);
    const OIIO::ImageSpec& s = buf.spec();
    Rgb8 out(s.width, s.height);
    buf.get_pixels(OIIO::ROI(s.x, s.x + s.width, s.y, s.y + s.height, 0, 1, 0, 3), OIIO::TypeDesc::UINT8, out.data.data());
    return out;
}

unique_ptr<OIIO::ImageInput> openStill(const fs::path& path) {
    OIIO::ImageSpec config;
    config.attribute("oiio:UnassociatedAlpha", 1);  // PIL drops alpha without premultiplying
    auto in = OIIO::ImageInput::open(path.string(), &config);
    if (!in) OIIO::geterror();  // not an image: clear OIIO's pending message
    if (in && string(in->format_name()).rfind("FFmpeg", 0) == 0) in.reset();  // movies go through FFmpeg below
    if (in) checkStillSize(in->spec().width, in->spec().height);
    return in;
}

Rgb8 readStill(OIIO::ImageInput& in) {
    const OIIO::ImageSpec& s = in.spec();
    const OIIO::TypeDesc type = readType(s.format);
    const int n = s.nchannels, orientation = s.get_int_attribute("Orientation", 1);
    Rgb8 out(s.width, s.height);
    const bool plain = type == OIIO::TypeDesc::UINT8 && n == 3;
    vector<unsigned char> px(plain ? 0 : size_t(s.width) * s.height * n * type.size());
    if (!in.read_image(0, 0, 0, n, type, plain ? out.data.data() : px.data())) fail("Cannot open image: " + in.geterror());
    if (type == OIIO::TypeDesc::UINT16) levels<uint16_t>(px, n, out);
    else if (type == OIIO::TypeDesc::UINT32) levels<uint32_t>(px, n, out);
    else if (type == OIIO::TypeDesc::FLOAT) levels<float>(px, n, out);
    else if (!plain) levels<uint8_t>(px, n, out);
    return upright(std::move(out), orientation);
}

// ---- RAW (rawdev.py) -------------------------------------------------------------------------

struct Developed {
    string path;
    int64_t mtime = 0;
    int width = 0, height = 0;
    vector<uint16_t> cam;  // linear camera RGB with camera WB, 16-bit
    float m[9];            // camera -> linear sRGB, rows summing to 1
};

int64_t mtimeOf(const fs::path& p) { return fs::last_write_time(p).time_since_epoch().count(); }

// rawdev.develop, cached for the last two files as 1.0's lru_cache(maxsize=2).
// ponytail: two developed files (~150 MB each at 24 MP); raise for RAW+compare workflows.
shared_ptr<const Developed> develop(const string& path, int64_t mtime) {
    static mutex lock;
    static deque<shared_ptr<const Developed>> cache;
    {
        lock_guard g(lock);
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if ((*it)->path == path && (*it)->mtime == mtime) {
                auto hit = *it;
                cache.erase(it);
                cache.push_front(hit);
                return hit;
            }
    }
    auto raw = make_unique<LibRaw>();
    auto& p = raw->imgdata.params;
    p.use_camera_wb = 1, p.output_color = 0, p.gamm[0] = p.gamm[1] = 1, p.no_auto_bright = 1, p.output_bps = 16;
    p.highlight = 0, p.user_flip = -1;
    int e = raw->open_file(path.c_str());
    if (!e) e = raw->unpack();
    if (!e) e = raw->dcraw_process();
    libraw_processed_image_t* img = e ? nullptr : raw->dcraw_make_mem_image(&e);
    if (!img) fail(string("Cannot decode RAW file: ") + libraw_strerror(e));
    auto d = make_shared<Developed>();
    d->path = path, d->mtime = mtime, d->width = img->width, d->height = img->height;
    d->cam.resize(size_t(img->width) * img->height * 3);
    const uint16_t* src = reinterpret_cast<const uint16_t*>(img->data);
#pragma omp parallel for
    for (size_t i = 0; i < size_t(img->width) * img->height; ++i)
        for (int c = 0; c < 3; ++c) d->cam[i * 3 + c] = src[i * img->colors + min(c, img->colors - 1)];
    LibRaw::dcraw_clear_mem(img);
    bool any = false;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) any |= (d->m[r * 3 + c] = raw->imgdata.color.rgb_cam[r][c]) != 0;
    for (int r = 0; r < 3; ++r) {
        if (!any) d->m[r * 4] = 1;  // no matrix: identity
        float sum = d->m[r * 3] + d->m[r * 3 + 1] + d->m[r * 3 + 2];
        for (int c = 0; c < 3; ++c) d->m[r * 3 + c] /= sum;
    }
    lock_guard g(lock);
    cache.push_front(d);
    if (cache.size() > 2) cache.pop_back();
    return d;
}

// rawdev.encode in float32 as NumPy runs it: WB gains, clip, camera matrix, exposure, sRGB, 8 bits.
Rgb8 encode(const Developed& d, int width, int height, const Settings& s) {
    Image x;  // the camera data at a smaller size
    if (width != d.width || height != d.height) {
        x = Image(d.width, d.height);
#pragma omp parallel for
        for (size_t i = 0; i < x.data.size(); ++i) x.data[i] = float(d.cam[i]) / 65535.f;
        x = resizeBilinear(x, width, height);  // lab.resize
    }
    float t = float(s.number("RAW temp") / 200), g = float(s.number("RAW tint") / 200);
    float e[3] = {t, -g, -t}, mean = (((0.f + e[0]) + e[1]) + e[2]) / 3.f, gain[3];
    for (int c = 0; c < 3; ++c) gain[c] = pow(2.f, e[c] - mean);
    float ev = float(pow(2.0, s.number("RAW exposure") / 10));
    Rgb8 out(width, height);
#pragma omp parallel for
    for (size_t i = 0; i < out.data.size(); i += 3) {
        float c[3];
        for (int k = 0; k < 3; ++k) c[k] = clamp((x.width ? x.data[i + k] : float(d.cam[i + k]) / 65535.f) * gain[k], 0.f, 1.f);
        for (int r = 0; r < 3; ++r) {
            float v = (c[0] * d.m[r * 3] + c[1] * d.m[r * 3 + 1] + c[2] * d.m[r * 3 + 2]) * ev;
            out.data[i + r] = uint8_t(display(v) * 255.f + .5f);
        }
    }
    return out;
}

shared_ptr<const Developed> developFile(const fs::path& path) {
    fs::path real = fs::canonical(path);
    return develop(real.string(), mtimeOf(real));
}

// ---- PIL thumbnail ---------------------------------------------------------------------------

uint32_t divisionU32(int divider) {  // libImaging Reduce.c, float on purpose
    uint32_t maxDividend = (1u << 8) * uint32_t(divider);
    float maxInt = float((1 << 30) * 4.0);
    return uint32_t(maxInt / float(maxDividend));
}

// Image.reduce((fx, fy)) on 8-bit RGB: block means with Pillow's fixed-point rounding.
Plane reduce(const Rgb8& from, int fx, int fy) {
    const struct { int w, h, c; const uint8_t* v; const uint8_t* at(int x, int y) const { return v + (size_t(y) * w + x) * c; } }
        in{from.width, from.height, 3, from.data.data()};
    Plane out((in.w + fx - 1) / fx, (in.h + fy - 1) / fy, in.c);
#pragma omp parallel for
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            int bw = min(fx, in.w - x * fx), bh = min(fy, in.h - y * fy), n = bw * bh;
            int shift = (bw == fx && bh == fy) ? (n == 2 ? 1 : n == 4 && fx == 2 ? 2 : n == 16 && fx == 4 ? 4 : 0) : 0;
            uint32_t mult = divisionU32(n), amend = uint32_t(n / 2);
            for (int c = 0; c < in.c; ++c) {
                uint32_t ss = amend;
                for (int yy = 0; yy < bh; ++yy)
                    for (int xx = 0; xx < bw; ++xx) ss += in.at(x * fx + xx, y * fy + yy)[c];
                out.at(x, y)[c] = uint8_t(shift ? ss >> shift : (ss * mult) >> 24);
            }
        }
    return out;
}

}  // namespace

// ---- api -------------------------------------------------------------------------------------

void checkStillSize(int64_t width, int64_t height) {
    if (width * height > maxStillPixels)
        fail("Image size (" + to_string(width * height) + " pixels) exceeds limit of " + to_string(maxStillPixels) +
             " pixels, could be decompression bomb DOS attack.");
}

MediaInfo probe(const fs::path& path) {
    fs::path abs = fs::weakly_canonical(fs::absolute(path));
    if (isRaw(abs)) {
        auto d = developFile(abs);
        MediaInfo m;
        m.path = abs.string(), m.raw = true, m.width = d->width, m.height = d->height;
        return m;
    }
    if (auto in = openStill(abs)) {
        const OIIO::ImageSpec& s = in->spec();
        MediaInfo m;
        m.path = abs.string(), m.width = s.width, m.height = s.height;
        if (s.get_int_attribute("Orientation", 1) >= 5) swap(m.width, m.height);
        return m;
    }
    Format f(abs);
    return videoInfo(f, abs);
}

Rgb8 decodeStill8(const fs::path& path) {
    if (isRaw(path)) {
        auto d = developFile(path);
        Rgb8 x = encode(*d, d->width, d->height, Settings{});
        x.redevelop = [d](int w, int h, const Settings& s) { return toImage(encode(*d, w, h, s)); };
        return x;
    }
    const auto in = openStill(path);
    if (!in) fail("Cannot open image: " + path.string());
    return readStill(*in);
}

Image decodeStill(const fs::path& path) { return toImage(decodeStill8(path)); }

// libjpeg's scaled decode into px; false when it does not apply or the file is damaged. libjpeg reports
// errors by longjmp: px, w and h belong to the caller, and nothing here has a destructor.
static bool scaledJpeg(FILE* file, int side, vector<uint8_t>& px, int& w, int& h) {
    struct Error : jpeg_error_mgr {
        jmp_buf jump;
    } err;
    jpeg_decompress_struct c;
    c.err = jpeg_std_error(&err);
    err.error_exit = [](j_common_ptr p) { longjmp(static_cast<Error*>(p->err)->jump, 1); };  // default: exit()
    err.output_message = [](j_common_ptr) {};
    jpeg_create_decompress(&c);
    if (setjmp(err.jump)) {
        jpeg_destroy_decompress(&c);
        return false;
    }
    jpeg_stdio_src(&c, file);
    jpeg_read_header(&c, TRUE);
    c.scale_num = 1, c.scale_denom = 8;
    while (c.scale_denom > 1 && int(max(c.image_width, c.image_height) / c.scale_denom) < side) c.scale_denom /= 2;
    const bool use = c.scale_denom > 1 && c.num_components != 4;
    if (use) {
        c.out_color_space = JCS_RGB;
        jpeg_start_decompress(&c);
        w = int(c.output_width), h = int(c.output_height);
        px.resize(size_t(w) * h * 3);
        while (c.output_scanline < c.output_height) {
            JSAMPROW row = &px[size_t(c.output_scanline) * w * 3];
            jpeg_read_scanlines(&c, &row, 1);
        }
        jpeg_finish_decompress(&c);
    }
    jpeg_destroy_decompress(&c);
    return use && !err.num_warnings;
}

optional<Image> decodeReduced(const fs::path& path, int side) {
    if (isRaw(path)) return nullopt;
    int orientation = 1, w = 0, h = 0;
    {
        auto in = openStill(path);
        if (!in || string(in->format_name()) != "jpeg") return nullopt;
        orientation = in->spec().get_int_attribute("Orientation", 1);
    }
    unique_ptr<FILE, int (*)(FILE*)> file(fopen(path.string().c_str(), "rb"), fclose);
    vector<uint8_t> px;
    if (!file || !scaledJpeg(file.get(), side, px, w, h)) return nullopt;
    Rgb8 out;
    out.width = w, out.height = h, out.data = std::move(px);
    return toImage(upright(std::move(out), orientation));  // as readStill
}

Image developRaw(const fs::path& path, int width, int height, const Settings& s) {
    return toImage(encode(*developFile(path), width, height, s));
}

struct VideoDecoder::State {
    unique_ptr<Format> file;
    int stream = -1, width = 0, height = 0;  // output size
    AVCodecContext* dec = nullptr;
    unique_ptr<Graph> graph;
    AVPacket* pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc(), *out = av_frame_alloc();
    int64_t offset = 0, duration = 0;  // start in stream time base; -t in microseconds
    int64_t lastPts = AV_NOPTS_VALUE, lastDuration = 0;
    string rate;
    bool demuxed = false, closed = false;
    // The ffmpeg CLI's output sync (fftools video_sync_process): CFR when the file has more than one
    // stream (one stream: VSCFR, which never fills the start). `emitted` counts frames returned.
    bool cfr = false, repeat = false;
    int64_t emitted = 0;
    Rgb8 last;
    ~State() {
        graph.reset();
        avcodec_free_context(&dec);
        av_packet_free(&pkt);
        av_frame_free(&frame);
        av_frame_free(&out);
    }
    AVStream* st() const { return file->ctx->streams[stream]; }

    // Feed one decoded frame (or EOF) into the graph. False when nothing is left to feed.
    bool feed() {
        for (;;) {
            int r = avcodec_receive_frame(dec, frame);
            if (r == AVERROR_EOF) {
                if (!graph) return false;
                if (!closed) av_buffersrc_close(graph->src, lastPts + lastDuration, AV_BUFFERSRC_FLAG_PUSH);
                closed = true;
                return true;
            }
            if (r == AVERROR(EAGAIN)) {
                if (demuxed) return false;
                if (av_read_frame(file->ctx, pkt) < 0) {
                    demuxed = true;
                    avcodec_send_packet(dec, nullptr);
                } else {
                    if (pkt->stream_index == stream) avcodec_send_packet(dec, pkt);  // ffmpeg skips bad packets too
                    av_packet_unref(pkt);
                }
                continue;
            }
            if (r < 0) fail("Video decoding failed");
            int64_t pts = frame->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE || pts - offset < 0) {  // accurate seek: drop frames before -ss
                av_frame_unref(frame);
                continue;
            }
            frame->pts = pts - offset;
            if (!graph) {
                AVBufferSrcParameters* par = av_buffersrc_parameters_alloc();
                par->format = frame->format, par->time_base = st()->time_base;
                par->width = frame->width, par->height = frame->height, par->sample_aspect_ratio = frame->sample_aspect_ratio;
                par->color_space = frame->colorspace, par->color_range = frame->color_range;
                graph = make_unique<Graph>(true, par,
                                           rotationFilters(st()) + "fps=" + rate + ",scale=" + to_string(width) + ":" +
                                               to_string(height) + ",format=rgb24,trim=durationi=" + to_string(duration) + "us");
            }
            AVRational fps = st()->avg_frame_rate.num ? st()->avg_frame_rate : st()->r_frame_rate;
            lastPts = frame->pts;
            lastDuration = frame->duration > 0 ? frame->duration : fps.num ? max<int64_t>(1, av_rescale_q(1, av_inv_q(fps), st()->time_base)) : 1;
            if (av_buffersrc_add_frame(graph->src, frame) < 0) fail("Video decoding failed");
            return true;
        }
    }
};

VideoDecoder::VideoDecoder(const fs::path& path, int width) : state_(new State) {
    fs::path abs = fs::weakly_canonical(fs::absolute(path));
    try {
        state_->file = make_unique<Format>(abs);
        info_ = videoInfo(*state_->file, abs);
        state_->stream = state_->file->video();
        state_->dec = openDecoder(state_->st());
    } catch (...) {
        delete state_;
        throw;
    }
    int w = info_.width, h = info_.height;
    if (width) {  // media.Media.frames: Python round (half to even)
        double f = min(1.0, double(width) / max(w, h));
        w = max(1, int(nearbyint(w * f))), h = max(1, int(nearbyint(h * f)));
    }
    state_->width = w, state_->height = h;
}

VideoDecoder::~VideoDecoder() { delete state_; }

void VideoDecoder::open(double start, double end, Rational rate) {
    State& s = *state_;
    s.graph.reset();
    s.closed = s.demuxed = s.repeat = false;
    s.emitted = 0;
    s.cfr = s.file->ctx->nb_streams > 1;
    s.lastPts = AV_NOPTS_VALUE;
    avcodec_flush_buffers(s.dec);
    Rational r = rate.num ? rate : info_.fps;
    s.rate = to_string(r.num) + "/" + to_string(r.den);
    s.duration = micros(end - start);
    // ffmpeg -ss before -i: seek relative to the file start, backing off for codecs with delay.
    AVFormatContext* fmt = s.file->ctx;
    int64_t ts = micros(start) + (fmt->start_time == AV_NOPTS_VALUE ? 0 : fmt->start_time), seek = ts;
    if (!(fmt->iformat->flags & AVFMT_SEEK_TO_PTS))
        for (unsigned i = 0; i < fmt->nb_streams; ++i)
            if (fmt->streams[i]->codecpar->video_delay) {
                seek -= 3 * AV_TIME_BASE / 23;
                break;
            }
    avformat_seek_file(fmt, -1, INT64_MIN, seek, seek, 0);
    s.offset = av_rescale_q(ts, AV_TIME_BASE_Q, s.st()->time_base);
}

bool VideoDecoder::next(Image& out) {
    Rgb8 frame;
    if (!next(frame)) return false;
    out = toImage(frame);
    return true;
}

bool VideoDecoder::next(Rgb8& out) {
    State& s = *state_;
    if (s.duration <= 0) return false;
    for (;;) {
        int r = s.graph ? av_buffersink_get_frame(s.graph->sink, s.out) : AVERROR(EAGAIN);
        if (s.repeat) {  // CFR filled output slot 0 with the first frame; now the frame itself
            s.repeat = false;
            ++s.emitted;
            out = s.last;
            return true;
        }
        if (r == AVERROR_EOF) return false;
        if (r >= 0) {
            // The CLI's -t also ends the output at its absolute time (a frame at or after the
            // duration is not written), on top of the trim filter, which counts from the first frame.
            const AVRational tb = av_buffersink_get_time_base(s.graph->sink);
            const int64_t pts = s.out->pts;
            if (pts != AV_NOPTS_VALUE && av_compare_ts(pts, tb, s.duration, AV_TIME_BASE_Q) >= 0) {
                av_frame_unref(s.out);
                s.duration = 0;  // done: next() returns false from here on
                return false;
            }
            out.width = s.out->width, out.height = s.out->height;
            out.data.resize(size_t(out.width) * out.height * 3);
            av_image_copy_plane(out.data.data(), out.width * 3, s.out->data[0], s.out->linesize[0], out.width * 3, out.height);
            av_frame_unref(s.out);
            // CFR starts the output at 0: a first frame landing on slot 1 (start between source frames)
            // is written twice. fps output never starts later than slot 1.
            if (s.cfr && s.emitted == 0 && pts != AV_NOPTS_VALUE && pts >= 1) s.repeat = true, s.last = out;
            ++s.emitted;
            return true;
        }
        if (r != AVERROR(EAGAIN)) fail("Video decoding failed");
        if (s.closed || !s.feed()) return false;
    }
}

Rgb8 VideoDecoder::frameAt8(double seconds) {
    // preview.Seek: FFmpeg starts at the first frame at or after -ss; back off half a millisecond so a
    // frame-aligned time returns that frame.
    open(max(0.0, seconds - .0005), info_.duration);
    Rgb8 frame;
    if (!next(frame)) fail("No frame available at the selected time");
    return frame;
}

Image VideoDecoder::frameAt(double seconds) { return toImage(frameAt8(seconds)); }

vector<double> timestamps(const fs::path& path) {
    try {
        Format f(path);
        int v = f.video();
        if (v < 0) return {};
        AVRational tb = f.ctx->streams[v]->time_base;
        double t0 = f.start();
        vector<double> out;
        AVPacket* pkt = av_packet_alloc();
        while (av_read_frame(f.ctx, pkt) >= 0) {
            if (pkt->stream_index == v && pkt->pts != AV_NOPTS_VALUE) out.push_back(round6(av_q2d(tb) * pkt->pts) - t0);
            av_packet_unref(pkt);
        }
        av_packet_free(&pkt);
        sort(out.begin(), out.end());
        out.erase(unique(out.begin(), out.end()), out.end());
        return out;
    } catch (const exception&) {
        return {};
    }
}

static constexpr double eps = .0005;  // the scrubber holds whole milliseconds

int frameIndex(const vector<double>& pts, double fps, double t) {
    if (!pts.empty()) return max(0, int(upper_bound(pts.begin(), pts.end(), t + eps) - pts.begin()) - 1);
    return max(0, int((t + eps) * fps));
}

double frameTime(const vector<double>& pts, double fps, int index) {
    if (!pts.empty()) return pts[size_t(clamp(index, 0, int(pts.size()) - 1))];
    return max(0, index) / fps;
}

vector<float> audioPeaks(const fs::path& path) {
    constexpr int rate = 8000, hop = 80;  // one peak per 10 ms
    vector<int16_t> pcm;
    try {
        Format f(path);
        int a = f.audio();
        if (a < 0) return {};
        AVStream* st = f.ctx->streams[a];
        const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
        AVCodecContext* dec = codec ? avcodec_alloc_context3(codec) : nullptr;
        unique_ptr<AVCodecContext, void (*)(AVCodecContext*)> hold(dec, [](AVCodecContext* c) { avcodec_free_context(&c); });
        if (!dec || avcodec_parameters_to_context(dec, st->codecpar) < 0) return {};
        dec->pkt_timebase = st->time_base;
        if (avcodec_open2(dec, codec, nullptr) < 0) return {};
        AVBufferSrcParameters* par = av_buffersrc_parameters_alloc();
        par->format = dec->sample_fmt, par->time_base = {1, dec->sample_rate}, par->sample_rate = dec->sample_rate;
        av_channel_layout_copy(&par->ch_layout, &dec->ch_layout);
        Graph g(false, par, "aformat=sample_fmts=s16:sample_rates=8000:channel_layouts=mono");  // ffmpeg -ac 1 -ar 8000 -f s16le
        AVPacket* pkt = av_packet_alloc();
        AVFrame *frame = av_frame_alloc(), *out = av_frame_alloc();
        auto drain = [&] {
            while (av_buffersink_get_frame(g.sink, out) >= 0) {
                auto* s = reinterpret_cast<const int16_t*>(out->data[0]);
                pcm.insert(pcm.end(), s, s + out->nb_samples);
                av_frame_unref(out);
            }
        };
        auto receive = [&] {
            while (avcodec_receive_frame(dec, frame) >= 0) {
                av_buffersrc_add_frame(g.src, frame);
                drain();
            }
        };
        while (av_read_frame(f.ctx, pkt) >= 0) {
            if (pkt->stream_index == a && avcodec_send_packet(dec, pkt) >= 0) receive();
            av_packet_unref(pkt);
        }
        avcodec_send_packet(dec, nullptr);
        receive();
        av_buffersrc_add_frame(g.src, nullptr);
        drain();
        av_packet_free(&pkt);
        av_frame_free(&frame);
        av_frame_free(&out);
    } catch (const exception&) {
        return {};
    }
    // ponytail: whole track decoded in memory (~16 kB/s at 8 kHz); stream it if hour-long clips matter.
    vector<float> peaks((pcm.size() + hop - 1) / hop);
    for (size_t i = 0; i < pcm.size(); ++i) peaks[i / hop] = max(peaks[i / hop], float(abs(int(pcm[i]))) / 32768.f);
    return peaks;
}

Image proxy(const Image& full, int maxWidth, int maxHeight) { return toImage(proxy(toRgb8(full), maxWidth, maxHeight)); }

Rgb8 proxy(const Rgb8& full, int maxWidth, int maxHeight) {
    // PIL Image.thumbnail((maxWidth, maxHeight)): keep the aspect, BICUBIC with reducing_gap 2.
    int W = full.width, H = full.height, x = maxWidth, y = maxHeight;
    if (x >= W && y >= H) return full;
    double aspect = double(W) / H;
    auto roundAspect = [](double number, auto key) {
        double lo = floor(number), hi = ceil(number);
        return max(int(key(hi) < key(lo) ? hi : lo), 1);
    };
    if (double(x) / y >= aspect)
        x = roundAspect(y * aspect, [&](double n) { return fabs(aspect - n / y); });
    else
        y = roundAspect(x / aspect, [&](double n) { return n == 0 ? 0 : fabs(aspect - x / n); });
    if (x == W && y == H) return full;
    int fx = max(1, int(double(W) / x / 2)), fy = max(1, int(double(H) / y / 2));
    Plane p = reduce(full, fx, fy);  // 1 x 1 blocks: a copy
    Plane q = pil::resize(p, x, y, pil::Bicubic, {0, 0, double(W) / fx, double(H) / fy});
    Rgb8 out;
    out.width = q.w, out.height = q.h, out.data = std::move(q.v);
    out.redevelop = full.redevelop;  // PIL's resize keeps im.info, so the RAW proof stays redevelopable
    return out;
}
