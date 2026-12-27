// The one use of mmap here, a whole file to read, for the Windows build (scripts/package_windows_density.sh).
#pragma once
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef near                             // left over from 16 bits, and good names
#undef far
#include <cstddef>
#include <io.h>
#define PROT_READ 1
#define MAP_PRIVATE 2
#define MAP_FAILED ((void *)-1)

inline void *mmap(void *, size_t n, int, int, int file, long long) {
    const HANDLE map = CreateFileMappingW((HANDLE)_get_osfhandle(file), nullptr, PAGE_READONLY, 0, 0, nullptr); if (!map) return MAP_FAILED;
    void *const at = MapViewOfFile(map, FILE_MAP_READ, 0, 0, n); CloseHandle(map); return at ? at : MAP_FAILED;       // the view keeps the file
}
inline int munmap(void *at, size_t) { return UnmapViewOfFile(at) ? 0 : -1; }
