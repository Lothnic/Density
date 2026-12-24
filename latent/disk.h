#pragma once
// Files that must survive a power cut. Shared by the negative file and the room; throws std::runtime_error.
#include <filesystem>
#include <string>

namespace latent::disk {

std::string name(const std::filesystem::path& p);  // for messages, UTF-8 on every system

// Waits until what was written to a file is on the disk itself.
void flush(const std::filesystem::path& file);
// The same for the names in a folder. Windows keeps those in order by itself: nothing to do there.
void flushFolder(const std::filesystem::path& folder);
// Renames within one disk, atomically; throws if `to` exists. The caller flushes the file before and the folder after.
void moveNew(const std::filesystem::path& from, const std::filesystem::path& to);
// Copies (a cheap clone where the file system can) and flushes. `to` is a new file, removed again on failure.
void copyNew(const std::filesystem::path& from, const std::filesystem::path& to);
// `file` could not be written: throws `what`, or that the disk is full. Its name is left out: it is often one of ours,
// which says nothing to anybody.
[[noreturn]] void failed(const std::filesystem::path& file, const std::string& what = "A file could not be saved.");

}  // namespace latent::disk
