#pragma once
// Media library (1.0 library.py). library.json (imported folders and files) plus the files on disk
// are the source of truth; library.sqlite and thumbs/ are a cache that scan() rebuilds from them.
// Folder: LUMEN_LIBRARY_DIR, else <data dir>/LumenDesk/library. Schema as 1.0, so either app reads
// the other's cache:
//   items(path text primary key, name, kind, fingerprint, size, width, height, duration, mtime, thumb, media)
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// "project" (.lumen), "photo" (library.PHOTO incl. RAW), "video" (library.VIDEO), or "" (not media).
// Allowlist: the background scan never feeds other files to a decoder.
std::string mediaKind(const std::filesystem::path& path);
// library.fingerprint: 32 hex chars of SHA-256 over size, first 64 KiB and last 64 KiB.
std::string libraryFingerprint(const std::filesystem::path& path);

struct LibraryItem {
    std::string path, name, kind;
    std::optional<int> width, height;
    std::optional<double> duration;   // seconds, videos only (0 for photos)
    std::optional<std::string> thumb; // 256 px JPEG in thumbs/<fingerprint>.jpg (a project shows its media's)
    std::optional<std::string> media; // projects: the media they use
    bool missing = false;             // file gone, or a project's media gone
};

class Library {
public:
    explicit Library(std::filesystem::path home);  // library.home(); created on demand
    static std::filesystem::path defaultHome();
    void add(const std::filesystem::path& folderOrFile);  // library.add; call scan() afterwards
    std::vector<std::string> folders() const;             // library.sources()
    std::vector<std::string> files() const;
    // library.scan: index new/changed files (mtime+size), drop vanished ones, keep project media
    // listed as missing until relinked. A corrupt cache is deleted and rebuilt; a locked one is not.
    // Returns the paths that failed to index. Runs off the UI thread on its own connection.
    std::vector<std::string> scan(const std::function<bool()>& cancel = [] { return false; });
    // library.search: name LIKE %text% (escaped), projects first, then by name.
    std::vector<LibraryItem> search(const std::string& text = "") const;
    // library.relink: rewrite every indexed project that uses `oldMedia` (atomically) and update
    // library.json. Returns the number of projects updated.
    int relink(const std::string& oldMedia, const std::filesystem::path& newMedia);
    const std::filesystem::path& home() const { return home_; }

private:
    std::filesystem::path home_;
};
