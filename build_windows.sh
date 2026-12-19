#!/bin/sh
# Cross-compile bin/lumencore.dll for Windows x64 with MinGW-w64.
# One-time setup on Debian/Ubuntu: sudo apt install mingw-w64 cmake
# Vulkan is off by default (no Windows Vulkan SDK when cross-compiling); the CPU kernel is built.
set -eu
cd "$(dirname "$0")"
command -v x86_64-w64-mingw32-g++-posix >/dev/null || {
    echo "x86_64-w64-mingw32-g++-posix not found. Run: sudo apt install mingw-w64" >&2; exit 1; }
cmake -S native -B build-win -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/native/toolchain-mingw64.cmake" -DLUMEN_VULKAN="${LUMEN_VULKAN:-OFF}"
cmake --build build-win --config Release -j 4
mkdir -p bin
cp build-win/lumencore.dll bin/
echo "wrote bin/lumencore.dll"
