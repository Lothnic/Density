#include "disk.h"
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace latent::disk {

std::string name(const fs::path& p) {
    const auto s = p.filename().u8string();
    return std::string(s.begin(), s.end());
}

void failed(const fs::path& file, const std::string& what) {
    std::error_code ec;
    const auto space = fs::space(file.has_parent_path() ? file.parent_path() : ".", ec);
    if (!ec && space.available < (1u << 20)) throw std::runtime_error("The disk is full.");
    throw std::runtime_error(what);
}

#ifdef _WIN32
void flush(const fs::path& file) {
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) failed(file);
    const bool ok = FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) failed(file);
}

void flushFolder(const fs::path&) {}

void moveNew(const fs::path& from, const fs::path& to) {
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return;
    const DWORD e = GetLastError();
    if (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) throw std::runtime_error(name(to) + " already exists.");
    failed(to);
}
#else
namespace {
void sync(const fs::path& p, int flags) {
    const int f = ::open(p.c_str(), flags | O_CLOEXEC);
    if (f < 0) failed(p);
    const bool ok = ::fsync(f) == 0 || errno == EINVAL;  // EINVAL: a file system that cannot
    ::close(f);
    if (!ok) failed(p);
}
}  // namespace

void flush(const fs::path& file) { sync(file, O_RDONLY); }
void flushFolder(const fs::path& folder) { sync(folder.empty() ? "." : folder, O_RDONLY | O_DIRECTORY); }

void moveNew(const fs::path& from, const fs::path& to) {
#ifdef RENAME_NOREPLACE
    if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return;
#else
    errno = ENOSYS;
#endif
    if (errno == EINVAL || errno == ENOSYS) {  // file systems without it: a second name, then drop the first
        if (::link(from.c_str(), to.c_str()) == 0) {
            ::unlink(from.c_str());
            return;
        }
        if (errno != EEXIST) {  // no hard links either (a memory card)
            std::error_code ec;
            if (!fs::exists(to, ec) && !ec) {
                fs::rename(from, to, ec);
                if (!ec) return;
            } else if (!ec) errno = EEXIST;
        }
    }
    if (errno == EEXIST) throw std::runtime_error(name(to) + " already exists.");
    failed(to);
}
#endif

void copyNew(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (!fs::is_regular_file(from, ec)) throw std::runtime_error("The photo " + name(from) + " is not there any more.");
    if (!fs::copy_file(from, to, fs::copy_options::none, ec)) {
        if (ec == std::errc::file_exists || !ec) throw std::runtime_error(name(to) + " already exists.");
        std::error_code ignore;
        fs::remove(to, ignore);
        if (ec == std::errc::permission_denied) throw std::runtime_error("The photo " + name(from) + " could not be read.");
        failed(to, "The photo " + name(from) + " could not be copied into Density's own folder.");
    }
    // The copy has the original's permissions; ours must stay deletable.
    fs::permissions(to, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::add, ec);
    try {
        flush(to);
    } catch (...) {
        fs::remove(to, ec);
        throw;
    }
}

}  // namespace latent::disk
