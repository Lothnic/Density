// 1.0 test_batch.py against lumen-cli: photos and a trimmed clip with audio, grade validation,
// overrides, progress and output protection. Renders compare with 1.0 batch.py's outputs for the
// same photo (tests/ref/cli, tools/ref_cli.py). Needs ffmpeg/ffprobe on PATH, as 1.0's test.
#include <sys/wait.h>
#include <unistd.h>
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <vector>
#include "check.h"

namespace fs = std::filesystem;
using std::string;

static fs::path root;

static string quote(const string& s) {
    string out = "'";
    for (char c : s) out += c == '\'' ? string("'\\''") : string(1, c);
    return out + "'";
}

static string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

struct Run {
    std::vector<string> paths;
    string log;
};

// batch.main(args) with stdout lines and stderr; checks the exit status.
static Run invoke(const std::vector<string>& args, int status = 0) {
    string command = quote(LUMEN_CLI);
    for (const auto& a : args) command += " " + quote(a);
    command += " >" + quote((root / "stdout").string()) + " 2>" + quote((root / "stderr").string());
    const int raw = std::system(command.c_str());
    Run r{{}, slurp(root / "stderr")};
    std::istringstream out(slurp(root / "stdout"));
    for (string line; std::getline(out, line);) r.paths.push_back(line);
    if (WEXITSTATUS(raw) != status) std::fprintf(stderr, "status %d, expected %d: %s\n%s", WEXITSTATUS(raw), status, command.c_str(), r.log.c_str());
    CHECK(WEXITSTATUS(raw) == status);
    return r;
}

static std::vector<unsigned char> pixels(const fs::path& p) {
    auto in = OIIO::ImageInput::open(p.string());
    CHECK(in);
    const auto& spec = in->spec();
    std::vector<unsigned char> px(size_t(spec.width) * spec.height * spec.nchannels);
    CHECK(in->read_image(0, 0, 0, spec.nchannels, OIIO::TypeDesc::UINT8, px.data()));
    return px;
}

// 1.0 compares bytes with engine.render; 2.0's graph matches it to 3.2e-5, which can flip an
// 8-bit rounding, so allow one level.
static void same(const fs::path& a, const fs::path& b) {
    const auto x = pixels(a), y = pixels(b);
    CHECK(x.size() == y.size());
    int worst = 0;
    for (size_t i = 0; i < x.size(); ++i) worst = std::max(worst, std::abs(int(x[i]) - int(y[i])));
    std::printf("  %-24s max %d levels\n", a.filename().c_str(), worst);
    CHECK(worst <= 1);
}

static bool samePath(const fs::path& a, const fs::path& b) { return fs::equivalent(a, b); }

int main() {
    const fs::path ref = fs::absolute("tests/ref/cli");
    root = fs::temp_directory_path() / ("lumen-batch-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);

    const auto presets = invoke({"--list-presets"}).paths;
    CHECK(std::find(presets.begin(), presets.end(), "Kodak Gold 200") != presets.end());

    const fs::path photo = root / "test image.png", clip = root / "test clip.mp4";
    fs::copy_file(ref / "input.png", photo);
    CHECK(std::system(("ffmpeg -v error -f lavfi -i testsrc2=size=160x96:rate=12 -f lavfi -i sine=frequency=330 -t 1 "
                       "-c:v libx264 -c:a aac " + quote(clip.string())).c_str()) == 0);
    const fs::path out = root / "rendered", png = out / "test image_lumen.png", mp4 = out / "test clip_lumen.mp4";
    auto [paths, log] = invoke({"-o", out, "--preset", "Kodak Gold 200", "--physical", "--seed", "59", "--grain", "37",
                                "--start", ".25", "--end", ".75", photo, clip});
    CHECK(paths.size() == 2 && samePath(paths[0], png) && samePath(paths[1], mp4));
    size_t done = 0;
    for (size_t at = log.find("100%"); at != string::npos; at = log.find("100%", at + 1)) ++done;
    CHECK(done == 2);
    same(png, ref / "gold.png");
    const fs::path probe = root / "probe";
    CHECK(std::system(("ffprobe -v error -show_entries stream=codec_name,nb_frames -of csv=p=0 " + quote(mp4.string()) +
                       " >" + quote(probe.string())).c_str()) == 0);
    const string streams = slurp(probe);
    std::printf("  streams: %s", streams.c_str());
    CHECK(streams.starts_with("h264,6\naac"));

    // Output protection: an existing output is never replaced.
    const string saved = slurp(png);
    invoke({"-o", out, photo}, 1);
    CHECK(saved == slurp(png));
    const fs::path other = root / "other.png";
    fs::copy_file(ref / "input.png", other);
    auto [jpgs, log2] = invoke({"-o", out, "--format", "jpg", root / "missing.jpg", other}, 1);
    CHECK(jpgs.size() == 1 && samePath(jpgs[0], out / "other_lumen.jpg") && log2.find("1 rendered, 1 failed") != string::npos);
    CHECK(slurp(jpgs[0]).starts_with("\xff\xd8\xff"));  // JPEG

    // A 1.0 project: only its grade is read (missing media, out-of-range trim ignored).
    const fs::path project = root / "grade.lumen";
    const string grade = R"("Stock": 1, "Size": 4, "Chroma": 0, "Halation": 18, "Bloom": 10, "Physical": 1, "Seed": 59, "Grain": 37)";
    std::ofstream(project) << R"({"version": 4, "settings": {)" << grade << R"(}, "media": "missing", "range": [99, 100]})";
    paths = invoke({"-o", root / "project", "--project", project, "--classic", "--seed", "0", "--grain", "0", photo}).paths;
    CHECK(paths.size() == 1);
    same(paths[0], ref / "project.png");

    for (const char* bad : {R"({"Grain": 101})", R"({"Physical": true})", R"({"Seed": -1})", R"({"Unknown": 1})", "[]"}) {
        std::ofstream(project) << R"({"version": 4, "settings": )" << bad << "}";
        invoke({"-o", root / "invalid", "--project", project, photo}, 2);
    }
    for (const auto& [flag, value] : std::vector<std::pair<string, string>>{
             {"--seed", "10000"}, {"--grain", "-1"}, {"--preset", "Missing"}, {"--start", "nan"}})
        invoke({"-o", root / "invalid", flag, value, photo}, 2);
    CHECK(!fs::exists(root / "invalid"));

    // render IN OUT Key=Value reads stills as batch does (media rules): EXIF orientation applied, an
    // RGBA PNG taken as its RGB (convert('RGB')), not OpenImageIO's premultiplied colour.
    {
        auto write = [](const fs::path& p, int channels, int orientation) {
            OIIO::ImageSpec spec(64, 32, channels, OIIO::TypeDesc::UINT8);
            if (orientation) spec.attribute("Orientation", orientation);
            std::vector<unsigned char> px(size_t(64) * 32 * channels);
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 64; ++x)
                    for (int c = 0; c < channels; ++c)
                        px[(size_t(y) * 64 + x) * channels + c] = c == 3 ? (unsigned char)(x * 4) : (unsigned char)(40 + 60 * c + y);
            auto o = OIIO::ImageOutput::create(p.string());
            CHECK(o && o->open(p.string(), spec) && o->write_image(OIIO::TypeDesc::UINT8, px.data()) && o->close());
        };
        const fs::path exif = root / "exif6.jpg", rgba = root / "rgba.png", rendered = root / "render.png";
        write(exif, 3, 6);
        write(rgba, 4, 0);
        invoke({"render", exif, rendered, "Contrast=20"});
        auto in = OIIO::ImageInput::open(rendered.string());
        CHECK(in && in->spec().width == 32 && in->spec().height == 64);
        in.reset();
        fs::remove(rendered);
        std::ofstream(project) << R"({"version": 4, "settings": {"Contrast": 20}})";
        invoke({"render", rgba, rendered, "Contrast=20"});
        same(rendered, invoke({"-o", root / "rgba", "--project", project, rgba}).paths.at(0));
    }

    CHECK(invoke({"-o", root / "badtrim", "--end", "2", clip}, 1).log.find("Trim exceeds") != string::npos);
    const fs::path dangling = out / "other_lumen.png";
    fs::create_symlink(root / "outside.png", dangling);
    invoke({"-o", out, other}, 1);
    CHECK(!fs::exists(root / "outside.png"));

    // grain_meter: 1.0 grain_meter.compare (tools/ref_grain_meter.py), 8-bit RGB with --crop and 16-bit grey PNG vs .npy.
    {
        const nlohmann::ordered_json want = nlohmann::ordered_json::parse(slurp(ref / "meter.json"));
        std::function<void(const nlohmann::ordered_json&, const nlohmann::ordered_json&)> near = [&](const nlohmann::ordered_json& a,
                                                                                                const nlohmann::ordered_json& b) {
            CHECK(a.type() == b.type() || (a.is_number() && b.is_number()));
            if (a.is_object()) {
                CHECK(a.size() == b.size());
                auto i = a.begin();
                for (auto j = b.begin(); j != b.end(); ++i, ++j) {
                    CHECK(i.key() == j.key());
                    near(*i, *j);
                }
            } else if (a.is_array()) {
                CHECK(a.size() == b.size());
                for (size_t i = 0; i < a.size(); ++i) near(a[i], b[i]);
            } else if (a.is_number()) {
                CHECK(std::abs(a.get<double>() - b.get<double>()) <= 1e-5 * std::max(1., std::abs(a.get<double>())));
            } else {
                CHECK(a == b);
            }
        };
        auto meter = [&](const std::vector<string>& args) {
            std::string text;
            for (const auto& line : invoke(args).paths) text += line + "\n";
            return nlohmann::ordered_json::parse(text);
        };
        near(meter({"grain_meter", (ref / "meter_a.png").string(), (ref / "meter_b.png").string(), "--crop", "4", "8", "64", "64", "--json"}),
             want["rgb"]);
        near(meter({"grain_meter", (ref / "meter_g.png").string(), (ref / "meter_g.npy").string(), "--json"}),
             want["grey"]);
        // A Python 2 header (72L, 80L) reads like numpy's; a shape that is no tuple is an error, not an endless loop.
        auto npy = [&](const string& shape, const string& name) {
            string s = slurp(ref / "meter_g.npy");
            s.replace(s.find("(72, 80)"), 8, shape);
            s.erase(s.find('\n') - (shape.size() - 8), shape.size() - 8);  // drop padding: same header length
            std::ofstream(root / name, std::ios::binary) << s;
            return (root / name).string();
        };
        near(meter({"grain_meter", (ref / "meter_g.png").string(), npy("(72L, 80L)", "py2.npy"), "--json"}), want["grey"]);
        CHECK(invoke({"grain_meter", npy("[72, 80]", "list.npy"), npy("[72, 80]", "list.npy")}, 2).log.find("Expected HxW") != string::npos);
        CHECK(invoke({"grain_meter", (ref / "meter_a.png").string(), (ref / "meter_b.png").string(), "--crop", "40", "40", "64", "64"}, 2)
                  .log.find("Crop lies outside the source") != string::npos);
        // benchmark.sh: timing lines per backend; --require-gpu with the CPU alone is a usage error.
        const Run bench = invoke({"benchmark", "--width", "64", "--height", "48", "--runs", "1", "--backend", "cpu"});
        CHECK(bench.paths.size() == 5 && bench.paths[4] == "  Frame 0 repeated exactly");
        invoke({"benchmark", "--require-gpu", "--backend", "cpu"}, 2);
    }
    fs::remove_all(root);
    std::puts("PASS batch photos, trimmed clip with audio, grade validation, overrides, progress and output protection");
}
