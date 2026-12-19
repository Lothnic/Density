// colour.py port against 1.0 references (tools/ref_colour.py): input/output transforms through
// OpenColorIO, LittleCMS profiles against 1.0's hand-written ones, ICC embedding, video tags.
#include <lcms2.h>
#include <OpenImageIO/imageio.h>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include "check.h"
#include "colour.h"
#include "graph.h"

static const std::string dir = "tests/ref/colour/";

static std::string safe(std::string s) {
    std::string out;
    for (char c : s)
        if (c != '.') out += c == ' ' ? '_' : c;
    return out;
}

static std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    CHECK(f);
    return {std::istreambuf_iterator<char>(f), {}};
}

// C++ keeps float; 1.0 rounds to 8 bits. Check both the float error and the 8-bit levels.
static void checkSet(const Image& out, const Reference& ref, const std::string& name) {
    Error e = compare(out, ref.image, name.c_str());
    CHECK(e.max <= 1 / 255.0);
    int off = 0, worst = 0;
    for (size_t i = 0; i < out.data.size(); ++i) {
        int d = std::abs(int(out.data[i] * 255 + .5f) - int(std::lround(ref.image.data[i] * 255)));
        off += d != 0;
        worst = std::max(worst, d);
    }
    std::printf("  %-24s 8-bit: %d of %zu values off, worst %d level\n", "", off, out.data.size(), worst);
    CHECK(worst <= 1 && off * 1000 < int(out.data.size()));
}

static cmsCIEXYZ tag(cmsHPROFILE p, cmsTagSignature sig) {
    auto* v = static_cast<cmsCIEXYZ*>(cmsReadTag(p, sig));
    CHECK(v);
    return *v;
}

int main() {
    const Image input = loadReference(dir + "input").image;

    std::puts("Input transforms vs 1.0 colour.to_working");
    InputSpaceStage stage;
    Settings defaults;
    CHECK(stage.apply(input, defaults, {}).data == input.data);
    for (size_t i = 1; i < colourInputs().size(); ++i) {
        Reference ref = loadReference(dir + "in_" + safe(colourInputs()[i]));
        CHECK(ref.stage == "colour.to_working" && ref.settings.integer("Input space") == int(i));
        checkSet(stage.apply(input, ref.settings, {}), ref, colourInputs()[i]);
    }

    std::puts("Output transforms vs 1.0 colour.to_output");
    CHECK(toOutput(input, defaults).data == input.data);
    for (size_t i = 1; i < colourOutputs().size(); ++i) {
        Reference ref = loadReference(dir + "out_" + safe(colourOutputs()[i]));
        CHECK(ref.stage == "colour.to_output" && ref.settings.integer("Output space") == int(i));
        checkSet(toOutput(input, ref.settings), ref, colourOutputs()[i]);
    }

    // Linear input reads code 0.5 as 0.5 linear -> sRGB 0.7354; every space round trips.
    Image grey(1, 1);
    grey.data = {.5f, .5f, .5f};
    CHECK(std::fabs(convertColour(grey, "Linear", "sRGB").data[0] - .7354) < 1e-3);
    grey.data = {.4f, .4f, .4f};
    for (const std::string& n : colourInputs())
        for (float v : convertColour(convertColour(grey, "sRGB", n), n, "sRGB").data) CHECK(std::fabs(v - .4f) < 1e-4);

    // The graph runs the input transform (test_core checks the order).
    Graph graph;
    bool working = false;
    for (const auto& stage : graph.stages()) working |= stage->name() == "colour.to_working";
    CHECK(working);

    std::puts("ICC profiles vs 1.0 colour.icc (relative colorimetric RGB -> XYZ, 17^3 grid)");
    for (const std::string& n : colourOutputs()) {
        std::vector<uint8_t> mine = iccProfile(n), theirs = readFile(dir + safe(n) + ".icc");
        cmsHPROFILE a = cmsOpenProfileFromMem(mine.data(), cmsUInt32Number(mine.size()));
        cmsHPROFILE b = cmsOpenProfileFromMem(theirs.data(), cmsUInt32Number(theirs.size()));
        CHECK(a && b);
        char desc[64] = {}, theirDesc[64] = {};
        cmsGetProfileInfoASCII(a, cmsInfoDescription, "en", "US", desc, sizeof desc);
        cmsGetProfileInfoASCII(b, cmsInfoDescription, "en", "US", theirDesc, sizeof theirDesc);
        CHECK(std::string(desc) == theirDesc && cmsGetDeviceClass(a) == cmsSigDisplayClass && cmsGetColorSpace(a) == cmsSigRgbData);
        double colorant = 0;
        for (cmsTagSignature sig : {cmsSigRedColorantTag, cmsSigGreenColorantTag, cmsSigBlueColorantTag, cmsSigMediaWhitePointTag}) {
            cmsCIEXYZ p = tag(a, sig), q = tag(b, sig);
            colorant = std::max({colorant, std::fabs(p.X - q.X), std::fabs(p.Y - q.Y), std::fabs(p.Z - q.Z)});
        }
        cmsHPROFILE xyz = cmsCreateXYZProfile();
        cmsHTRANSFORM ta = cmsCreateTransform(a, TYPE_RGB_DBL, xyz, TYPE_XYZ_DBL, INTENT_RELATIVE_COLORIMETRIC, cmsFLAGS_NOOPTIMIZE);
        cmsHTRANSFORM tb = cmsCreateTransform(b, TYPE_RGB_DBL, xyz, TYPE_XYZ_DBL, INTENT_RELATIVE_COLORIMETRIC, cmsFLAGS_NOOPTIMIZE);
        CHECK(ta && tb);
        double worst = 0;
        for (int i = 0; i < 17 * 17 * 17; ++i) {
            double rgb[3] = {i % 17 / 16.0, i / 17 % 17 / 16.0, i / 289 / 16.0}, p[3], q[3];
            cmsDoTransform(ta, rgb, p, 1);
            cmsDoTransform(tb, rgb, q, 1);
            for (int c = 0; c < 3; ++c) worst = std::max(worst, std::fabs(p[c] - q[c]));
        }
        std::printf("  %-24s colorants max %.3g  XYZ max %.3g  (%zu vs %zu bytes)\n", n.c_str(), colorant, worst, mine.size(), theirs.size());
        CHECK(colorant <= 2e-4 && worst <= 1e-3);
        cmsDeleteTransform(ta);
        cmsDeleteTransform(tb);
        cmsCloseProfile(xyz);
        cmsCloseProfile(a);
        cmsCloseProfile(b);
    }

    std::puts("Embedded ICC in stills");
    for (const char* ext : {".png", ".jpg", ".tif"}) {
        Settings p3({{"Output space", 2}}, {});
        std::string path = (std::filesystem::temp_directory_path() / (std::string("lumen_colour_test") + ext)).string();
        saveStill(path, input, p3);
        auto in = OIIO::ImageInput::open(path);
        CHECK(in);
        const OIIO::ParamValue* icc = in->spec().find_attribute("ICCProfile");
        std::vector<uint8_t> want = iccProfile("Display P3");
        CHECK(icc && size_t(icc->type().size()) == want.size());
        CHECK(std::equal(want.begin(), want.end(), static_cast<const uint8_t*>(icc->data())));
        if (std::string(ext) != ".jpg") {  // lossless: pixels are the 8-bit output transform
            std::vector<uint8_t> px(size_t(input.width) * input.height * 3);
            CHECK(in->read_image(0, 0, 0, 3, OIIO::TypeDesc::UINT8, px.data()));
            Image out = toOutput(input, p3);
            for (size_t i = 0; i < px.size(); ++i) CHECK(std::abs(int(px[i]) - int(out.data[i] * 255 + .5f)) <= 0);
        }
        in->close();
        std::filesystem::remove(path);
    }

    std::puts("Video tags and labels vs 1.0");
    std::ifstream f(dir + "strings.json");
    std::stringstream text;
    text << f.rdbuf();
    Json strings = Json::parse(text.str());
    for (int o = 0; o < 4; ++o) {
        Settings s({{"Output space", o}}, {});
        CHECK(strings.get("video" + std::to_string(o))->text == videoFilter(s));
        for (int i = 0; i < 6; ++i) {
            Settings t({{"Input space", i}, {"Output space", o}}, {});
            CHECK(strings.get("describe" + std::to_string(i) + std::to_string(o))->text == describeColour(t));
        }
    }
    std::puts("PASS colour");
}
