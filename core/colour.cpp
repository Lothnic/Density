#include "colour.h"
#ifndef LUMEN_LITE  // the phone build (core/lite.cmake) works in sRGB only
#include <OpenColorIO/OpenColorIO.h>
#include <OpenImageIO/imageio.h>
#include <lcms2.h>
#endif
#include <algorithm>
#include <array>
#include <memory>
#include <cmath>
#include <stdexcept>
#include "gpu.h"
#ifdef WITH_VULKAN
#include "colour_comp.h"
#endif

#ifndef LUMEN_LITE
namespace OCIO = OCIO_NAMESPACE;
#endif
using Vec = std::array<double, 3>;
using Mat = std::array<Vec, 3>;

namespace {

struct Space {
    const char* name;
    double primaries[3][2];
    double white[2];
    double gamma;  // 0 = sRGB curve, 1 = linear, else a pure power
};
const Space spaces[] = {
    {"sRGB", {{.64, .33}, {.3, .6}, {.15, .06}}, {.3127, .329}, 0},
    {"Rec.709", {{.64, .33}, {.3, .6}, {.15, .06}}, {.3127, .329}, 2.4},
    {"Display P3", {{.68, .32}, {.265, .69}, {.15, .06}}, {.3127, .329}, 0},
    {"Adobe RGB", {{.64, .33}, {.21, .71}, {.15, .06}}, {.3127, .329}, 563. / 256},
    {"Linear", {{.64, .33}, {.3, .6}, {.15, .06}}, {.3127, .329}, 1},
    {"ACEScg", {{.713, .293}, {.165, .83}, {.128, .044}}, {.32168, .33767}, 1},
};

const Space& find(const std::string& name) {
    for (const Space& s : spaces)
        if (name == s.name) return s;
    throw std::runtime_error("unknown colour space " + name);
}

Mat mul(const Mat& a, const Mat& b) {
    Mat m{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) m[i][j] += a[i][k] * b[k][j];
    return m;
}
Vec mul(const Mat& a, const Vec& v) {
    Vec r{};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) r[i] += a[i][k] * v[k];
    return r;
}
Mat inverse(const Mat& m) {
    Mat r;
    double det = 0;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            r[j][i] = m[(i + 1) % 3][(j + 1) % 3] * m[(i + 2) % 3][(j + 2) % 3] -
                      m[(i + 1) % 3][(j + 2) % 3] * m[(i + 2) % 3][(j + 1) % 3];
        det += m[0][i] * r[i][0];
    }
    for (auto& row : r)
        for (double& v : row) v /= det;
    return r;
}
Vec xyz(const double* xy) { return {xy[0] / xy[1], 1, (1 - xy[0] - xy[1]) / xy[1]}; }

// Bradford adaptation from XYZ white src to XYZ white dst.
Mat adapt(const Vec& src, const Vec& dst) {
    const Mat b{{{.8951, .2664, -.1614}, {-.7502, 1.7135, .0367}, {.0389, -.0685, 1.0296}}};
    Vec s = mul(b, src), d = mul(b, dst);
    Mat diag{};
    for (int i = 0; i < 3; ++i) diag[i][i] = d[i] / s[i];
    return mul(inverse(b), mul(diag, b));
}

// Linear RGB to XYZ, adapted to the given XYZ white (1.0 colour.to_xyz).
Mat toXyz(const Space& s, const Vec& white) {
    Mat m;
    for (int c = 0; c < 3; ++c) {
        Vec p = xyz(s.primaries[c]);
        for (int r = 0; r < 3; ++r) m[r][c] = p[r];
    }
    Vec scale = mul(inverse(m), xyz(s.white));
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m[r][c] *= scale[c];
    return mul(adapt(xyz(s.white), white), m);
}

// A space's linear RGB to the reference (the "Linear" space), the config's matrix.
Mat toLinear(const Space& s) {
    const Space& linear = find("Linear");
    return mul(inverse(toXyz(linear, xyz(linear.white))), toXyz(s, xyz(linear.white)));
}

#ifndef LUMEN_LITE
OCIO::ConstConfigRcPtr config() {
    static OCIO::ConstConfigRcPtr cfg = [] {
        OCIO::ConfigRcPtr c = OCIO::Config::CreateRaw()->createEditableCopy();
        for (const Space& s : spaces) {
            auto group = OCIO::GroupTransform::Create();
            if (s.gamma == 0) {
                auto t = OCIO::ExponentWithLinearTransform::Create();
                const double gamma[4] = {2.4, 2.4, 2.4, 1}, offset[4] = {.055, .055, .055, 0};
                t->setGamma(gamma);
                t->setOffset(offset);
                group->appendTransform(t);
            } else if (s.gamma != 1) {
                auto t = OCIO::ExponentTransform::Create();
                const double value[4] = {s.gamma, s.gamma, s.gamma, 1};
                t->setValue(value);
                group->appendTransform(t);
            }
            Mat m = toLinear(s);
            double m44[16] = {};
            for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k) m44[r * 4 + k] = m[r][k];
            m44[15] = 1;
            auto matrix = OCIO::MatrixTransform::Create();
            matrix->setMatrix(m44);
            group->appendTransform(matrix);
            auto cs = OCIO::ColorSpace::Create();
            cs->setName(s.name);
            cs->setTransform(group, OCIO::COLORSPACE_DIR_TO_REFERENCE);
            c->addColorSpace(cs);
        }
        c->setRole(OCIO::ROLE_SCENE_LINEAR, "Linear");
        return OCIO::ConstConfigRcPtr(c);
    }();
    return cfg;
}
#endif

const std::string& pick(const std::vector<std::string>& list, const Settings& s, const char* key) {
    return list.at(size_t(s.integer(key, 0)));
}

}  // namespace

const std::vector<std::string>& colourInputs() {
    static const std::vector<std::string> v = {"sRGB", "Rec.709", "Display P3", "Adobe RGB", "Linear", "ACEScg"};
    return v;
}
const std::vector<std::string>& colourOutputs() {
    static const std::vector<std::string> v(colourInputs().begin(), colourInputs().begin() + 4);
    return v;
}

Image convertColour(Image out, const std::string& src, const std::string& dst) {
    if (src != dst && !out.data.empty()) {
#ifdef LUMEN_LITE
        throw std::runtime_error("Only sRGB is supported in this build");
#else
        OCIO::PackedImageDesc desc(out.data.data(), out.width, out.height, 3);
        config()->getProcessor(src.c_str(), dst.c_str())->getDefaultCPUProcessor()->apply(desc);
#endif
    }
#pragma omp parallel for schedule(guided)
    for (float& v : out.data) v = std::min(std::max(v, 0.f), 1.f);
    return out;
}

// colour.comp writes out config()'s chain for src -> sRGB: source curve, the two matrices folded into one,
// OCIO's sRGB moncurve (gamma 2.4, offset .055, C1 linear segment), clip, 8-bit rounding.
bool InputSpaceStage::gpu(GpuFrame& g, const Settings& s, const FrameInfo&) const {
    const std::string& src = pick(colourInputs(), s, "Input space");
    if (src == "sRGB") return true;
    const Space& in = find(src);
    struct {
        int w, h, curve;
        float gamma, brk, slope, m[9];
    } push{g.width(), g.height(), in.gamma == 0 ? 0 : in.gamma == 1 ? 1 : 2, float(in.gamma)};
    const double brk = .055 / (2.4 - 1);  // OCIO GammaOpUtils: break where the power's tangent meets 0
    push.brk = float(brk), push.slope = float(std::pow((brk + .055) / 1.055, 2.4) / brk);
    const Mat m = mul(inverse(toLinear(find("sRGB"))), toLinear(in));
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) push.m[r * 3 + k] = float(m[r][k]);
#ifdef WITH_VULKAN
    g.pass(colour_comp, sizeof colour_comp, push, uint32_t(g.width() + 15) / 16, uint32_t(g.height() + 15) / 16);
#endif
    return true;
}

Image InputSpaceStage::apply(Image in, const Settings& s, const FrameInfo&) const {
    const std::string& src = pick(colourInputs(), s, "Input space");
    if (src == "sRGB") return in;
    // colour.to_working grades an 8-bit image ((x*255+.5).astype('uint8')); later stages (HSL on
    // near-neutrals, curves) amplify the half level, so the grade sees the same levels as 1.0.
    Image out = convertColour(std::move(in), src, "sRGB");
#pragma omp parallel for schedule(guided)
    for (float& v : out.data) v = std::floor(v * 255 + .5f) / 255;
    return out;
}

Image toOutput(const Image& in, const Settings& s) {
    const std::string& dst = pick(colourOutputs(), s, "Output space");
    return dst == "sRGB" ? in : convertColour(in, "sRGB", dst);
}

#ifndef LUMEN_LITE
std::vector<uint8_t> iccProfile(const std::string& space) {
    const Space& s = find(space);
    if (s.gamma == 1) throw std::runtime_error("no ICC profile for " + space);
    cmsHPROFILE profile;
    if (space == "sRGB") {
        profile = cmsCreate_sRGBProfile();  // as 1.0, which takes LittleCMS's own via Pillow
    } else {
        const cmsFloat64Number srgb[5] = {2.4, 1 / 1.055, .055 / 1.055, 1 / 12.92, .04045};
        cmsToneCurve* curve = s.gamma == 0 ? cmsBuildParametricToneCurve(nullptr, 4, srgb) : cmsBuildGamma(nullptr, s.gamma);
        cmsToneCurve* curves[3] = {curve, curve, curve};
        cmsCIExyY white{s.white[0], s.white[1], 1};
        cmsCIExyYTRIPLE prim{{s.primaries[0][0], s.primaries[0][1], 1},
                             {s.primaries[1][0], s.primaries[1][1], 1},
                             {s.primaries[2][0], s.primaries[2][1], 1}};
        profile = cmsCreateRGBProfile(&white, &prim, curves);
        cmsFreeToneCurve(curve);
        cmsMLU* desc = cmsMLUalloc(nullptr, 1);
        cmsMLU* copyright = cmsMLUalloc(nullptr, 1);
        cmsMLUsetASCII(desc, "en", "US", space.c_str());
        cmsMLUsetASCII(copyright, "en", "US", "No copyright, use freely");
        cmsWriteTag(profile, cmsSigProfileDescriptionTag, desc);
        cmsWriteTag(profile, cmsSigCopyrightTag, copyright);
        cmsMLUfree(desc);
        cmsMLUfree(copyright);
    }
    if (!profile) throw std::runtime_error("LittleCMS could not build " + space);
    cmsUInt32Number size = 0;
    cmsSaveProfileToMem(profile, nullptr, &size);
    std::vector<uint8_t> bytes(size);
    bool ok = cmsSaveProfileToMem(profile, bytes.data(), &size);
    cmsCloseProfile(profile);
    if (!ok) throw std::runtime_error("LittleCMS could not save " + space);
    // LittleCMS stamps the creation time into the header (bytes 24-35); a fixed date keeps the profile,
    // and so every export, byte-identical between calls.
    const uint8_t date[12] = {0x07, 0xea, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0};  // 2026-01-01 00:00:00
    std::copy(date, date + 12, bytes.begin() + 24);
    return bytes;
}

void saveStill(const std::string& path, const Image& graded, const Settings& s) {
    const std::string& space = pick(colourOutputs(), s, "Output space");
    Image px = toOutput(graded, s);
    std::vector<uint8_t> icc = iccProfile(space);
    auto out = OIIO::ImageOutput::create(path);
    if (!out) throw std::runtime_error("no writer for " + path);
    // ponytail: 8-bit like 1.0 Pillow saves; deeper formats are the export stage's call.
    OIIO::ImageSpec spec(px.width, px.height, 3, OIIO::TypeDesc::UINT8);
    spec.attribute("ICCProfile", OIIO::TypeDesc(OIIO::TypeDesc::UINT8, int(icc.size())), icc.data());
    if (!out->open(path, spec) || !out->write_image(OIIO::TypeDesc::FLOAT, px.data.data()) || !out->close())
        throw std::runtime_error("could not write " + path + ": " + out->geterror());
}
#endif

std::string videoFilter(const Settings& s) {
    // ffmpeg -color_primaries/-color_trc names. ffmpeg has no Adobe RGB primaries tag.
    static const char* tags[4][2] = {{"bt709", "iec61966-2-1"}, {"bt709", "bt709"}, {"smpte432", "iec61966-2-1"}, {nullptr, "bt470m"}};
    const auto& tag = tags[&pick(colourOutputs(), s, "Output space") - colourOutputs().data()];
    std::string prim = tag[0] ? std::string("color_primaries=") + tag[0] + ":" : "";
    return ",scale=out_color_matrix=bt601:out_range=tv,setparams=" + prim + "color_trc=" + tag[1] +
           ":colorspace=smpte170m:range=tv";
}

std::string describeColour(const Settings& s) {
    return pick(colourInputs(), s, "Input space") + "  \u2192  " + pick(colourOutputs(), s, "Output space");
}
