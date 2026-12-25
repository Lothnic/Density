#include "thumbnail.h"
#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>
#include <jpeglib.h>
#include <jerror.h>
#include "disk.h"
#include "emulsion.h"  // encode, decode

namespace bridge {
namespace {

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
    }
    ~Jpeg() {
        if (made_) jpeg_destroy_decompress(&c_);
    }
    Jpeg(const Jpeg&) = delete;
    Jpeg& operator=(const Jpeg&) = delete;

    bool header(const std::vector<unsigned char>& file) {
        if (setjmp(err_.jump)) return false;
        jpeg_create_decompress(&c_);
        made_ = true;
        jpeg_save_markers(&c_, JPEG_APP0 + 1, 0xffff);
        jpeg_mem_src(&c_, const_cast<unsigned char*>(file.data()), static_cast<unsigned long>(file.size()));
        return jpeg_read_header(&c_, TRUE) == JPEG_HEADER_OK && c_.num_components <= 3;  // else CMYK, for printing presses
    }
    bool start(int side) {
        if (setjmp(err_.jump)) return false;
        // libjpeg averages the numbers, not the light: leave the last third to smaller().
        c_.scale_num = 1, c_.scale_denom = 8;
        while (c_.scale_denom > 1 && std::max(c_.image_width, c_.image_height) / c_.scale_denom < 1.5 * side) c_.scale_denom /= 2;
        c_.out_color_space = JCS_RGB;
        return jpeg_start_decompress(&c_);
    }
    bool read(uint8_t* rgb) {
        if (setjmp(err_.jump)) return false;
        while (c_.output_scanline < c_.output_height) {
            JSAMPROW row = rgb + size_t(c_.output_scanline) * c_.output_width * 3;
            jpeg_read_scanlines(&c_, &row, 1);
        }
        return !err_.cut;
    }
    int fullWidth() const { return int(c_.image_width); }
    int fullHeight() const { return int(c_.image_height); }
    int width() const { return int(c_.output_width); }
    int height() const { return int(c_.output_height); }
    int orientation() const {  // EXIF, 1..8; 1 is upright
        for (auto* m = c_.marker_list; m; m = m->next) {
            if (m->data_length < 14 || std::memcmp(m->data, "Exif\0", 6)) continue;
            const unsigned char* const d = m->data + 6;
            const size_t size = m->data_length - 6;
            const auto number = [&](size_t at, size_t bytes) {
                size_t v = 0;
                if (at > size || size - at < bytes) return v;
                for (size_t i = 0; i < bytes; ++i) v = v << 8 | d[at + (d[0] == 'I' ? bytes - 1 - i : i)];
                return v;
            };
            const size_t directory = number(4, 4), entries = number(directory, 2);
            for (size_t e = directory + 2; e < directory + 2 + entries * 12; e += 12)
                if (number(e, 2) == 0x112) return int(number(e + 8, 2));
        }
        return 1;
    }

private:
    struct Error : jpeg_error_mgr {
        jmp_buf jump;
        bool cut = false;
    } err_;
    jpeg_decompress_struct c_{};
    bool made_ = false;
};

// Averages light over the area of each new pixel.
Rgb8 smaller(const Rgb8& in, int width, int height) {
    constexpr int steps = 1 << 14;
    static const std::vector<float> light = [] {
        std::vector<float> v(256);
        for (size_t i = 0; i < v.size(); ++i) v[i] = latent::decode(float(i) / 255);
        return v;
    }();
    static const std::vector<uint8_t> shown = [] {
        std::vector<uint8_t> v(steps + 1);
        for (size_t i = 0; i < v.size(); ++i) v[i] = uint8_t(latent::encode(float(i) / steps) * 255 + .5f);
        return v;
    }();
    struct Share { size_t at; float here, next; };  // of an old pixel in the new ones `at` and `at` + 1
    const auto shares = [](int from, int to) {
        std::vector<Share> v(static_cast<size_t>(from));
        const double k = double(to) / from;
        for (int i = 0; i < from; ++i) {
            const int at = std::min(int(i * k), to - 1);
            const double next = std::max(0., (i + 1) * k - (at + 1));
            v[size_t(i)] = {size_t(at), float(k - next), float(next)};
        }
        return v;
    };
    const auto across = shares(in.width, width), down = shares(in.height, height);
    const size_t line = size_t(width) * 3;
    std::vector<float> row(line + 3), sum(line * (size_t(height) + 1));  // one more than needed: a share of nothing
    const uint8_t* p = in.data.data();
    for (const Share& y : down) {
        std::fill(row.begin(), row.end(), 0.f);
        for (const Share& x : across)
            for (size_t c = 0; c < 3; ++c, ++p) row[x.at * 3 + c] += light[*p] * x.here, row[x.at * 3 + 3 + c] += light[*p] * x.next;
        float* const o = &sum[y.at * line];
        for (size_t i = 0; i < line; ++i) o[i] += row[i] * y.here, o[line + i] += row[i] * y.next;
    }
    Rgb8 out(width, height);
    for (size_t i = 0; i < out.data.size(); ++i) out.data[i] = shown[size_t(std::min(sum[i], 1.f) * steps + .5f)];
    return out;
}

Rgb8 upright(Rgb8 in, int orientation) {
    if (orientation <= 1 || orientation > 8) return in;
    const bool turn = orientation >= 5;
    const bool flipX = orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;  // of the source
    const bool flipY = orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;
    Rgb8 out(turn ? in.height : in.width, turn ? in.width : in.height);
    for (int r = 0; r < out.height; ++r)
        for (int c = 0; c < out.width; ++c) {
            int x = turn ? r : c, y = turn ? c : r;
            if (flipX) x = in.width - 1 - x;
            if (flipY) y = in.height - 1 - y;
            std::memcpy(&out.data[(size_t(r) * out.width + c) * 3], &in.data[(size_t(y) * in.width + x) * 3], 3);
        }
    return out;
}

}  // namespace

Rgb8 thumbnail(const std::filesystem::path& file, int side) {
    std::vector<unsigned char> bytes;
    {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        const auto size = std::streamoff(in ? in.tellg() : std::streampos(-1));
        if (size > 0 && size < std::streamoff(1) << 30) bytes.resize(size_t(size));
        in.seekg(0);
        if (bytes.empty() || !in.read(reinterpret_cast<char*>(bytes.data()), size))
            throw std::runtime_error("The picture " + latent::disk::name(file) + " can't be read. It may have been moved or deleted.");
    }
    Jpeg jpeg;
    if (!jpeg.header(bytes)) throw std::runtime_error(latent::disk::name(file) + " isn't a JPEG picture that Density can show.");
    const char* const damaged = "This picture is damaged or incomplete.";
    if (!jpeg.start(side)) throw std::runtime_error(damaged);
    Rgb8 picture(jpeg.width(), jpeg.height());
    if (!jpeg.read(picture.data.data())) throw std::runtime_error(damaged);
    const int longest = std::max(jpeg.fullWidth(), jpeg.fullHeight());
    if (side < longest) {
        const auto fit = [&](int full) { return std::max(1, int(std::lround(double(full) * side / longest))); };
        picture = smaller(picture, fit(jpeg.fullWidth()), fit(jpeg.fullHeight()));
    }
    return upright(std::move(picture), jpeg.orientation());
}

}  // namespace bridge
