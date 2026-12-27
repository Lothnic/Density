#include "photo.h"

#include <OpenImageIO/imageio.h>
#include <lcms2.h>
#include <libraw/libraw.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <vector>

#include <jpeglib.h>
#include <jerror.h>
#ifdef _WIN32
#undef near  // from <windows.h>, which LibRaw brings along
#endif

namespace fs = std::filesystem;

namespace latent {
namespace {

const char* const notAPicture = "This file isn't a picture Density can open.";
const char* const damaged = "This picture is damaged or incomplete.";
[[noreturn]] void fail(const std::string& sentence) { throw std::runtime_error(sentence); }

constexpr int64_t maxSide = 65500;  // the longest side libjpeg can print
constexpr int64_t maxPixels = 178956970;  // as checkStillSize in api/media.h
void checkSize(int64_t w, int64_t h) {
    if (w <= 0 || h <= 0) fail(damaged);
    if (std::max(w, h) > maxSide) fail("This picture is too long for Density. The limit is " + std::to_string(maxSide) + " pixels along a side.");
    if (w > maxPixels || h > maxPixels || w * h > maxPixels)
        fail("This picture is too large for Density: " + std::to_string(w) + " x " + std::to_string(h) +
             " pixels. The limit is " + std::to_string(maxPixels / 1000000) + " megapixels.");
}

const char* const rawExtensions[] = {".dng", ".cr2", ".cr3", ".crw", ".nef", ".nrw", ".arw", ".srf", ".sr2", ".raf", ".orf",
                                     ".rw2", ".pef", ".srw", ".rwl", ".3fr", ".fff", ".iiq", ".erf", ".mrw", ".x3f"};
const char* const stillExtensions[] = {".jpg", ".jpeg", ".jpe", ".jfif", ".png", ".tif", ".tiff", ".webp", ".heic", ".heif",
                                       ".hif", ".avif", ".bmp", ".jp2", ".exr", ".hdr"};
// OpenImageIO's names of the readers behind stillExtensions. Its others (movies, volumes, test patterns) stay shut.
const char* const stillFormats[] = {"jpeg", "png", "tiff", "webp", "heif", "bmp", "jpeg2000", "openexr", "hdr"};

template <size_t N>
bool among(const char* const (&list)[N], const std::string& s) {
    return std::any_of(list, list + N, [&](const char* e) { return s == e; });
}
std::string utf8(const fs::path& p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}
std::string extension(const fs::path& p) {
    std::string e = utf8(p.extension());
    for (char& c : e)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return e;
}

// ---- Size and orientation -------------------------------------------------------------------------------------

// Collects linear rows from top to bottom, averaging them down to outW x outH on the way. Memory grows with the rows
// that really arrive, so a small file that claims to be huge stays small.
class Frame {
public:
    Frame(int w, int h, int side) : w_(w), h_(h) {
        const int longest = std::max(w, h);
        const double k = side > 0 && side < longest ? double(side) / longest : 1;
        image.width = std::max(1, int(std::lround(w * k))), image.height = std::max(1, int(std::lround(h * k)));
        shrink_ = k < 1;
        image.data.reserve(size_t(image.width) * image.height * 3);
        if (shrink_) x_ = spans(w, image.width), y_ = spans(h, image.height);
    }

    // `convert(row, rgb)` writes row `row` of these `n` new ones; it is called from several threads.
    template <class F>
    void add(int n, F convert) {
        const size_t out = size_t(image.width) * 3;
        if (!shrink_) {
            image.data.resize(image.data.size() + n * out);
#pragma omp parallel for schedule(static)
            for (int j = 0; j < n; ++j) convert(j, &image.data[(done_ + j) * out]);
            done_ += n;
            return;
        }
        narrow_.assign(n * out, 0);
#pragma omp parallel
        {
            std::vector<float> row(size_t(w_) * 3);
#pragma omp for schedule(static)
            for (int j = 0; j < n; ++j) {
                convert(j, row.data());
                float* o = &narrow_[j * out];
                for (int i = 0; i < w_; ++i) spread(x_[i], &row[size_t(i) * 3], o, 3, out);
            }
        }
        for (int j = 0; j < n; ++j, ++done_) {
            const Span& s = y_[done_];
            const size_t need = std::min(size_t(s.first) + 2, size_t(image.height)) * out;
            if (image.data.size() < need) image.data.resize(need);
            spread(s, &narrow_[j * out], image.data.data(), out, out * image.height);
        }
    }
    int rows() const { return done_; }

    Image image;

private:
    struct Span { int first; float a, b; };  // a source pixel's share in output pixels first and first + 1
    static std::vector<Span> spans(int in, int out) {
        std::vector<Span> v(in);
        const double k = double(out) / in;  // width of a source pixel in output pixels, below 1
        for (int i = 0; i < in; ++i) {
            const double from = i * k, to = (i + 1) * k;
            const int first = std::min(int(from), out - 1);
            const double b = first + 1 < out ? std::max(0., to - (first + 1)) : 0;
            v[i] = {first, float(k - b), float(b)};
        }
        return v;
    }
    static void spread(const Span& s, const float* from, float* to, size_t step, size_t end) {
        float* o = to + s.first * step;
        for (size_t c = 0; c < step; ++c) o[c] += from[c] * s.a;
        if (s.b > 0 && (s.first + 1) * step < end)
            for (size_t c = 0; c < step; ++c) o[step + c] += from[c] * s.b;
    }

    int w_, h_, done_ = 0;
    bool shrink_ = false;
    std::vector<Span> x_, y_;
    std::vector<float> narrow_;
};

// EXIF orientation 1..8 undone.
Image upright(Image in, int orientation) {
    if (orientation <= 1 || orientation > 8) return in;
    const bool turn = orientation >= 5;
    const bool flipX = orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;  // of the source
    const bool flipY = orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;
    const int w = in.width, h = in.height;
    Image out(turn ? h : w, turn ? w : h);
#pragma omp parallel for schedule(static)
    for (int r = 0; r < out.height; ++r)
        for (int c = 0; c < out.width; ++c) {
            int x = turn ? r : c, y = turn ? c : r;
            if (flipX) x = w - 1 - x;
            if (flipY) y = h - 1 - y;
            std::memcpy(&out.data[(size_t(r) * out.width + c) * 3], &in.data[(size_t(y) * w + x) * 3], 3 * sizeof(float));
        }
    return out;
}

// ---- Colour ---------------------------------------------------------------------------------------------------

using Mat = std::array<std::array<double, 3>, 3>;  // [row][column], times a column of RGB or XYZ

Mat inverse(const Mat& m) {
    Mat r;
    double det = 0;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            r[j][i] = m[(i + 1) % 3][(j + 1) % 3] * m[(i + 2) % 3][(j + 2) % 3] -
                      m[(i + 1) % 3][(j + 2) % 3] * m[(i + 2) % 3][(j + 1) % 3];
        det += m[0][i] * r[i][0];
    }
    if (std::abs(det) < 1e-9) fail(damaged);
    for (auto& row : r)
        for (double& v : row) v /= det;
    return r;
}

struct Close {
    void operator()(void* p) const { cmsCloseProfile(p); }
};
using Profile = std::unique_ptr<void, Close>;

Profile rgbProfile(const double (&xy)[3][2], double gamma) {
    cmsToneCurve* curve = cmsBuildGamma(nullptr, gamma);
    cmsToneCurve* curves[3] = {curve, curve, curve};
    const cmsCIExyY white{.3127, .3290, 1};
    const cmsCIExyYTRIPLE primaries{{xy[0][0], xy[0][1], 1}, {xy[1][0], xy[1][1], 1}, {xy[2][0], xy[2][1], 1}};
    Profile p(cmsCreateRGBProfile(&white, &primaries, curves));
    cmsFreeToneCurve(curve);
    return p;
}
Profile linearSrgb() { return rgbProfile({{.64, .33}, {.30, .60}, {.15, .06}}, 1); }
Profile adobeRgb() { return rgbProfile({{.64, .33}, {.21, .71}, {.15, .06}}, 563. / 256); }

bool colorants(cmsHPROFILE p, Mat& m) {
    const cmsTagSignature tags[3] = {cmsSigRedColorantTag, cmsSigGreenColorantTag, cmsSigBlueColorantTag};
    for (int c = 0; c < 3; ++c) {
        const auto* v = static_cast<const cmsCIEXYZ*>(cmsReadTag(p, tags[c]));
        if (!v) return false;
        m[0][c] = v->X, m[1][c] = v->Y, m[2][c] = v->Z;
    }
    return true;
}

float srgbToLinear(float v) { return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); }
float linearToSrgb(float v) { return v <= .0031308f ? v * 12.92f : 1.055f * std::pow(std::min(v, 1.f), 1 / 2.4f) - .055f; }

// What the numbers in a file mean: a curve per channel and a matrix to linear sRGB, or for the rare profile made of
// tables, LittleCMS itself; then the light that a camera made it from.
class Colour {
public:
    // `levels`: 256 or 65536 table entries. A profile that does not fit the pixels is ignored, as if absent. `linear`:
    // the numbers are light, unless a profile says otherwise. `finished`: the picture is left as it looks on a screen.
    Colour(cmsHPROFILE p, int levels, bool linear, bool finished = false) : levels_(levels), linear_(linear && !p), finished_(finished) {
        for (auto& t : curve_) t.resize(levels);
        const cmsColorSpaceSignature space = p ? cmsGetColorSpace(p) : cmsColorSpaceSignature(0);
        const cmsToneCurve* tone[3] = {};
        Mat from;
        if (space == cmsSigRgbData && !cmsIsTag(p, cmsSigAToB0Tag) && colorants(p, from)) {
            const cmsTagSignature tags[3] = {cmsSigRedTRCTag, cmsSigGreenTRCTag, cmsSigBlueTRCTag};
            for (int c = 0; c < 3; ++c) tone[c] = static_cast<const cmsToneCurve*>(cmsReadTag(p, tags[c]));
            Mat srgb;
            const Profile target = linearSrgb();
            if (tone[0] && tone[1] && tone[2] && target && colorants(target.get(), srgb)) {
                const Mat back = inverse(srgb);
                matrix_ = true;
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        for (int k = 0; k < 3; ++k) m_[i][j] += float(back[i][k] * from[k][j]);
            }
        } else if (space == cmsSigGrayData) {
            tone[0] = tone[1] = tone[2] = static_cast<const cmsToneCurve*>(cmsReadTag(p, cmsSigGrayTRCTag));
        }
        if (space == cmsSigRgbData && !matrix_) {
            const Profile target = linearSrgb();
            tables_.reset(cmsCreateTransform(p, TYPE_RGB_FLT, target.get(), TYPE_RGB_FLT, INTENT_RELATIVE_COLORIMETRIC,
                                             cmsFLAGS_NOCACHE));
        }
        linear_ = linear_ || (tone[0] && cmsIsToneCurveLinear(tone[0]) && cmsIsToneCurveLinear(tone[1]) && cmsIsToneCurveLinear(tone[2]));
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < levels; ++i) {
                const float v = float(i) / float(levels - 1);
                curve_[c][i] = tables_ || linear_ ? v : tone[c] ? cmsEvalToneCurveFloat(tone[c], v) : srgbToLinear(v);
            }
    }

    float white() const { return linear_ ? 1 : cameraWhite; }
    float paper() const { return finished_ ? 1 : cameraWhite; }  // under what is transparent
    float level(int c, uint8_t v) const { return curve_[c][v]; }
    float level(int c, uint16_t v) const { return curve_[c][v]; }
    float level(int c, float v) const {
        if (!(v > 0)) return 0;  // NaN too
        if (linear_ || v >= 1) return std::min(v, 65504.f);
        const float at = v * float(levels_ - 1);
        const int i = std::min(int(at), levels_ - 2);
        return curve_[c][i] + (curve_[c][i + 1] - curve_[c][i]) * (at - float(i));
    }
    void primaries(float* rgb, int n) const {
        if (tables_) cmsDoTransform(tables_.get(), rgb, rgb, cmsUInt32Number(n));
        for (int i = 0; i < n; ++i, rgb += 3) {
            if (matrix_) {
                const float r = rgb[0], g = rgb[1], b = rgb[2];
                for (int c = 0; c < 3; ++c) rgb[c] = m_[c][0] * r + m_[c][1] * g + m_[c][2] * b;
            }
            for (int c = 0; c < 3; ++c) rgb[c] = std::max(rgb[c], 0.f);
            if (linear_ || finished_) continue;
            const Vec3 light = sceneLight({rgb[0], rgb[1], rgb[2]});
            for (int c = 0; c < 3; ++c) rgb[c] = light[c];
        }
    }

private:
    struct Free {
        void operator()(void* t) const { cmsDeleteTransform(t); }
    };
    int levels_;
    bool linear_, finished_, matrix_ = false;
    std::vector<float> curve_[3];
    float m_[3][3] = {};
    std::unique_ptr<void, Free> tables_;
};

// One row of `n` channels; `alpha` is its channel or -1. Transparent parts show white paper.
template <class T>
void toLinear(const Colour& colour, const T* px, int w, int n, int alpha, bool premultiplied, float* rgb) {
    const float full = std::is_same_v<T, float> ? 1.f : float(std::numeric_limits<T>::max());
    const bool grey = n < 3;
    for (int i = 0; i < w; ++i)
        for (int c = 0; c < 3; ++c) {
            T v = px[size_t(i) * n + (grey ? 0 : c)];
            if (premultiplied && alpha >= 0) {
                const float a = float(px[size_t(i) * n + alpha]);
                v = a > 0 ? T(std::min(float(v) * full / a, full)) : T(0);
            }
            rgb[i * 3 + c] = colour.level(c, v);
        }
    colour.primaries(rgb, w);
    if (alpha < 0) return;
    for (int i = 0; i < w; ++i) {
        const float a = std::clamp(float(px[size_t(i) * n + alpha]) / full, 0.f, 1.f);
        for (int c = 0; c < 3; ++c) rgb[i * 3 + c] = rgb[i * 3 + c] * a + colour.paper() * (1 - a);
    }
}

// ---- Colour temperature ---------------------------------------------------------------------------------------

// EXIF's LightSource codes, which DNG uses for its calibration lights too. 0: not said, or not a temperature.
double lightSource(int code) {
    switch (code) {
    case 1: case 4: case 9: case 20: return 5500;
    case 2: case 14: return 4200;
    case 3: case 17: return 2856;
    case 10: case 12: case 21: return 6504;
    case 11: case 22: return 7504;
    case 13: case 23: return 5003;
    case 15: return 3450;
    case 18: return 4874;
    case 19: return 6774;
    case 24: return 3200;
    default: return 0;
    }
}

double believable(double kelvin) { return std::isfinite(kelvin) && kelvin > 0 ? std::clamp(kelvin, 2000., 12000.) : 0; }

// The light that `neutral` (camera RGB of something grey) and a camera's XYZ-to-RGB matrix speak of. 0: no sense.
double temperature(const Mat& camera, const double (&neutral)[3]) {
    Mat back;
    try {
        back = inverse(camera);
    } catch (const std::runtime_error&) {
        return 0;
    }
    double xyz[3] = {};
    for (int i = 0; i < 3; ++i)
        for (int c = 0; c < 3; ++c) xyz[i] += back[i][c] * neutral[c];
    const double sum = xyz[0] + xyz[1] + xyz[2];
    if (!(xyz[0] > 0 && xyz[1] > 0 && sum > 0)) return 0;
    const double n = (xyz[0] / sum - .3320) / (.1858 - xyz[1] / sum);  // McCamy 1992
    return believable(((449 * n + 3525) * n + 6823.3) * n + 5520.33);
}

double kelvinOf(const libraw_colordata_t& c) {
    const double green = c.cam_mul[1];
    if (!(c.cam_mul[0] > 0 && green > 0 && c.cam_mul[2] > 0)) return 0;
    const double neutral[3] = {green / c.cam_mul[0], 1, green / c.cam_mul[2]};
    struct { Mat m; double kelvin; } known[2];
    int n = 0;
    for (const auto& d : c.dng_color) {  // DNG: up to two matrices, each made under its own light
        Mat m;
        double size = 0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) size += std::abs(m[i][j] = d.colormatrix[i][j]);
        const double light = lightSource(d.illuminant);
        if (size > 0 && light > 0) known[n++] = {m, light};
    }
    if (n == 0) {  // LibRaw's own table of cameras, daylight
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) known[0].m[i][j] = c.cam_xyz[i][j];
        return temperature(known[0].m, neutral);
    }
    if (n == 1 || known[0].kelvin == known[1].kelvin) return temperature(known[0].m, neutral);
    double kelvin = 5000;  // the mix depends on the answer: a few rounds settle it (DNG specification, chapter 6)
    for (int round = 0; round < 20 && kelvin > 0; ++round) {
        const double t = std::clamp((1 / kelvin - 1 / known[1].kelvin) / (1 / known[0].kelvin - 1 / known[1].kelvin), 0., 1.);
        Mat m;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m[i][j] = known[0].m[i][j] * t + known[1].m[i][j] * (1 - t);
        kelvin = temperature(m, neutral);
    }
    return kelvin;
}

// The temperature Canon cameras write into the maker note of their JPEGs (ColorData, tag 0x4001). 0: not there.
class CanonNote {
public:
    static double kelvin(const std::vector<unsigned char>& jpeg) {
        for (size_t at = 2; at + 10 < jpeg.size() && jpeg[at] == 0xff && jpeg[at + 1] != 0xda;) {
            const size_t length = size_t(jpeg[at + 2]) << 8 | jpeg[at + 3];
            if (length < 2 || at + 2 + length > jpeg.size()) break;
            if (jpeg[at + 1] == 0xe1 && length > 16 && !std::memcmp(&jpeg[at + 4], "Exif\0", 6))
                return CanonNote(&jpeg[at + 10], length - 8).read();
            at += 2 + length;
        }
        return 0;
    }

private:
    struct Entry { size_t at = 0, count = 0; };  // where the value is
    CanonNote(const unsigned char* data, size_t size) : d_(data), size_(size), little_(data[0] == 'I') {}
    size_t number(size_t at, int bytes) const {
        size_t v = 0;
        if (at > size_ || size_ - at < size_t(bytes)) return 0;
        for (int i = 0; i < bytes; ++i) v = v << 8 | d_[at + size_t(little_ ? bytes - 1 - i : i)];
        return v;
    }
    Entry find(size_t directory, size_t tag) const {
        const size_t n = directory ? number(directory, 2) : 0;
        for (size_t i = 0; i < n; ++i) {
            const size_t e = directory + 2 + i * 12;
            if (number(e, 2) != tag) continue;
            const size_t type = number(e + 2, 2), count = number(e + 4, 4), unit = type == 3 ? 2 : type == 4 ? 4 : 1;
            return {count * unit > 4 ? number(e + 8, 4) : e + 8, count};
        }
        return {};
    }
    double read() const {
        const Entry make = find(number(4, 4), 0x10f), exif = find(number(4, 4), 0x8769);
        if (!make.at || make.at + 5 > size_ || std::memcmp(d_ + make.at, "Canon", 5) || !exif.at) return 0;
        const Entry colour = find(find(number(exif.at, 4), 0x927c).at, 0x4001);
        if (!colour.at) return 0;
        const size_t version = number(colour.at, 2);  // the table grew over the years
        const size_t place = version <= 15 ? 0x43 : version <= 19 ? 0x4b : version <= 33 ? 0x59 : version <= 64 ? 0x6d : 0;
        const double kelvin = place && place < colour.count ? double(number(colour.at + place * 2, 2)) : 0;
        return kelvin >= 1500 && kelvin <= 20000 ? believable(kelvin) : 0;
    }

    const unsigned char* d_;
    size_t size_;
    bool little_;
};

// ---- JPEG -----------------------------------------------------------------------------------------------------

// libjpeg over a file in memory, decoding at 1/2, 1/4 or 1/8 size where that is enough. It reports errors by longjmp:
// no method below holds anything with a destructor while libjpeg runs.
class Jpeg {
public:
    Jpeg() {
        c_.err = jpeg_std_error(&err_);
        err_.error_exit = [](j_common_ptr p) { longjmp(static_cast<Error*>(p->err)->jump, 1); };
        err_.emit_message = [](j_common_ptr p, int level) {  // cut short, not merely odd
            const int code = p->err->msg_code;
            if (level < 0 && (code == JWRN_JPEG_EOF || code == JWRN_HIT_MARKER)) static_cast<Error*>(p->err)->cut = true;
        };
        c_.client_data = nullptr;
    }
    ~Jpeg() {
        if (made_) jpeg_destroy_decompress(&c_);
    }
    Jpeg(const Jpeg&) = delete;
    Jpeg& operator=(const Jpeg&) = delete;

    bool header(const unsigned char* data, size_t size) {
        if (setjmp(err_.jump)) return false;
        jpeg_create_decompress(&c_);
        made_ = true;
        jpeg_mem_src(&c_, const_cast<unsigned char*>(data), static_cast<unsigned long>(size));
        return jpeg_read_header(&c_, TRUE) == JPEG_HEADER_OK;
    }
    bool start(int side) {
        if (setjmp(err_.jump)) return false;
        // libjpeg averages the numbers, not the light, which dims lamps: leave the last third to Frame.
        const double wanted = 1.5 * side;
        c_.scale_num = 1, c_.scale_denom = side > 0 ? 8 : 1;
        while (c_.scale_denom > 1 && std::max(c_.image_width, c_.image_height) / c_.scale_denom < wanted) c_.scale_denom /= 2;
        c_.out_color_space = JCS_RGB;
        return jpeg_start_decompress(&c_);
    }
    bool read(unsigned char* px, int rows) {
        const JDIMENSION first = c_.output_scanline;
        if (setjmp(err_.jump)) return false;
        while (c_.output_scanline < first + JDIMENSION(rows)) {
            JSAMPROW row = px + size_t(c_.output_scanline - first) * c_.output_width * 3;
            jpeg_read_scanlines(&c_, &row, 1);
        }
        return !err_.cut;
    }
    int fullWidth() const { return int(c_.image_width); }
    int fullHeight() const { return int(c_.image_height); }
    int width() const { return int(c_.output_width); }
    int height() const { return int(c_.output_height); }
    int channels() const { return c_.num_components; }

private:
    struct Error : jpeg_error_mgr {
        jmp_buf jump;
        bool cut = false;
    } err_;
    jpeg_decompress_struct c_{};
    bool made_ = false;
};

// Null when libjpeg cannot read it as RGB (CMYK, or not a JPEG after all).
std::unique_ptr<Frame> readJpeg(const unsigned char* data, size_t size, int side, const Colour& colour) {
    Jpeg jpeg;
    if (!jpeg.header(data, size) || jpeg.channels() == 4) return nullptr;
    checkSize(jpeg.fullWidth(), jpeg.fullHeight());
    if (!jpeg.start(side)) return nullptr;
    const int w = jpeg.width(), h = jpeg.height(), chunk = 256;
    auto frame = std::make_unique<Frame>(w, h, side);
    std::vector<unsigned char> px(size_t(w) * 3 * std::min(chunk, h));
    while (frame->rows() < h) {
        const int n = std::min(chunk, h - frame->rows());
        if (!jpeg.read(px.data(), n)) fail(damaged);
        frame->add(n, [&](int j, float* rgb) { toLinear(colour, &px[size_t(j) * w * 3], w, 3, -1, false, rgb); });
    }
    return frame;
}

// ---- Stills ---------------------------------------------------------------------------------------------------

// "2026:10:24 23:36:32" as EXIF has it, to "2026-10-24T23:36:32"; empty when it is not a date.
std::string captureTime(const std::string& exif) {
    int y, mo, d, h, mi, s;
    if (std::sscanf(exif.c_str(), "%4d%*1[:-]%2d%*1[:-]%2d%*1[ T]%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &s) != 6) return {};
    if (y < 1826 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 60) return {};
    char text[80];
    std::snprintf(text, sizeof text, "%04d-%02d-%02dT%02d:%02d:%02d", y, mo, d, h, mi, s);
    return text;
}

// Cameras set to Adobe RGB embed no profile; they only write "R03" in EXIF's interoperability entry.
bool saysAdobeRgb(const std::vector<unsigned char>& file) {
    static const unsigned char little[] = {1, 0, 2, 0, 4, 0, 0, 0, 'R', '0', '3', 0}, big[] = {0, 1, 0, 2, 0, 0, 0, 4, 'R', '0', '3', 0};
    const auto end = file.begin() + std::ptrdiff_t(std::min<size_t>(file.size(), 1 << 17));
    return std::search(file.begin(), end, little, little + 12) != end || std::search(file.begin(), end, big, big + 12) != end;
}

std::vector<unsigned char> readFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    const auto size = std::streamoff(in ? in.tellg() : std::streampos(-1));
    if (size <= 0 || size > (std::streamoff(1) << 30)) return {};
    std::vector<unsigned char> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) return {};
    return bytes;
}

template <class T>
void readRows(OIIO::ImageInput& in, const Colour& colour, Frame& frame) {
    const OIIO::ImageSpec& s = in.spec();
    const int w = s.width, h = s.height, n = s.nchannels;
    const int alpha = s.alpha_channel >= 0 && s.alpha_channel < n ? s.alpha_channel : n == 2 ? 1 : -1;
    const bool premultiplied = alpha >= 0 && !s.get_int_attribute("oiio:UnassociatedAlpha", 0);
    const int chunk = s.tile_width ? h : std::min(h, 256);  // tiled files come whole
    std::vector<T> px(size_t(w) * n * chunk);
    while (frame.rows() < h) {
        const int rows = std::min(chunk, h - frame.rows()), y = s.y + frame.rows();
        const auto type = OIIO::BaseTypeFromC<T>::value;
        const bool ok = s.tile_width ? in.read_image(0, 0, 0, n, type, px.data())
                                     : in.read_scanlines(0, 0, y, y + rows, 0, 0, n, type, px.data());
        if (!ok) {
            in.geterror();
            fail(damaged);
        }
        frame.add(rows, [&](int j, float* rgb) {
            toLinear(colour, &px[size_t(j) * w * n], w, n, alpha, premultiplied, rgb);
        });
    }
}

Photo openStill(const fs::path& file, int side, bool finished = false) {
    OIIO::ImageSpec config;
    config.attribute("oiio:UnassociatedAlpha", 1);
    auto in = OIIO::ImageInput::open(utf8(file), &config);
    if (!in) OIIO::geterror();  // clears its pending message
    if (!in || !among(stillFormats, in->format_name())) fail(notAPicture);
    const OIIO::ImageSpec s = in->spec();
    checkSize(s.width, s.height);
    if (s.nchannels < 1 || s.nchannels > 64 || s.depth > 1) fail(notAPicture);
    const std::string format = in->format_name();
    const auto base = OIIO::TypeDesc::BASETYPE(s.format.basetype);
    const bool eight = base == OIIO::TypeDesc::UINT8 || base == OIIO::TypeDesc::INT8;
    const bool sixteen = base == OIIO::TypeDesc::UINT16 || base == OIIO::TypeDesc::INT16;

    const std::vector<unsigned char> jpeg = format == "jpeg" ? readFile(file) : std::vector<unsigned char>{};
    Profile profile;
    if (const auto* icc = s.find_attribute("ICCProfile"))
        profile.reset(cmsOpenProfileFromMem(icc->data(), cmsUInt32Number(icc->type().size())));
    if (!profile && saysAdobeRgb(jpeg)) profile = adobeRgb();
    const Colour colour(profile.get(), eight ? 256 : 65536, s.format.is_floating_point(), finished);

    Photo photo;
    photo.fullWidth = s.width, photo.fullHeight = s.height;
    photo.captured = captureTime(std::string(s.get_string_attribute("Exif:DateTimeOriginal", s.get_string_attribute("DateTime"))));
    photo.white = s.format.is_floating_point() ? 0 : colour.white();
    photo.kelvin = CanonNote::kelvin(jpeg);
    if (photo.kelvin == 0) photo.kelvin = lightSource(s.get_int_attribute("Exif:LightSource", 0));
    std::unique_ptr<Frame> frame;
    if (!jpeg.empty()) frame = readJpeg(jpeg.data(), jpeg.size(), side, colour);
    if (!frame) {
        frame = std::make_unique<Frame>(s.width, s.height, side);
        if (eight) readRows<uint8_t>(*in, colour, *frame);
        else if (sixteen) readRows<uint16_t>(*in, colour, *frame);
        else readRows<float>(*in, colour, *frame);
    }
    const int orientation = s.get_int_attribute("Orientation", 1);
    if (orientation >= 5 && orientation <= 8) std::swap(photo.fullWidth, photo.fullHeight);
    photo.linear = upright(std::move(frame->image), orientation);
    return photo;
}

// ---- Brightness -----------------------------------------------------------------------------------------------

float luma(const float* rgb) { return .2126f * rgb[0] + .7152f * rgb[1] + .0722f * rgb[2]; }

// The picture as about 96 x 96 square means of luma, darkest first: what brightness decisions look at, so that they
// hardly depend on the size of the picture.
std::vector<float> cells(const Image& x) {
    const int n = 96, longest = std::max(x.width, x.height);
    const int w = std::max(1, std::min(x.width, x.width * n / longest)), h = std::max(1, std::min(x.height, x.height * n / longest));
    std::vector<float> v(size_t(w) * h);
#pragma omp parallel for schedule(static)
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            const int x0 = int(int64_t(i) * x.width / w), x1 = int(int64_t(i + 1) * x.width / w);
            const int y0 = int(int64_t(j) * x.height / h), y1 = int(int64_t(j + 1) * x.height / h);
            double sum = 0;
            for (int y = y0; y < y1; ++y)
                for (int c = x0; c < x1; ++c) sum += luma(&x.data[(size_t(y) * x.width + c) * 3]);
            v[size_t(j) * w + i] = float(sum / (double(x1 - x0) * (y1 - y0)));
        }
    std::sort(v.begin(), v.end());
    return v;
}

// Mean brightness of the brighter half as the eye has it (cube root, a camera's white at most), `stops` brighter. The darker half
// is left out because cameras bury it on purpose.
double brightness(const std::vector<float>& sorted, double stops) {
    const double k = std::exp2(stops);
    double sum = 0;
    for (size_t i = sorted.size() / 2; i < sorted.size(); ++i) sum += std::cbrt(std::min(sorted[i] * k, double(cameraWhite)));
    return sum / double(sorted.size() - sorted.size() / 2);
}

// ---- Camera RAW -----------------------------------------------------------------------------------------------

// How many stops the camera's own picture of this shot, the JPEG inside the RAW file, is brighter than `linear`: makers
// expose sensors darker than they show pictures, each by its own amount.
double cameraLift(LibRaw& raw, const Image& linear) {
    const double usual = 1;  // no picture inside
    const auto& list = raw.imgdata.thumbs_list;
    int best = -1;
    const auto rank = [&](int i) {  // the smallest of at least 600 px, else one of unknown size, else the largest
        const int w = std::max(int(list.thumblist[i].twidth), int(list.thumblist[i].theight));
        return w >= 600 ? 1e6 - w : w == 0 ? 1e4 : double(w);
    };
    for (int i = 0; i < std::min(list.thumbcount, LIBRAW_THUMBNAIL_MAXCOUNT); ++i)
        if (best < 0 || rank(i) > rank(best)) best = i;
    const auto& thumb = raw.imgdata.thumbnail;
    if (best < 0 || raw.unpack_thumb_ex(best) || thumb.tformat != LIBRAW_THUMBNAIL_JPEG || !thumb.thumb) return usual;
    try {
        const auto shown = readJpeg(reinterpret_cast<const unsigned char*>(thumb.thumb), thumb.tlength, 400, Colour(nullptr, 256, false));
        if (!shown) return usual;
        const std::vector<float> ours = cells(linear);
        const double target = brightness(cells(shown->image), 0);
        double low = -1, high = 3;
        for (int i = 0; i < 20; ++i) {
            const double mid = (low + high) / 2;
            (brightness(ours, mid) < target ? low : high) = mid;
        }
        return low;
    } catch (const std::runtime_error&) {
        return usual;
    }
}

// The number above black at which this sensor was full, if that is less than the file says: at some ISO steps a camera
// ends early, and blown lamps would come out pink and pass for ordinary ones. Full pixels all read one number, with
// next to nothing just below it and only hot pixels above; noise spreads everything else. 0: no such number.
int fullAt(LibRaw& raw) {
    const ushort* px = raw.imgdata.rawdata.raw_image;
    const auto& s = raw.imgdata.sizes;
    const auto& colour = raw.imgdata.color;
    const int most = int(std::min(colour.maximum, 65535u)), wide = int(s.raw_pitch / 2), near = most / 500;
    if (!px || !wide || near < 2) return 0;
    std::vector<int64_t> count(size_t(4) << 16);
#pragma omp parallel
    {
        std::vector<int64_t> mine(count.size());
#pragma omp for schedule(static) nowait
        for (int y = 0; y < int(s.height); ++y) {
            const ushort* row = px + (size_t(y) + s.top_margin) * size_t(wide) + s.left_margin;
            for (int x = 0; x < int(s.width); ++x) ++mine[size_t(raw.COLOR(y, x) & 3) << 16 | row[x]];
        }
#pragma omp critical
        for (size_t i = 0; i < count.size(); ++i) count[i] += mine[i];
    }
    int full[4] = {};
    for (size_t c = 0; c < 4; ++c) {
        const int64_t* n = &count[c << 16];
        const auto sum = [&](int from, int to) { return std::accumulate(n + from, n + to, int64_t(0)); };
        const int pile = int(std::max_element(n + most / 2, n + most) - n);
        if (n[pile] >= 50 && n[pile] > sum(pile - near, pile) && n[pile] > 20 * sum(pile + near, 65536))
            full[c] = pile - int(colour.black + colour.cblack[c]);
    }
    // One sensor, one end, give or take the black of its colours. Anything lower is part of the picture.
    const int highest = *std::max_element(full, full + 4);
    int least = highest;
    for (int f : full)
        if (f > .97 * highest) least = std::min(least, f);
    return std::max(least, 0);
}

Photo openRaw(const fs::path& file, int side) {
    auto raw = std::make_unique<LibRaw>();
    bool cut = false;
    raw->set_dataerror_handler([](void* flag, const char*, auto) { *static_cast<bool*>(flag) = true; }, &cut);
    const auto done = [&](int error) {
        if (error == LIBRAW_UNSUFFICIENT_MEMORY) throw std::bad_alloc();
        if (error == LIBRAW_FILE_UNSUPPORTED || error == LIBRAW_NOT_IMPLEMENTED) fail(notAPicture);
        if (error || cut) fail(damaged);
    };
#ifdef _WIN32
    done(raw->open_file(file.wstring().c_str()));
#else
    done(raw->open_file(file.c_str()));
#endif
    auto& sizes = raw->imgdata.sizes;
    checkSize(sizes.raw_width, sizes.raw_height);
    checkSize(sizes.iwidth, sizes.iheight);
    const int w = sizes.iwidth, h = sizes.iheight;

    auto& p = raw->imgdata.params;
    p.use_camera_wb = 1, p.output_color = 1, p.output_bps = 16, p.no_auto_bright = 1;
    p.gamm[0] = p.gamm[1] = 1;
    p.highlight = 2;
    p.half_size = side > 0 && std::max(w, h) / 2 >= side;
    Photo photo;
    photo.kelvin = kelvinOf(raw->imgdata.color);  // before LibRaw's processing changes the multipliers
    done(raw->unpack());
    const int full = fullAt(*raw), said = int(raw->imgdata.color.maximum - raw->imgdata.color.black);
    p.user_sat = full, p.adjust_maximum_thr = 0;  // LibRaw's own guess takes the brightest pixel for a full one
    done(raw->dcraw_process());

    // With highlight above 0 LibRaw scales so that the channel with the most room ends at full scale. Back to 1 = where
    // the file says the first channel clips. Where all of them did, its blend leaves grey: their mean.
    const float* mul = raw->imgdata.color.pre_mul;
    const float low = std::min({mul[0], mul[1], mul[2]});
    const float scale = (low > 0 && low < 1 ? 1 / low : 1) / 65535 * (full && said > 0 ? float(full) / float(said) : 1);
    const int colours = raw->imgdata.idata.colors;
    photo.white = 65535 * scale * (colours == 4 ? (mul[0] + mul[1] + mul[2] + mul[3]) / 4 : colours == 3 ? (mul[0] + mul[1] + mul[2]) / 3 : mul[0]);

    photo.raw = true;
    const int pw = sizes.width, ph = sizes.height;
    Frame frame(pw, ph, side);
    const ushort(*px)[4] = raw->imgdata.image;
    if (!px) fail(damaged);
    frame.add(ph, [&](int j, float* rgb) {
        const ushort(*row)[4] = px + size_t(j) * pw;
        for (int i = 0; i < pw; ++i)
            for (int c = 0; c < 3; ++c) rgb[i * 3 + c] = float(row[i][colours < 3 ? 0 : c]) * scale;
    });
    static const int orientations[8] = {1, 2, 4, 3, 5, 8, 6, 7};  // LibRaw's flip bits to EXIF
    const int orientation = orientations[sizes.flip & 7];
    const bool odd = raw->imgdata.sizes.pixel_aspect != 1 || std::abs(pw * (p.half_size ? 2 : 1) - w) > 2;  // stretched or turned 45 degrees
    photo.fullWidth = odd ? pw * (p.half_size ? 2 : 1) : w, photo.fullHeight = odd ? ph * (p.half_size ? 2 : 1) : h;
    if (orientation >= 5) std::swap(photo.fullWidth, photo.fullHeight);
    cut = false;
    const float lift = float(std::exp2(cameraLift(*raw, frame.image)));
#pragma omp parallel for schedule(static)
    for (float& v : frame.image.data) v *= lift;
    photo.white *= lift;
    if (const time_t t = raw->imgdata.other.timestamp; t > 0) {
        std::tm local{};  // LibRaw read the camera's clock as local time
#ifdef _WIN32
        localtime_s(&local, &t);
#else
        localtime_r(&t, &local);
#endif
        char text[32];
        std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%S", &local);
        photo.captured = text;
    }
    raw.reset();
    photo.linear = upright(std::move(frame.image), orientation);
    return photo;
}

// shown = light^steep / (light^steep + bend), white = 1
constexpr float steep = 1.66f, bend = .32f;
const float top = 1 / (1 + bend * std::pow(cameraWhite, -steep));

// Opens it with `still` or `raw`, and says what is wrong in a sentence.
template <class Still, class Raw>
Photo opened(const fs::path& file, Still still, Raw raw) {
    std::error_code error;
    const fs::file_status status = fs::status(file, error);
    if (status.type() == fs::file_type::not_found) fail("This photo isn't there any more.");
    if (fs::is_directory(status)) fail("This is a folder, not a picture.");
    if (!fs::is_regular_file(status)) fail(notAPicture);
    if (!std::ifstream(file, std::ios::binary)) fail("Density isn't allowed to read this file.");
    try {
        return among(rawExtensions, extension(file)) ? raw() : still();
    } catch (const std::bad_alloc&) {
        fail("There isn't enough free memory to open this picture.");
    }
}

}  // namespace

Vec3 sceneLight(const Vec3& shown) {
    const auto back = [](float v) {
        v = std::min(v, 1.f) * top;
        return std::pow(bend * v / (1 - v), 1 / steep);
    };
    // Each colour by itself is right up to grey. Near white cameras hold colours together, and one that is full says
    // little: there most of the way back is the same for all three.
    const float y = luma(shown.data()), together = .7f * std::min(std::max({shown[0], shown[1], shown[2]}), 1.f);
    const float all = y > 0 ? back(y) / y : 0;
    Vec3 light;
    for (int c = 0; c < 3; ++c) {
        const float own = back(shown[c]);
        light[c] = own + (shown[c] * all - own) * together;
    }
    return light;
}

bool looksLikePhoto(const fs::path& file) {
    const std::string e = extension(file);
    return among(rawExtensions, e) || among(stillExtensions, e);
}

Photo openPhoto(const fs::path& file, int side) {
    return opened(file, [&] { return openStill(file, side); }, [&] { return openRaw(file, side); });
}

Rgb8 asTaken(const fs::path& file, int side) {
    const Photo photo = opened(file, [&] { return openStill(file, side, true); }, [&] { return openRaw(file, side); });
    const bool light = photo.raw || photo.white == 0;  // of the scene, and it still needs a camera's curve
    const Image& in = photo.linear;
    Rgb8 out(in.width, in.height);
#pragma omp parallel for schedule(static)
    for (int y = 0; y < in.height; ++y)
        for (size_t i = size_t(y) * in.width * 3; i < size_t(y + 1) * in.width * 3; ++i) {
            float v = std::max(in.data[i], 0.f);
            if (light) {
                const float k = std::pow(v, steep);
                v = std::isfinite(k) ? k / (k + bend) / top : 1;
            }
            out.data[i] = uint8_t(std::lround(linearToSrgb(v) * 255));
        }
    return out;
}

// The film gives back a picture about as bright as it got it, so 0 keeps what the photographer or the camera chose. What
// tells an underexposed picture from a dark scene is its lit parts: a street at night has lamps, signs and faces near
// white, an underexposed one has nothing there. So look at the brightest tenth without the last half percent (lamps),
// leave black borders out, and give back half of what is missing.
double meter(const Image& linear) {
    if (linear.width <= 0 || linear.height <= 0) return 0;
    std::vector<float> v = cells(linear);
    v.erase(v.begin(), std::upper_bound(v.begin(), v.end(), .0003f));  // sRGB level 1
    if (v.empty()) return 0;
    const size_t from = v.size() * 9 / 10, to = std::max(from + 1, v.size() * 199 / 200);
    double sum = 0;
    for (size_t i = from; i < to; ++i) sum += std::sqrt(v[i]);
    const double lit = std::pow(sum / double(to - from), 2);
    // Enough light in the lit parts, and too much: over a camera's white, where only RAW and float files get.
    constexpr double enough = .28, over = cameraWhite;
    if (lit < enough) return std::min(.5 * std::log2(enough / lit), 1.25);
    if (lit > over) return std::max(.5 * std::log2(over / lit), -1.);
    return 0;
}

}  // namespace latent
