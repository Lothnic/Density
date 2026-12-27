#!/bin/bash
# What the Windows build needs besides Clang and mingw-w64's binutils, put into $DENSITY_WINDOWS (3 GB): msys/, packages of
# MSYS2's UCRT64 (packages.txt, by checksum), and own/, four libraries built here. MSYS2's versions of these bring GPL parts
# (x264, x265 and FFmpeg behind OpenImageIO and libheif, jbigkit behind libtiff), and its LibRaw is another one than Linux has.
# Files that are already there are kept. Nothing is installed on this computer.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${DENSITY_WINDOWS:?a folder for it}"; export DENSITY_WINDOWS
jobs=${JOBS:-4} own=$DENSITY_WINDOWS/own msys=$DENSITY_WINDOWS/msys dl=$DENSITY_WINDOWS/dl src=$DENSITY_WINDOWS/src out=$DENSITY_WINDOWS/out
export CFLAGS="-ffile-prefix-map=$src=." CXXFLAGS="-ffile-prefix-map=$src=."
mkdir -p "$own/lib/pkgconfig" "$msys" "$dl" "$src" "$out"

take() {  # take SHA256 FILE URL
  [[ -f $dl/$2 ]] || { curl -fsSL -o "$dl/$2.part" "$3"; mv "$dl/$2.part" "$dl/$2"; }
  echo "$1  $dl/$2" | sha256sum --quiet -c
}
if [[ ! -f $msys/done ]] || ! cmp -s "$msys/done" "$here/packages.txt"; then
  rm -rf "$msys"; mkdir "$msys"
  while read -r sum file; do
    take "$sum" "$file" "https://repo.msys2.org/mingw/ucrt64/$file"
    tar --zstd -xf "$dl/$file" -C "$msys" --exclude='.*'
  done < "$here/packages.txt"
  cp "$here/packages.txt" "$msys/done"
fi
unpack() {  # unpack SHA256 FILE URL: into $src/<name>
  take "$1" "$2" "$3"
  tree=$src/${2%.tar.*}
  [[ -d $tree ]] || { mkdir "$tree.part"; tar xf "$dl/$2" -C "$tree.part" --strip-components=1; mv "$tree.part" "$tree"; }
}
build() {  # build NAME OPTION...: $tree into $own
  local name=$1; shift
  cmake -S "$tree" -B "$out/$name" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$here/toolchain.cmake" \
    -DCMAKE_INSTALL_PREFIX="$own" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@"
  cmake --build "$out/$name" -j"$jobs"
  cmake --install "$out/$name"
  touch "$out/$name.done"
}

if [[ ! -f $out/raw.done ]]; then
  unpack f60e8377dec42e50f59ed2860ba00bcb59773e04afbf7bd6bd9367ac3529e0e8 LibRaw-0.21.5b.tar.gz https://github.com/LibRaw/LibRaw/archive/refs/tags/0.21.5b.tar.gz
  cat > "$tree/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.24)
project(LibRaw LANGUAGES C CXX)
find_package(OpenMP REQUIRED)
find_package(JPEG REQUIRED)
find_package(ZLIB REQUIRED)
find_library(LCMS2 lcms2 REQUIRED)
file(GLOB_RECURSE sources src/*.cpp)
list(FILTER sources EXCLUDE REGEX "_ph\\.cpp$")
add_library(raw_r SHARED ${sources})
target_include_directories(raw_r PRIVATE .)
target_compile_definitions(raw_r PRIVATE LIBRAW_BUILDLIB USE_JPEG USE_JPEG8 USE_ZLIB USE_LCMS2 LIBRAW_FORCE_OPENMP)
target_compile_options(raw_r PRIVATE -w)
target_link_libraries(raw_r PRIVATE JPEG::JPEG ZLIB::ZLIB ${LCMS2} OpenMP::OpenMP_CXX ws2_32)
install(TARGETS raw_r)
install(DIRECTORY libraw DESTINATION include)
CMAKE
  build raw
  cat > "$own/lib/pkgconfig/libraw_r.pc" <<PC
prefix=$own
Name: libraw_r
Description: LibRaw
Version: 0.21.5
Libs: -L\${prefix}/lib -lraw_r -lws2_32
Cflags: -I\${prefix}/include
PC
fi
if [[ ! -f $out/tiff.done ]]; then
  unpack b92017489bdc1db3a4c97191aa4b75366673cb746de0dce5d7a749d5954681ba tiff-4.7.1.tar.xz https://download.osgeo.org/libtiff/tiff-4.7.1.tar.xz
  build tiff -Djbig=OFF -Dlerc=OFF -Dtiff-{tools,tests,contrib,docs,cxx,opengl}=OFF
fi
if [[ ! -f $out/heif.done ]]; then
  unpack 68ac9084243004e0ef3633f184eeae85d615fe7e4444373a0a21cebccae9d12a libheif-1.20.2.tar.gz https://github.com/strukturag/libheif/releases/download/v1.20.2/libheif-1.20.2.tar.gz
  build heif -DENABLE_PLUGIN_LOADING=OFF -DBUILD_TESTING=OFF -DWITH_{EXAMPLES,GDK_PIXBUF,LIBSHARPYUV}=OFF -DWITH_LIBDE265=ON -DWITH_DAV1D=ON -DWITH_DAV1D_PLUGIN=OFF \
    -DWITH_{X265,X264,KVAZAAR,OpenH264_DECODER,AOM_DECODER,AOM_ENCODER,SvtEnc,RAV1E,OpenJPEG_ENCODER,OpenJPEG_DECODER,OPENJPH_ENCODER,FFMPEG_DECODER}=OFF
fi
if [[ ! -f $out/oiio.done ]]; then
  unpack 8e3d7473d7a42e527426c38c35187519488ea2a34e994782bd3e6504a209719f OpenImageIO-2.5.19.1.tar.gz https://github.com/AcademySoftwareFoundation/OpenImageIO/releases/download/v2.5.19.1/OpenImageIO-2.5.19.1.tar.gz
  build oiio -DSTOP_ON_WARNING=OFF -DUSE_PYTHON=OFF -DUSE_QT=OFF -DOIIO_BUILD_{TOOLS,TESTS}=OFF -DBUILD_DOCS=OFF -DINSTALL_DOCS=OFF -DBUILD_MISSING_{FMT,ROBINMAP}=OFF -DBoost_USE_STATIC_LIBS=ON \
    -DUSE_{Freetype,OpenCV,TBB,DCMTK,FFmpeg,GIF,LibRaw,OpenVDB,Ptex,R3DSDK,Nuke,BZip2}=OFF
fi
echo "Ready in $DENSITY_WINDOWS"
