// api/export.h against 1.0 test_export_stills.py, test_export_video.py, test_encoder.py and the
// publish part of test_media.py. Needs the ffmpeg/ffprobe tools to make sources and inspect outputs.
#include <OpenImageIO/imageio.h>
#include <webp/mux.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <csignal>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include "check.h"
#include "colour.h"
#include "export.h"
#include "graph.h"

// lutio.publish fallback: 1.0 patches os.link; here the executable's link() wins over libc's.
static bool noHardLinks = false;
extern "C" int link(const char* from, const char* to) {
    if (noHardLinks) return errno = EPERM, -1;
    return int(syscall(SYS_link, from, to));
}

namespace {

using Stream = std::map<std::string, std::string>;
std::vector<Stream> streams(const fs::path& p) {
    std::string cmd = "ffprobe -v error -of compact=p=0 -show_entries "
                      "stream=codec_type,codec_name,pix_fmt,duration,nb_frames,color_primaries,color_transfer,color_space,color_range '" +
                      p.string() + "'";
    FILE* f = popen(cmd.c_str(), "r");
    CHECK(f);
    std::vector<Stream> out;
    char line[4096];
    while (fgets(line, sizeof line, f)) {
        Stream s;
        std::stringstream ss(line);
        std::string kv;
        while (std::getline(ss, kv, '|')) {
            if (!kv.empty() && kv.back() == '\n') kv.pop_back();
            auto eq = kv.find('=');
            if (eq != std::string::npos) s[kv.substr(0, eq)] = kv.substr(eq + 1);
        }
        out.push_back(s);
    }
    pclose(f);
    return out;
}
std::string bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
bool tempLeft(const fs::path& d) {
    for (auto& e : fs::directory_iterator(d))
        if (e.path().filename().string().starts_with("tmp")) return true;
    return false;
}
template <class F> std::string throws(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}
std::string bytes(const fs::path& p);
std::vector<uint8_t> icc(const fs::path& p) {
    if (p.extension() == ".webp") {  // OpenImageIO does not read the ICCP chunk
        const std::string b = bytes(p);
        const WebPData in{reinterpret_cast<const uint8_t*>(b.data()), b.size()};
        WebPMux* mux = WebPMuxCreate(&in, 0);
        WebPData chunk{};
        std::vector<uint8_t> v;
        if (mux && WebPMuxGetChunk(mux, "ICCP", &chunk) == WEBP_MUX_OK) v.assign(chunk.bytes, chunk.bytes + chunk.size);
        WebPMuxDelete(mux);
        return v;
    }
    auto in = OIIO::ImageInput::open(p.string());
    CHECK(in);
    const OIIO::ParamValue* v = in->spec().find_attribute("ICCProfile");
    if (!v) return {};
    const uint8_t* b = static_cast<const uint8_t*>(v->data());
    return {b, b + v->type().size()};
}
std::vector<float> pixels(const fs::path& p, OIIO::TypeDesc* type = nullptr) {
    auto in = OIIO::ImageInput::open(p.string());
    CHECK(in);
    if (type) *type = in->spec().format;
    std::vector<float> v(size_t(in->spec().width) * in->spec().height * 3);
    CHECK(in->read_image(0, 0, 0, 3, OIIO::TypeDesc::FLOAT, v.data()));
    return v;
}
ExportJob job(const fs::path& src, const fs::path& dst, const Settings& p, double start = 0, std::optional<double> end = {},
              std::string codec = "") {
    ExportJob j;
    j.source = src;
    j.target = dst;
    j.grade = p;
    j.start = start;
    j.end = end;
    j.codec = codec;
    return j;
}
const auto never = [] { return false; };
const auto ignore = [](int) {};

void stills(const fs::path& d) {
    for (const StillFormat& f : stillFormats) CHECK(stillAvailable(f.ext));
    CHECK(normalExtension("a.JPEG") == ".jpg" && normalExtension("b.Tiff") == ".tif" && normalExtension("c.EXR") == ".exr");
    Image src(64, 48);
    for (size_t i = 0; i < src.data.size(); ++i) src.data[i] = float(int(i * 255 / (src.data.size() - 1))) / 255;
    {
        auto out = OIIO::ImageOutput::create("png");
        OIIO::ImageSpec spec(64, 48, 3, OIIO::TypeDesc::UINT8);
        CHECK(out->open((d / "src.png").string(), spec) && out->write_image(OIIO::TypeDesc::FLOAT, src.data.data()) && out->close());
    }
    const Settings p({{"Exposure", 3}, {"Contrast", 20}, {"Grain", 10}});
    Image raw = Graph().run(src, p, {});
    std::vector<float> deep(raw.data.size()), eight(raw.data.size());
    for (size_t i = 0; i < raw.data.size(); ++i) {
        deep[i] = std::clamp(raw.data[i], 0.f, 1.f);
        eight[i] = float(int(deep[i] * 255 + .5f)) / 255;
        CHECK(std::fabs(deep[i] - eight[i]) <= .5 / 255 + 1e-6);
    }
    std::set<int> l16, l8;
    for (size_t i = 0; i < deep.size(); ++i) l16.insert(int(std::lround(deep[i] * 65535))), l8.insert(int(std::lround(eight[i] * 255)));
    CHECK(l16.size() > l8.size());  // float render keeps more levels

    // Every still format through the atomic publish path, never twice.
    for (const StillFormat& f : stillFormats) {
        const fs::path t = d / (std::string("out") + f.ext);
        ExportResult r = exportMedia(job(d / "src.png", t, p), ignore, never);
        CHECK(r.output == t && r.encoder.empty());
        CHECK(throws([&] { exportMedia(job(d / "src.png", t, p), ignore, never); }) == "Choose a new output filename");
    }
    std::vector<float> png = pixels(d / "out.png");
    { Image a(64, 48), b(64, 48); a.data = png; b.data = eight; CHECK(compare(a, b, "png vs render").max < 1e-6); }
    CHECK(icc(d / "out.png") == iccProfile("sRGB") && icc(d / "out.jpg") == iccProfile("sRGB") && icc(d / "out.tif") == iccProfile("sRGB") &&
          icc(d / "out.webp") == iccProfile("sRGB"));
    {
        auto in = OIIO::ImageInput::open((d / "out.webp").string());
        CHECK(in && in->spec().width == 64 && in->spec().height == 48);
    }
    {  // A full disk during the WebP ICC re-mux fails the write instead of leaving a truncated file.
        const auto full = fs::file_size(d / "out.webp");
        rlimit old{}, lim{};
        getrlimit(RLIMIT_FSIZE, &old);
        lim = {rlim_t(full - 1), old.rlim_max};
        std::signal(SIGXFSZ, SIG_IGN);
        setrlimit(RLIMIT_FSIZE, &lim);
        const std::string e = throws([&] { writeStill(d / "short.webp", raw, p); });
        setrlimit(RLIMIT_FSIZE, &old);
        CHECK(!e.empty());
    }
    {  // Exports render on the backend LUMEN_BACKEND picks (1.0 batch), so they read it too.
        setenv("LUMEN_BACKEND", "metal", 1);
        const std::string e = throws([&] { exportMedia(job(d / "src.png", d / "backend.png", p), ignore, never); });
        unsetenv("LUMEN_BACKEND");
        CHECK(e == "LUMEN_BACKEND must be auto, cpu, vulkan or python" && !fs::exists(d / "backend.png"));
    }
    OIIO::TypeDesc type;
    std::vector<float> tif = pixels(d / "out.tif", &type);
    CHECK(type == OIIO::TypeDesc::UINT16);
    double e = 0;
    for (size_t i = 0; i < tif.size(); ++i) e = std::max(e, double(std::fabs(tif[i] - deep[i])));
    CHECK(e <= .5 / 65535 + 1e-6);
    std::printf("  tiff16 vs float render max %.3g\n", e);
    std::vector<float> exr = pixels(d / "out.exr", &type);
    CHECK(type == OIIO::TypeDesc::HALF);
    e = 0;
    for (size_t i = 0; i < exr.size(); ++i) {
        const float v = deep[i], lin = v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
        e = std::max(e, double(std::fabs(exr[i] - lin)));
    }
    CHECK(e < 2e-3);
    CHECK(!tempLeft(d));
    std::printf("  exr vs linear render max %.3g\n", e);

    // Output space: TIFF converted at float precision with its profile; JPEG 8-bit with its profile.
    const Settings p3 = p.with("Output space", 2);
    exportMedia(job(d / "src.png", d / "p3.tif", p3), ignore, never);
    exportMedia(job(d / "src.png", d / "p3.jpg", p3), ignore, never);
    CHECK(icc(d / "p3.tif") == iccProfile("Display P3") && icc(d / "p3.jpg") == iccProfile("Display P3"));
    Image dimg(64, 48);
    dimg.data = deep;
    Image want = convertColour(dimg, "sRGB", "Display P3");
    tif = pixels(d / "p3.tif");
    for (size_t i = 0; i < tif.size(); ++i) CHECK(std::fabs(tif[i] - want.data[i]) <= .5 / 65535 + 1e-6);
    CHECK(throws([&] { exportMedia(job(d / "src.png", d / "out.bmp", p), ignore, never); }) == "Unsupported still format .bmp");

    // A photo with every crystal reports progress while it develops and stops when cancelled.
    const Settings crystals = p.with("Renderer", 1).with("Discrete sites", 3).with("Grain", 100);
    std::vector<int> done;
    const ExportResult part = exportMedia(job(d / "src.png", d / "crystals.png", crystals), [&](int v) { done.push_back(v); },
                                          [&] { return !done.empty(); });
    CHECK(!part.output && done.size() == 1 && done[0] > 0 && done[0] < 100);
    CHECK(!fs::exists(d / "crystals.png") && !tempLeft(d));

    // Numbered frames for a trimmed clip, published as one folder.
    const fs::path clip = d / "clip.mp4";
    CHECK(std::system(("ffmpeg -v error -f lavfi -i testsrc2=size=64x36:rate=10 -t 1 -c:v libx264 '" + clip.string() + "'").c_str()) == 0);
    for (const char* ext : sequenceExtensions) {
        const fs::path t = d / (std::string("seq") + ext);
        ExportResult r = exportMedia(job(clip, t, p, .2, .6), ignore, never);
        CHECK(r.output == d / "seq");
        std::set<std::string> names;
        for (auto& f : fs::directory_iterator(d / "seq")) names.insert(f.path().filename().string());
        std::set<std::string> want;
        for (int i = 2; i < 6; ++i) {
            char n[32];
            std::snprintf(n, sizeof n, "seq_%06d%s", i, ext);
            want.insert(n);
        }
        CHECK(names == want);
        CHECK(throws([&] { exportMedia(job(clip, t, p, .2, .6), ignore, never); }) == "Choose a new output name");
        fs::rename(d / "seq", d / (std::string("done") + (ext + 1)));
    }
    std::vector<int> events;
    ExportResult r = exportMedia(job(clip, d / "stop.tif", p, 0, 1), [&](int v) { events.push_back(v); },
                                 [&] { return events.size() >= 2; });
    CHECK(!r.output && !fs::exists(d / "stop") && !tempLeft(d));
    std::puts("PASS PNG/JPEG/WebP/16-bit TIFF/EXR stills, ICC, float precision, overwrite guard, PNG/TIFF/EXR sequences, cancel");
}

const std::map<std::string, std::array<std::string, 3>> expect = {  // encoder -> codec, pix_fmt, audio
    {"x264", {"h264", "yuv420p", "aac"}}, {"nvenc", {"h264", "yuv420p", "aac"}},
    {"x265", {"hevc", "yuv420p10le", "aac"}}, {"hevc_nvenc", {"hevc", "yuv420p10le", "aac"}},
    {"prores_hq", {"prores", "yuv422p10le", "pcm_s16le"}}, {"prores_4444", {"prores", "yuv444p12le", "pcm_s16le"}},
    {"dnxhr_hq", {"dnxhd", "yuv422p", "pcm_s16le"}}, {"dnxhr_hqx", {"dnxhd", "yuv422p10le", "pcm_s16le"}},
    {"svtav1", {"av1", "yuv420p10le", "aac"}}, {"av1_nvenc", {"av1", "yuv420p10le", "aac"}}};

// test_encoder.verify
void verify(const fs::path& p) {
    auto s = streams(p);
    CHECK(s.size() == 2 && s[0]["codec_name"] == "h264" && s[1]["codec_name"] == "aac");
    CHECK(s[0]["nb_frames"] == "12" && s[0]["pix_fmt"] == "yuv420p");
    for (auto& x : s) CHECK(std::fabs(std::stod(x["duration"]) - .5) < .05);
}

void video(const fs::path& d) {
    const fs::path source = d / "source.mp4";
    CHECK(std::system(("ffmpeg -v error -f lavfi -i testsrc2=size=320x180:rate=24 -f lavfi -i sine=frequency=440 -t 1 "
                       "-c:v libx264 -c:a aac '" + source.string() + "'").c_str()) == 0);
    const std::string original = bytes(source);
    const MediaInfo clip = probe(source);
    CHECK(clip.audio && clip.width == 320 && clip.fps == (Rational{24, 1}));
    std::set<std::string> listed, used;
    for (const Encoder& e : encoders()) listed.insert(e.key);
    for (const Codec& c : codecs())
        for (const char* e : c.encoders) used.insert(e);
    CHECK(listed == used && listed.size() == expect.size());
    const Settings defaults;

    const std::vector<std::string> keys = availableCodecs(clip.width, clip.height, clip.fps);
    std::string list;
    for (auto& k : keys) list += " " + k;
    std::printf("  working codecs:%s\n", list.c_str());
    CHECK(std::find(keys.begin(), keys.end(), "x264") != keys.end());
    for (const std::string& key : keys) {
        if (key == "auto" || key == "nvenc") continue;
        const Codec& c = *std::find_if(codecs().begin(), codecs().end(), [&](const Codec& c) { return key == c.key; });
        const fs::path t = d / (key + "." + c.container);
        ExportResult r = exportMedia(job(source, t, defaults, .25, .75, key), ignore, never);
        CHECK(r.output == t);
        auto s = streams(t);
        CHECK(s.size() == 2);
        const auto& want = expect.at(r.encoder);
        std::printf("  %-12s %-10s %s %s %s\n", key.c_str(), r.encoder.c_str(), s[0]["codec_name"].c_str(), s[0]["pix_fmt"].c_str(), s[1]["codec_name"].c_str());
        CHECK(s[0]["codec_name"] == want[0] && s[0]["pix_fmt"] == want[1] && s[1]["codec_name"] == want[2]);
        const std::string dur = s[0]["duration"] != "N/A" ? s[0]["duration"] : s[1]["duration"];
        CHECK(std::fabs(std::stod(dur) - .5) < .06);
        CHECK(s[0]["color_space"] == "smpte170m" && s[0]["color_transfer"] == "iec61966-2-1");  // ProRes leaves range unknown, as the ffmpeg CLI
        const std::string text = describeExport(key, clip.width, clip.height, clip.fps, clip.audio, true);
        CHECK(text.find("Pixel format") != std::string::npos && text.find("Bit depth") != std::string::npos &&
              text.find("Range  Limited") != std::string::npos && text.find("24.000 fps  (24)") != std::string::npos);
    }
    const fs::path quiet = d / "quiet.mp4";
    ExportJob q = job(source, quiet, defaults, .25, .75, "x264");
    q.audio = false;
    exportMedia(q, ignore, never);
    auto qs = streams(quiet);
    CHECK(qs.size() == 1 && qs[0]["codec_type"] == "video");
    CHECK(describeExport("x264", 320, 180, {24, 1}, true, false).find("Audio  Off") != std::string::npos);
    CHECK(describeExport("x264", 320, 180, {24, 1}, false, true).find("source has no audio") != std::string::npos);
    CHECK(describeExport("prores_hq", 320, 180, {24000, 1001}, true, true).find("23.976 fps  (24000/1001)") != std::string::npos);
    CHECK(throws([&] { encoderCandidates("bogus", 320, 180, {24, 1}); }).starts_with("LUMEN_ENCODER must be one of auto, nvenc, x264, h265"));

    // Colour tags follow the output space (colour.video_filter).
    exportMedia(job(source, d / "p3.mp4", defaults.with("Output space", 2), .25, .75, "x264"), ignore, never);
    auto p3 = streams(d / "p3.mp4");
    CHECK(p3[0]["color_primaries"] == "smpte432" && p3[0]["color_transfer"] == "iec61966-2-1" && p3[0]["color_range"] == "tv");
    exportMedia(job(source, d / "709.mp4", defaults.with("Output space", 1), .25, .75, "x264"), ignore, never);
    CHECK(streams(d / "709.mp4")[0]["color_transfer"] == "bt709");

    // Cancel mid-encode: no output, no temporary folder, source and existing output untouched.
    const bool pro = std::find(keys.begin(), keys.end(), "prores_hq") != keys.end();
    const std::string proKey = pro ? "prores_hq" : "x264";
    const fs::path existing = d / (proKey + (pro ? ".mov" : ".mp4"));
    std::vector<int> events;
    ExportResult r = exportMedia(job(source, d / "cancel.mov", defaults, .25, .75, proKey), [&](int v) { events.push_back(v); },
                                 [&] { return events.size() >= 2; });
    CHECK(!r.output && !fs::exists(d / "cancel.mov"));
    const std::string kept = bytes(existing);
    CHECK(throws([&] { exportMedia(job(source, existing, defaults, .25, .75, proKey), ignore, never); }) == "Choose a new output filename");
    CHECK(bytes(existing) == kept && bytes(source) == original);
    std::puts("PASS codec probe, H.265/ProRes/DNxHR/AV1 exports, audio choice, colour tags, describe and cancel safety");

    // test_encoder: LUMEN_ENCODER policy.
    const bool nvenc = nvencAvailable(clip.width, clip.height, clip.fps);
    std::printf("  NVENC encode probe: %s\n", nvenc ? "passed" : "unavailable");
    const std::vector<std::pair<const char*, const char*>> modes = {
        {nullptr, "x264"}, {"x264", "x264"}, {"auto", nvenc ? "nvenc" : "x264"}, {"nvenc", nvenc ? "nvenc" : nullptr}};
    for (auto [mode, want] : modes) {
        const fs::path t = d / (std::string("mode_") + (mode ? mode : "None") + ".mp4");
        if (mode) setenv("LUMEN_ENCODER", mode, 1);
        else unsetenv("LUMEN_ENCODER");
        if (!want) {
            CHECK(throws([&] { exportMedia(job(source, t, defaults, .25, .75), ignore, never); }).find("NVENC") != std::string::npos);
            CHECK(!fs::exists(t));
        } else {
            CHECK(exportMedia(job(source, t, defaults, .25, .75), ignore, never).encoder == want);
            verify(t);
        }
    }
    setenv("LUMEN_ENCODER", "nvenc", 1);
    CHECK(exportMedia(job(source, d / "override.mp4", defaults, .25, .75, "x264"), ignore, never).encoder == "x264");
    verify(d / "override.mp4");
    if (nvenc) {
        // A hardware encoder that fails after a successful probe: restart on the next candidate.
        auto& table = const_cast<std::vector<Encoder>&>(encoders());
        for (Encoder& e : table)
            if (std::string(e.key).find("nvenc") != std::string::npos) e.ffmpegName = "invalid_encoder_for_test";
        setenv("LUMEN_ENCODER", "auto", 1);
        events.clear();
        CHECK(exportMedia(job(source, d / "retry.mp4", defaults, .25, .75), [&](int v) { events.push_back(v); }, never).encoder == "x264");
        CHECK(std::is_sorted(events.begin(), events.end()) && std::adjacent_find(events.begin(), events.end()) == events.end() && events.back() == 100);
        verify(d / "retry.mp4");
        for (auto [codec, soft] : {std::pair{"h265", "x265"}, {"av1", "svtav1"}}) {
            const fs::path t = d / (std::string("cpu_") + codec + ".mp4");
            CHECK(exportMedia(job(source, t, defaults, .25, .75, codec), ignore, never).encoder == soft);
            CHECK(streams(t)[0]["pix_fmt"] == expect.at(soft)[1]);
        }
    }
    // A render error propagates untouched and leaves no output.
    CHECK(throws([&] { exportMedia(job(source, d / "failed.mp4", Settings({{"Halation", 10}, {"Gauge", 99}}), .25, .75, "x264"), ignore, never); }) ==
          "Invalid Gauge");
    CHECK(!fs::exists(d / "failed.mp4"));
    events.clear();
    r = exportMedia(job(source, d / "cancel.mp4", defaults, .25, .75, "x264"), [&](int v) { events.push_back(v); },
                    [&] { return events.size() >= 3; });
    CHECK(events.size() == 3 && !r.output && !fs::exists(d / "cancel.mp4"));
    CHECK(throws([&] { exportMedia(job(source, source, defaults), ignore, never); }) == "Choose a new output filename");
    CHECK(bytes(source) == original);
    for (auto& e : fs::directory_iterator(d)) CHECK(!e.is_directory());
    std::puts("PASS default x264, auto, strict NVENC, encode retry, trim, AAC, cancellation and overwrite guard");
}

void publishing(const fs::path& d) {
    std::ofstream(d / "a") << "done";
    noHardLinks = true;
    publish(d / "a", d / "b");
    noHardLinks = false;
    CHECK(bytes(d / "b") == "done" && !fs::exists(d / "a"));
    std::ofstream(d / "c") << "new";
    CHECK(!throws([&] { publish(d / "c", d / "b"); }).empty());
    noHardLinks = true;
    CHECK(!throws([&] { publish(d / "c", d / "b"); }).empty());
    noHardLinks = false;
    CHECK(bytes(d / "b") == "done" && fs::exists(d / "c"));
    publish(d / "c", d / "e");
    CHECK(bytes(d / "e") == "new");
    std::puts("PASS hard-link fallback, no overwrite");
}

struct Folder {
    fs::path path;
    explicit Folder(const char* name) : path(fs::temp_directory_path() / (name + std::to_string(getpid()))) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~Folder() { fs::remove_all(path); }
};

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    unsetenv("LUMEN_ENCODER");
    { Folder f("lumen_export_publish"); publishing(f.path); }
    { Folder f("lumen_export_stills"); stills(f.path); }
    { Folder f("lumen_export_video"); video(f.path); }
}
