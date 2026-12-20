// api/media.h against 1.0 media.Media, rawdev, transport and PIL thumbnail (tools/ref_media.py), plus
// the 1.0 test_media / test_raw / test_seek / test_validation_av cases that concern decoding.
#include <cstring>
#include <fstream>
#include <unistd.h>
#include <nlohmann/json.hpp>
#include "check.h"
#include "graph.h"
#include "media.h"

namespace fs = std::filesystem;
using std::string;
const fs::path dir = "tests/ref/media";

// Frames stacked top to bottom in one reference image.
Image slice(const Image& stack, int index, int height) {
    Image out(stack.width, height);
    std::memcpy(out.data.data(), stack.data.data() + size_t(index) * stack.width * height * 3, out.data.size() * sizeof(float));
    return out;
}

bool same(const Image& a, const Image& b) { return a.width == b.width && a.height == b.height && a.data == b.data; }

template <class F> string thrown(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

// Python str(float) for the short decimals used here.
static std::string fmt(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    return b;
}

int main() {
    const double level = 1 / 255.0 + 1e-6;
    nlohmann::json info = nlohmann::json::parse(std::ifstream(dir / "media.json"));

    // Probe: stills (size after EXIF orientation, RAW after the camera flip) and clips.
    for (auto& [name, want] : info.items()) {
        MediaInfo m = probe(dir / name);
        std::printf("  probe %-12s %dx%d %s\n", name.c_str(), m.width, m.height, m.still ? "still" : "video");
        CHECK(fs::path(m.path).is_absolute() && m.still == want["still"].get<bool>());
        CHECK(m.width == want["width"].get<int>() && m.height == want["height"].get<int>());
        CHECK(m.raw == (fs::path(name).extension() == ".dng"));
        if (m.still) {
            CHECK(m.duration == 0);
            continue;
        }
        CHECK(m.duration == want["duration"].get<double>() && m.audio == want["audio"].get<bool>());
        CHECK(m.fps.num == want["fps"][0].get<int64_t>() && m.fps.den == want["fps"][1].get<int64_t>());
        CHECK(m.rotation == want["rotation"].get<int>());
        CHECK(timestamps(dir / name) == want["timestamps"].get<std::vector<double>>());
        auto peaks = audioPeaks(dir / name);
        auto ref = want["peaks"].get<std::vector<float>>();
        CHECK(peaks.size() == ref.size());
        double worst = 0;
        for (size_t i = 0; i < ref.size(); ++i) worst = std::max(worst, double(std::fabs(peaks[i] - ref[i])));
        std::printf("  peaks %-12s n %zu max %.3g\n", name.c_str(), ref.size(), worst);
        CHECK(worst <= 1e-6);
    }
    CHECK(audioPeaks(dir / "mute.mp4").empty() && audioPeaks(dir / "grey16.png").empty());
    CHECK(timestamps("missing.mp4").empty());
    CHECK(!thrown([] { probe("missing.mp4"); }).empty());
    CHECK(!thrown([] { probe(dir / "media.json"); }).empty());
    {  // a header claiming 20000 x 20000: refused before allocating (Pillow DecompressionBombError)
        const fs::path bomb = fs::temp_directory_path() / "lumen_bomb.ppm";
        std::ofstream(bomb) << "P6\n20000 20000\n255\n" << string(64, '\0');
        const string want = "Image size (400000000 pixels) exceeds limit of 178956970 pixels, could be decompression bomb DOS attack.";
        CHECK(thrown([&] { probe(bomb); }) == want && thrown([&] { decodeStill(bomb); }) == want);
        fs::remove(bomb);
    }

    // Stills: 8-bit proofs as 1.0 (16-bit grey >> 8, float grey clipped, RGBA alpha dropped, EXIF transposed).
    for (string name : {"grey16.png", "grey.tif", "rgba.png", "orient6.jpg", "a.dng", "r.dng"}) {
        string base = "still_" + name;
        base[base.rfind('.')] = '_';
        CHECK(compare(decodeStill(dir / name), loadReference((dir / base).string()).image, base.c_str()).max <= level);
    }
    for (string name : {"grey16.png", "grey.tif"}) {  // test_media: monotonic ramps reaching both ends
        Image g = decodeStill(dir / name);
        CHECK(g.data[0] <= 1 / 255.f && g.data[(g.width - 1) * 3] >= 254 / 255.f);
        for (int x = 1; x < g.width; ++x) CHECK(g.data[x * 3] >= g.data[(x - 1) * 3]);
    }

    // RAW: rawdev.apply with each key, at the proof size and a thumbnail size.
    for (string name : {"raw_exposure", "raw_temp", "raw_mixed_thumb"}) {
        Reference ref = loadReference((dir / name).string());
        Image out = developRaw(dir / "a.dng", ref.image.width, ref.image.height, ref.settings);
        CHECK(compare(out, ref.image, name.c_str()).max <= level);
    }
    Image proof = decodeStill(dir / "a.dng");
    CHECK(same(developRaw(dir / "a.dng", 64, 48, Settings{}), proof));  // all keys 0: the proof
    auto px = [](const Image& im, int x, int y, int c) { return im.data[(size_t(y) * im.width + x) * 3 + c] * 255; };
    // test_raw: camera WB leaves grey neutral near 0.18 linear; the red half stays red; keys move it.
    CHECK(std::fabs(px(proof, 48, 24, 0) - px(proof, 48, 24, 2)) <= 3 && px(proof, 48, 24, 1) > 100 && px(proof, 48, 24, 1) < 140);
    CHECK(px(proof, 8, 24, 0) > px(proof, 8, 24, 1) + 80 && px(proof, 8, 24, 0) > px(proof, 8, 24, 2) + 80);
    Image warm = developRaw(dir / "a.dng", 64, 48, Settings({{"RAW temp", 60}}));
    Image mag = developRaw(dir / "a.dng", 64, 48, Settings({{"RAW tint", 60}}));
    Image bright = developRaw(dir / "a.dng", 64, 48, Settings({{"RAW exposure", 10}}));
    CHECK(px(warm, 48, 24, 0) > px(warm, 48, 24, 2) + 20 && px(bright, 48, 24, 1) > px(proof, 48, 24, 1) + 30);
    CHECK(px(mag, 48, 24, 1) < std::min(px(mag, 48, 24, 0), px(mag, 48, 24, 2)) - 10);
    {  // engine.render's rawdev.apply: Graph redevelops a RAW proof (and its proxy) with the RAW keys.
        const Settings k({{"RAW exposure", 20}, {"RAW temp", -30}});
        CHECK(same(Graph().run(proof, k, {}), Graph().run(developRaw(dir / "a.dng", 64, 48, k), k, {})));
        CHECK(same(Graph().run(proxy(proof, 32, 32), k, {}), Graph().run(developRaw(dir / "a.dng", 32, 24, k), k, {})));
        CHECK(!same(Graph().run(proof, k, {}), Graph().run(proof, Settings({{"RAW temp", -30}}), {})));
    }
    {  // Session cache keyed by mtime: a rewritten file is developed again.
        fs::path tmp = fs::temp_directory_path() / ("lumen_media_" + std::to_string(::getpid()));
        fs::create_directories(tmp);
        fs::copy_file(dir / "a.dng", tmp / "x.DNG", fs::copy_options::overwrite_existing);
        CHECK(decodeStill(tmp / "x.DNG").width == 64);
        fs::copy_file(dir / "r.dng", tmp / "x.DNG", fs::copy_options::overwrite_existing);
        fs::last_write_time(tmp / "x.DNG", fs::last_write_time(tmp / "x.DNG") + std::chrono::seconds(5));
        MediaInfo r = probe(tmp / "x.DNG");
        CHECK(r.raw && r.width == 48 && r.height == 64);
        std::ofstream(tmp / "bad.nef") << "not a raw file";
        string e = thrown([&] { decodeStill(tmp / "bad.nef"); });
        CHECK(e.rfind("Cannot decode RAW file: ", 0) == 0);
        fs::remove_all(tmp);
    }

    // Video: preview.Seek frames, playback frames at 12 fps, frame counts, rotation.
    for (string name : {"clip.mp4", "vfr.mp4", "rotated.mp4", "mute.mp4"}) {
        string base = name.substr(0, name.find('.')) + "_mp4";
        Reference seek = loadReference((dir / (base + "_seek")).string());
        VideoDecoder d(dir / name, 48);
        string times = seek.settings.text("times");
        int n = 0;
        std::vector<Image> got;
        for (size_t at = 0; at < times.size(); at = times.find(',', at) + 1, ++n) {
            got.push_back(d.frameAt(std::stod(times.substr(at))));
            if (times.find(',', at) == string::npos) break;
        }
        int h = got[0].height;
        CHECK(seek.image.height == h * int(got.size()));
        for (int i = 0; i < int(got.size()); ++i) CHECK(compare(got[i], slice(seek.image, i, h), (base + " seek").c_str()).max <= level);

        Reference play = loadReference((dir / (base + "_play")).string());
        VideoDecoder p(dir / name, 40);
        p.open(.2, .75, {12, 1});
        Image f;
        int count = 0;
        while (p.next(f)) {
            CHECK(f.height * (count + 1) <= play.image.height);
            CHECK(compare(f, slice(play.image, count, f.height), (base + " play").c_str()).max <= level);
            ++count;
        }
        CHECK(count == info[name]["play_frames"].get<int>());

        // test_seek: every frame at the clip rate; on constant-rate clips frameAt at each source
        // timestamp returns exactly that frame (VFR output is resampled to the average rate).
        VideoDecoder all(dir / name, 48);
        all.open(0, all.info().duration);
        std::vector<Image> every;
        while (all.next(f)) every.push_back(f);
        CHECK(int(every.size()) == info[name]["all_frames"].get<int>());
        auto pts = timestamps(dir / name);
        if (name != "vfr.mp4")
            for (size_t i = 0; i < every.size(); ++i) CHECK(same(all.frameAt(pts[i]), every[i]));
        CHECK(thrown([&] { all.frameAt(all.info().duration + 1); }) == "No frame available at the selected time");
    }
    CHECK(thrown([] { VideoDecoder(dir / "clip.mp4").frameAt(.99); }) == "No frame available at the selected time");
    {
        VideoDecoder d(dir / "rotated.mp4");
        Image f = d.frameAt(.5);
        CHECK(f.width == 96 && f.height == 160);  // test_validation_av: rotated clip keeps its displayed size
        CHECK(compare(f, loadReference((dir / "rotated_full").string()).image, "rotated full").max <= level);
    }

    // transport.index / time_of on the 24 fps clip (test_seek) and without timestamps.
    auto pts = timestamps(dir / "clip.mp4");
    CHECK(pts.size() == 24 && frameIndex(pts, 24, .5) == 12 && frameIndex(pts, 24, .4995) == 12 && frameIndex(pts, 24, .498) == 11);
    CHECK(frameIndex(pts, 24, 5) == 23 && frameIndex(pts, 24, -1) == 0 && frameTime(pts, 24, 12) == pts[12] && frameTime(pts, 24, 99) == pts[23]);
    CHECK(frameIndex({}, 24, .5) == 12 && frameIndex({}, 25, -.1) == 0 && frameTime({}, 24, 12) == .5 && frameTime({}, 24, -3) == 0);
    auto vfr = timestamps(dir / "vfr.mp4");  // 30 fps for a second, then 10 fps
    CHECK(vfr.size() == 40 && std::fabs(vfr[31] - vfr[30] - .1) < .002 && std::fabs(vfr[1] - vfr[0] - 1 / 30.0) < .002);
    CHECK(frameIndex(vfr, 22.2, vfr[31] + .01) == 31);

    // Proxies: PIL thumbnail sizes and pixels; a box at least as large leaves the image unchanged.
    Image in = loadReference((dir / "proxy_input").string()).image;
    for (string name : {"proxy_small", "proxy_wide", "proxy_odd"}) {
        Reference ref = loadReference((dir / name).string());
        string box = ref.settings.text("box");
        int bw = std::stoi(box), bh = std::stoi(box.substr(box.find('x') + 1));
        CHECK(compare(proxy(in, bw, bh), ref.image, name.c_str()).max <= level);
    }
    CHECK(same(proxy(in, 1300, 950), in) && same(proxy(in, in.width, in.height), in));
    {  // media.Media.frames is `ffmpeg -ss S -i SRC -t LEN -vf fps=R`: trims between source frames
        // give the CLI's frames (a clip with audio repeats the first frame, -t ends at its absolute time).
        const fs::path tmp = fs::temp_directory_path() / ("lumen_trim_" + std::to_string(::getpid()));
        fs::create_directories(tmp);
        auto sh = [](const std::string& c) { CHECK(std::system(c.c_str()) == 0); };
        const std::string av = (tmp / "av.mp4").string(), mute = (tmp / "mute.mp4").string();
        sh("ffmpeg -v error -y -f lavfi -i testsrc2=size=64x36:rate=24 -f lavfi -i sine=sample_rate=48000 -t 1.5 "
           "-c:v libx264 -qp 0 -c:a aac " + av);
        sh("ffmpeg -v error -y -f lavfi -i testsrc2=size=64x36:rate=30000/1001 -t 1.5 -c:v libx264 -qp 0 " + mute);
        struct Case { std::string clip; double a, b; int rate; };
        for (const Case& c : {Case{av, .3, .7, 0}, Case{av, .34, .7, 0}, Case{av, .32, .7, 0}, Case{av, .3, 1.2, 12},
                              Case{mute, .37, 1.21, 0}, Case{mute, .3, .7, 0}, Case{mute, .25, .75, 0}}) {
            char cmd[512];
            std::snprintf(cmd, sizeof cmd, "ffmpeg -loglevel error -nostdin -ss %s -i %s -t %s -map 0:V:0 -vf fps=%s,scale=64:36 "
                          "-pix_fmt rgb24 -f rawvideo pipe:1", fmt(c.a).c_str(), c.clip.c_str(), fmt(c.b - c.a).c_str(),
                          c.rate ? std::to_string(c.rate).c_str() : (c.clip == av ? "24" : "30000/1001"));
            FILE* pipe = popen(cmd, "r");
            std::vector<uint8_t> cli;
            for (int ch; (ch = std::fgetc(pipe)) != EOF;) cli.push_back(uint8_t(ch));
            CHECK(pclose(pipe) == 0);
            VideoDecoder d(c.clip);
            d.open(c.a, c.b, c.rate ? Rational{c.rate, 1} : Rational{});
            size_t n = 0, frame = 64 * 36 * 3;
            for (Image x; d.next(x); ++n)
                for (size_t i = 0; i < frame; ++i) CHECK((n + 1) * frame <= cli.size() && uint8_t(x.data[i] * 255 + .5f) == cli[n * frame + i]);
            std::printf("  trim %.2f-%.2f: %zu frames as the CLI\n", c.a, c.b, n);
            CHECK(n * frame == cli.size());
        }
        fs::remove_all(tmp);
    }
    std::puts("PASS media");
}
