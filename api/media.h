#pragma once
// Media import and decode (1.0 media.Media, rawdev.py, transport.py, library thumbnails):
// stills through OpenImageIO, camera RAW through LibRaw, video and audio through FFmpeg.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "image.h"
#include "settings.h"

struct Rational {
    int64_t num = 0, den = 1;
    double value() const { return den ? double(num) / double(den) : 0; }
    bool operator==(const Rational&) const = default;
};

inline const std::vector<std::string> rawExtensions = {".dng", ".cr2", ".cr3", ".nef", ".arw", ".raf", ".orf", ".rw2"};  // rawdev.EXTS

// media.Media.__init__: what a file is. Stills: size after EXIF orientation. Video: first video
// stream that is not an attached picture; fps = avg_frame_rate (else r_frame_rate) limited to
// denominator 1001; size swapped for a 90/270 rotation. Throws "Invalid clip timing" (fps outside
// (0, 240] or no duration) and on unreadable files.
struct MediaInfo {
    std::string path;          // resolved absolute
    bool still = true, raw = false, audio = false;
    int width = 0, height = 0; // as displayed
    double duration = 0;       // seconds, 0 for stills
    Rational fps;              // video only
    int rotation = 0;          // degrees from the stream's display matrix
};
MediaInfo probe(const std::filesystem::path& path);

// Pillow's decompression-bomb guard (Image.open, 2 x MAX_IMAGE_PIXELS): a still whose header claims
// more pixels is refused with Pillow's message before anything is allocated. probe and decodeStill apply it.
inline constexpr int64_t maxStillPixels = 178956970;
void checkStillSize(int64_t width, int64_t height);

// Still as an 8-bit sRGB proof in float (media._rgb8 rules: EXIF transposed; 16/32-bit grey scaled
// by >>8, float grey clipped, then RGB). RAW: rawdev.load, the camera development at its own size.
Image decodeStill(const std::filesystem::path& path);
Rgb8 decodeStill8(const std::filesystem::path& path);  // the same levels, not yet divided by 255
// A JPEG decoded at 1/2, 1/4 or 1/8 size with its long side still at least `side` px, for thumbnails.
// nullopt when that does not apply (not a JPEG, already small, CMYK, damaged): use decodeStill.
std::optional<Image> decodeReduced(const std::filesystem::path& path, int side);
// rawdev.apply: redevelop a RAW proof of size w x h with the grade's RAW exposure/temp/tint in linear
// light. All three at 0 return the proof unchanged. The developed source is cached (two files).
Image developRaw(const std::filesystem::path& path, int width, int height, const Settings& s);

// Decoded video. Frames are 8-bit RGB as float display RGB, scaled to fit `width` on the long side
// when width > 0 (media.Media.frames: f = min(1, width / max(w, h)), rounded, at least 1).
class VideoDecoder {
public:
    explicit VideoDecoder(const std::filesystem::path& path, int width = 0);
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;
    // preview.Seek: the frame on screen at `seconds` (FFmpeg starts at the first frame at or after
    // seconds - 0.5 ms). Throws "No frame available at the selected time".
    Image frameAt(double seconds);
    Rgb8 frameAt8(double seconds);
    // media.Media.frames(start, end, width, rate): frames resampled to `rate` (0 = source fps) from
    // start for end - start seconds. next() returns false at the end. Throws "Video decoding failed".
    void open(double start, double end, Rational rate = {});
    bool next(Image& frame);
    bool next(Rgb8& frame);  // the same frame without the division by 255
    const MediaInfo& info() const { return info_; }

private:
    MediaInfo info_;
    struct State;
    State* state_ = nullptr;
};

// transport.timestamps: sorted presentation times of the first video stream relative to the file
// start (variable frame rate aware). Empty when unknown.
std::vector<double> timestamps(const std::filesystem::path& path);
// transport.index / time_of: source frame on screen at t (0.5 ms tolerance), and its time.
int frameIndex(const std::vector<double>& pts, double fps, double t);
double frameTime(const std::vector<double>& pts, double fps, int index);
// transport.peaks: absolute peak 0..1 of the first audio stream per 10 ms (8 kHz mono). Empty without audio.
std::vector<float> audioPeaks(const std::filesystem::path& path);

// Proxy for preview: the frame or still scaled to fit `longSide` (main.Desk.load: stills 1300 x 950
// thumbnail, video 1100 wide; playback 720 at 12 fps). The renderer gets the full size as span.
Image proxy(const Image& full, int maxWidth, int maxHeight);
Rgb8 proxy(const Rgb8& full, int maxWidth, int maxHeight);
