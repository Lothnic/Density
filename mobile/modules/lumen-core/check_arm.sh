#!/bin/bash
# Compiles the phone library for arm64 with the NDK (no Gradle) and, given a qemu-aarch64 binary, runs
# the desktop's develop test as ARM code against the desktop's own pixels.
#   check_arm.sh [QEMU DESKTOP_DEVELOP_FULL_BIN]
set -eu
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd); out="$root/build/arm64"
sdk=${ANDROID_HOME:?set ANDROID_HOME}; ndk=$sdk/ndk/27.1.12297006; cmake=$sdk/cmake/3.22.1/bin
"$cmake/cmake" -S "$here/android" -B "$out" -G Ninja -DCMAKE_MAKE_PROGRAM="$cmake/ninja" \
  -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DANDROID_STL=c++_static -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DLUMEN_DEVELOP_TEST=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
"$cmake/ninja" -C "$out" -j6
[ $# -lt 2 ] || (cd "$root" && OMP_NUM_THREADS=4 "$1" "$out/test_develop" "$out/develop_arm.bin" "$2")
