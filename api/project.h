#pragma once
// Project files (.lumen, JSON, versions 1-5), media references, relinking, autosave/recovery
// snapshots and the edit history (1.0 projects.py and main.Desk).
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "keyframes.h"
#include "lut.h"
#include "settings.h"

namespace fs = std::filesystem;

inline constexpr int projectVersion = 5;  // projects.VERSION
inline constexpr int recoveryKeep = 5;    // projects.KEEP

// projects.fingerprint: size plus SHA-256 of the first and last MiB (overlapping below 2 MiB).
struct Fingerprint {
    int64_t size = 0;
    std::string sha256;  // lowercase hex
    bool operator==(const Fingerprint&) const = default;
};
Fingerprint fingerprint(const fs::path& media);

// The "media" object. v1-v4 files that stored a bare path migrate to {relative: null, absolute: path}.
struct MediaRef {
    std::optional<std::string> relative;  // to the project's folder; null on another drive
    std::optional<std::string> absolute;
    std::optional<Fingerprint> print;     // absent when the media was unreachable at save time
};

// One .lumen file. Unknown top-level keys are dropped on save, as 1.0 rewrites the record.
struct Project {
    int version = projectVersion;
    std::string stockId;                  // "stock_id": stock registry key ("" = none); wins over settings["Stock"]
    nlohmann::json settings = nlohmann::json::object();  // "settings" as stored; resolveGrade checks types
    std::optional<std::array<double, 2>> range;  // "range": [in, out] seconds (trim); absent = whole clip
    MediaRef media;
    Keyframes keyframes;                  // "keyframes" (v5; absent before = none)
    std::optional<std::string> project;   // recovery snapshots only: the project path being edited
};

// projects.read: parse, check version 1-5 and the media object, migrate to v5. Throws
// std::invalid_argument with 1.0's messages ("Unsupported project version", "Invalid project media").
Project readProject(const fs::path& path);
// projects.record: a v5 project for `media`, to be written at `at` (relative path from at's folder).
MediaRef mediaRef(const fs::path& media, const fs::path& at);
// main.Desk.save: write atomically (writeAtomic) with indent 2; media recorded relative to `path`.
void saveProject(const fs::path& path, const Project& p);
// projects.locate: relative to the project first, then absolute; nullopt when missing.
std::optional<fs::path> locate(const Project& p, const fs::path& projectPath);
// projects.matches: no fingerprint, or the file's fingerprint equals it. The UI asks before using a mismatch.
bool matches(const MediaRef& m, const fs::path& candidate);

// main.Desk.load + stocks.resolve: defaults | settings, "Stock" from stock_id through the registry,
// every key a known control with an integer in range, Renderer 1 only with the Gold stock.
// Throws with 1.0's messages ("This film profile is missing...", "Invalid edit settings", ...).
Settings resolveGrade(const Project& p, const std::vector<Stock>& stocks);
// main.Desk.load: trim inside [0, duration + 1 ms] with in < out ("Invalid trim range").
std::array<double, 2> resolveRange(const Project& p, double duration);

// projects.write_atomic: temp file beside the target, fsync, rename; follows a symlink to its
// target and keeps an existing file's permissions.
void writeAtomic(const fs::path& path, const std::string& text);

// Recovery snapshots (projects.py). Folder: LUMEN_RECOVERY_DIR, else <data dir>/LumenDesk/recovery.
fs::path recoveryDir();
std::vector<fs::path> snapshots();         // <20-digit ns stamp>.lumen, oldest first
int64_t handledStamp();                    // projects.handled (0 when unreadable)
void markHandled(int64_t stamp = 0);       // projects.mark_handled; 0 = now
std::optional<fs::path> pendingSnapshot(); // projects.pending: newest snapshot after the handled stamp
// projects.snapshot: write make(path) as a new snapshot, keep the newest recoveryKeep.
fs::path writeSnapshot(const std::function<Project(const fs::path&)>& make);
// projects.offer_recovery when the restore fails: set the snapshot aside as kept-<name>, out of pruning.
fs::path keepSnapshot(const fs::path& snapshot);

// projects.Autosave: snapshot every LUMEN_AUTOSAVE seconds (default 60, 0 off) when the edit
// differs from the last save and the last snapshot. Keyframed values are compared by their keyframes.
class Autosave {
public:
    static double interval();                    // seconds from LUMEN_AUTOSAVE
    void mark(const Project* clean);             // nullptr = dirty (restored or relinked edit)
    bool dirty(const Project& now) const;
    std::optional<fs::path> tick(const Project& now);  // writes a snapshot when due; throws on I/O error
private:
    std::string clean_, last_;                   // canonical JSON of the compared state
};

// Undo/redo of settings and keyframes (main.Desk.remember/undo): 80 steps, a new edit clears redo.
struct Edit {
    Settings settings;
    Keyframes keyframes;
};
class History {
public:
    static constexpr size_t limit = 80;
    void remember(const Edit& before);
    std::optional<Edit> undo(const Edit& current);  // returns the state to show; current goes to redo
    std::optional<Edit> redo(const Edit& current);
    void clear() { undo_.clear(); redo_.clear(); }
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
private:
    std::vector<Edit> undo_, redo_;
};
