#pragma once
// Stills, image sequences and video export (1.0 stills.py, vcodec.py, media.Media.export,
// lutio.publish). Outputs never replace an existing file: work happens in a temporary folder beside
// the target and the result is published atomically.
#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "film.h"
#include "keyframes.h"
#include "media.h"
#include "settings.h"
#include "stage.h"

namespace fs = std::filesystem;

// filmcore.device / LUMEN_BACKEND: auto (Vulkan when present, else CPU), cpu, vulkan.
enum class BackendChoice { Auto, Cpu, Vulkan };
BackendChoice backendFromEnv();  // throws on an unknown LUMEN_BACKEND, as 1.0
std::string deviceLabel(BackendChoice b, const Settings& s);  // status text: "Tube · CPU", "Physical · CPU", GPU name
// filmcore._device: cpuLabel or the Vulkan device's name; Vulkan only on a hardware device under Auto.
// Throws "Vulkan compute unavailable" when vulkan is forced without one. Exports render on it too.
inline constexpr const char* cpuLabel = "CPU / C++20";
std::string backendLabel(BackendChoice b);
// The film stage's device for in-app renders (preview, playback, thumbnails): filmcore.process on
// LUMEN_BACKEND's device. Vulkan forced without a device still picks Vulkan, so each render fails
// with the driver's error as in 1.0, rather than silently running on the CPU.
Backend renderBackend();

// stills.PHOTO: extension -> label. Only formats whose writer is available are offered.
struct StillFormat { const char *ext, *label; bool deep; };  // deep: float render (16-bit TIFF, EXR)
inline constexpr std::array<StillFormat, 5> stillFormats = {{
    {".png", "PNG", false}, {".jpg", "JPEG", false}, {".webp", "WebP", false},
    {".tif", "TIFF 16-bit", true}, {".exr", "OpenEXR half linear", true}}};
inline constexpr std::array<const char*, 3> sequenceExtensions = {".png", ".tif", ".exr"};  // stills.SEQUENCE
std::string normalExtension(const fs::path& p);  // stills.ext: .jpeg -> .jpg, .tiff -> .tif, lowercase
bool stillAvailable(const std::string& ext);    // writer present in this build (WebP, EXR)

// stills.write: one render result in the grade's output space with its ICC profile. PNG/JPEG/WebP:
// 8-bit (JPEG quality 96); TIFF: 16-bit uncompressed with ICC; EXR: half scene-linear Rec.709 whatever
// the output space. `rendered` is display RGB 0..1 (the precise render for deep formats).
void writeStill(const fs::path& path, Image rendered, const Settings& s);
void writeStill(const fs::path& path, const Rgb8& rendered, const Settings& s);  // the 8-bit formats

// vcodec.VIDEO / PIX / CODECS.
struct Encoder { const char *key, *ffmpegName; std::vector<const char*> args; const char* pixelFormat; int depth; bool mov; };
const std::vector<Encoder>& encoders();  // x264, nvenc, x265, hevc_nvenc, prores_hq, prores_4444, dnxhr_hq, dnxhr_hqx, svtav1, av1_nvenc
struct Codec { const char *key, *label, *container; std::vector<const char*> encoders; };  // encoders tried in order
const std::vector<Codec>& codecs();      // auto, nvenc, x264, h265, prores_hq, prores_4444, dnxhr_hq, dnxhr_hqx, av1
// vcodec.works: listed in this FFmpeg build and a one-frame encode succeeds at this size (cached).
bool encoderWorks(const std::string& encoder, int width, int height, Rational fps);
// media.nvenc_available: a real H.264 packet from h264_nvenc.
bool nvencAvailable(int width, int height, Rational fps);
// media._encoders: LUMEN_ENCODER (default x264) or `choice`; auto = nvenc then x264.
std::vector<std::string> encoderCandidates(const std::string& choice, int width, int height, Rational fps);
std::vector<std::string> availableCodecs(int width, int height, Rational fps);  // vcodec.available
std::string describeExport(const std::string& codec, int width, int height, Rational fps, bool hasAudio, bool audio);  // vcodec.describe

struct ExportJob {
    fs::path source, target;  // target must not exist; its extension picks still, sequence or movie
    Settings grade;           // filmlab.effective applied by exportMedia; keys of bypassed modules dropped
    Keyframes keyframes;
    double start = 0;
    std::optional<double> end;  // default: clip duration
    std::string codec;          // codecs() key; "" = LUMEN_ENCODER, else x264
    bool audio = true;
    CrystalWatch watch;         // a photo with every crystal: sees each tile of the negative, on the export's thread
    std::shared_ptr<const Rgb8> developed;  // this photo and grade as already rendered in full: 8-bit formats write it as it is
};
struct ExportResult {
    std::optional<fs::path> output;  // nullopt when cancelled
    std::string encoder;             // encoder used for a movie (after any software retry)
};
// media.Media.export: still (stills.save), image sequence (stills.sequence: <stem>/<stem>_000123.ext,
// the folder appears complete or not at all) or movie. Movies: one film exposure rendered once and
// held over the output frames it spans (temporal.exposure); tube clips carry one Target across frames;
// keyframes evaluated per output frame time; audio copied for the trim (AAC 192k, PCM in .mov). An
// encoder failure retries the next candidate from the start. progress: 0..100, monotonic.
ExportResult exportMedia(const ExportJob& job, const std::function<void(int)>& progress,
                         const std::function<bool()>& cancel);
// lutio.publish: move a finished file to a new path without replacing an existing one (hard link,
// else O_EXCL reservation and rename).
void publish(const fs::path& tmp, const fs::path& target);
