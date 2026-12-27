#!/bin/bash
# Build Density for Windows x86-64 on Linux and pack it as a zip. Needs, besides the tools of the Linux build: Clang, binutils
# for mingw-w64, zip; $DENSITY_WINDOWS, filled by scripts/windows/libraries.sh; $GODOT, Godot 4.8; and $GODOT_TEMPLATE,
# windows_release_x86_64.exe from Godot's export templates of the same version. Everything goes to $OUT (build/windows).
set -euo pipefail
umask 022
cd "$(dirname "$0")/.."
root=$PWD
: "${DENSITY_WINDOWS:?the folder of scripts/windows/libraries.sh}" "${GODOT_TEMPLATE:?windows_release_x86_64.exe}"
export DENSITY_WINDOWS
godot=${GODOT:-godot} jobs=${JOBS:-4}
own=$DENSITY_WINDOWS/own msys=$DENSITY_WINDOWS/msys/ucrt64
version=$(sed -n 's/^config\/version="\([0-9.]*\)"$/\1/p' godot/project.godot)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
out=${OUT:-"$root/build/windows"}
mkdir -p "$out"/{engine,bin}
out=$(realpath "$out")
objdump=x86_64-w64-mingw32-objdump

# ---- the renderer: the Makefile of the Linux build with another compiler
x86_64-w64-mingw32-windres -I engine/windows engine/windows/density-engine.rc -O coff "$out/engine/manifest.o"
PKG_CONFIG_LIBDIR="$own/lib/pkgconfig" make -C engine/native -j"$jobs" B="$out/engine" \
  CXX="clang++ --target=x86_64-w64-windows-gnu --sysroot=$msys --ld-path=/usr/bin/x86_64-w64-mingw32-ld -Wno-unused-command-line-argument -I$root/engine/windows -D_FILE_OFFSET_BITS=64 -D_USE_MATH_DEFINES" \
  LIBS="$out/engine/manifest.o -L$own/lib -lvulkan-1 -lz -lraw_r -lpthread -Wl,--stack,8388608 -s" "$out/engine/density-engine"

# ---- the bridge
CXXFLAGS="-ffile-prefix-map=$root=." cmake -S . -B "$out/bridge" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$root/scripts/windows/toolchain.cmake" \
  -DLUMEN_APP=OFF -DLUMEN_DESK=OFF -DDENSITY_APP=ON -DDENSITY_BIN="$out/bin"
cmake --build "$out/bridge" --target density_bridge -j"$jobs"

# ---- the app, from a copy of the project: godot/bin and godot/.godot belong to the Linux build
rm -rf "$out/project" "$out/stage"
name="Density-$version-windows-x86_64"
app=$out/stage/$name
mkdir -p "$out/project/bin" "$app"
tar -C godot --exclude=./bin --exclude=./.godot --exclude=./bridge --exclude=./tests -cf - . | tar -C "$out/project" -xf -
cp "$out/bin/density.dll" "$out/project/bin/"
sed -i "/^\[preset.1.options\]/,\$s|^custom_template/release=.*|custom_template/release=\"$(realpath "$GODOT_TEMPLATE")\"|" "$out/project/export_presets.cfg"
# It says that there is no libdensity.so here. That one isn't needed to export for Windows.
"$godot" --headless --path "$out/project" --import
"$godot" --headless --path "$out/project" --export-release Windows "$app/Density.exe"
cmp "$out/bin/density.dll" "$app/density.dll"
cp "$out/engine/density-engine" "$app/density-engine.exe"

# ---- every library they need, and what those need. What is neither here nor a part of Windows ends the script.
windows='^(api-ms-win-.*|kernel32|ntdll|user32|gdi32|shell32|advapi32|ole32|oleaut32|combase|bcrypt|ws2_32|wsock32|msvcrt|winmm|imm32|dwmapi|dwrite|dxgi|hid|avrt|crypt32|shcore|shlwapi|iphlpapi|uiautomationcore|cfgmgr32)\.dll$'
queue=("$app/Density.exe" "$app/density.dll" "$app/density-engine.exe")
while ((${#queue[@]})); do
  file=${queue[0]} queue=("${queue[@]:1}")
  for dll in $("$objdump" -p "$file" | sed -n 's/^\s*DLL Name: //p'); do
    [[ -f $app/$dll ]] && continue
    from=$own/bin/$dll; [[ -f $from ]] || from=$msys/bin/$dll
    if [[ -f $from ]]; then cp "$from" "$app/$dll"; queue+=("$app/$dll")
    elif ! [[ ${dll,,} =~ $windows ]]; then echo "$file needs $dll, which is nowhere" >&2; exit 1; fi
  done
done
x86_64-w64-mingw32-strip --strip-unneeded "$app"/*.dll "$app/density-engine.exe"

# ---- whose work it is: Godot's own list, then each library with its terms
"$godot" --headless --path "$out/project" --script "$root/scripts/godot_notices.gd" -- "$app/NOTICES.txt"
test -s "$app/NOTICES.txt"
cat "$out/bridge/_deps/godot-cpp-src/LICENSE.md" godot/fonts/OFL.txt >> "$app/NOTICES.txt"
cat >> "$app/NOTICES.txt" <<'TEXT'


================================================================================
The libraries beside Density.exe, and those built into them
================================================================================

Those from MSYS2 are its packages, unchanged. Their source code: https://repo.msys2.org/mingw/sources/
Built for Density without changes to their code:
  LibRaw 0.21.5b      https://github.com/LibRaw/LibRaw/archive/refs/tags/0.21.5b.tar.gz
  libheif 1.20.2      https://github.com/strukturag/libheif/releases/tag/v1.20.2
  libtiff 4.7.1       https://download.osgeo.org/libtiff/tiff-4.7.1.tar.xz
  OpenImageIO 2.5.19.1  https://github.com/AcademySoftwareFoundation/OpenImageIO/releases/tag/v2.5.19.1

LibRaw, libheif and libde265 are under the GNU Lesser General Public License: you may replace libraw_r.dll, libheif.dll and
libde265-0.dll by versions of your own, and take Density apart as far as that needs it.
TEXT
terms() {  # terms NAME FILE...
  printf '\n\n================================================================================\n%s\n================================================================================\n\n' "$1"
  shift; for f in "$@"; do test -s "$f"; cat "$f"; echo; done
}
declare -A known=(
  [libraw_r]=own [libheif]=own [libtiff]=own [libOpenImageIO]=own [libOpenImageIO_Util]=own
  [libbz2-1]=bzip2 [libcrypto-4-x64]=openssl [libdav1d-7]=dav1d [libde265-0]=libde265 [libdeflate]=libdeflate [libexpat-1]=expat
  [libgcc_s_seh-1]=libgcc [libstdc++-6]=libstdc++ [libIex-3_5]=openexr [libIlmThread-3_5]=openexr [libOpenEXR-3_5]=openexr [libOpenEXRCore-3_5]=openexr
  [libImath-3_2]=imath [libjpeg-8]=libjpeg-turbo [liblcms2-2]=lcms2 [liblzma-5]=xz [libminizip-ng-1]=minizip-ng [libomp]=openmp
  [libOpenColorIO_2_6]=opencolorio [libopenjp2-7]=openjpeg [libopenjph-0.33]=openjph [libpng16-16]=libpng [libsharpyuv-0]=libwebp [libwebp-7]=libwebp
  [libwebpdemux-2]=libwebp [libsqlite3-0]=sqlite [libwinpthread-1]=libwinpthread [libyaml-cpp]=yaml-cpp [libz-1]=zlib [zlib1]=zlib [libzstd]=zstd [vulkan-1]=vulkan-loader)
declare -A files=([boost]='parts of it are built into libOpenImageIO.dll' [fmt]='built into libOpenImageIO.dll' [robin-map]='built into libOpenImageIO.dll'
  [json]='built into density.dll' [crt]='mingw-w64, built into all of them')
for dll in "$app"/*.dll; do
  dll=$(basename "$dll" .dll); [[ $dll == density ]] && continue
  pack=${known[$dll]:?"no terms are known for $dll.dll"}
  [[ $pack == own ]] || files[$pack]+="${files[$pack]:+, }$dll.dll"
done
{
  src=$DENSITY_WINDOWS/src
  terms "LibRaw  (libraw_r.dll; used under the LGPL 2.1)" "$src"/LibRaw-0.21.5b/{COPYRIGHT,LICENSE.LGPL}
  terms "libheif  (libheif.dll)" "$src/libheif-1.20.2/COPYING"
  terms "libtiff  (libtiff.dll)" "$src/tiff-4.7.1/LICENSE.md"
  terms "OpenImageIO  (libOpenImageIO.dll, libOpenImageIO_Util.dll)" "$src"/OpenImageIO-2.5.19.1/{LICENSE,THIRD-PARTY}.md
  for pack in $(printf '%s\n' "${!files[@]}" | sort); do  # without the terms of tools and plugins that are not here
    mapfile -t texts < <(find "$msys/share/licenses/$pack" -maxdepth 1 -type f ! -name 'LICENSE-fast_float' ! -name 'COPYING.*GPL*' ! -name 'README.md' | sort)
    terms "$pack  (${files[$pack]})" "${texts[@]}"
  done
} >> "$app/NOTICES.txt"

cat > "$app/README.txt" <<TEXT
Density $version for Windows, 64 bit

Unpack the whole folder and start Density.exe. Keep all files together. There is nothing to install.
Your photographs and prints are kept in Pictures\\Density.

It needs
- Windows 10 (version 1903 or newer) or Windows 11,
- a processor with AVX2: Intel Core since 2013, AMD since 2015,
- a graphics card whose driver has Vulkan 1.2 with 64-bit integers and floating point in shaders. If Density says that
  the card won't do, install the newest driver from NVIDIA, AMD or Intel first: the one from Windows Update may lack Vulkan.

Density isn't signed. The first time, Windows may say "Windows protected your PC": choose "More info", then "Run anyway".

NOTICES.txt has the terms of the free software in it.
TEXT
sed -i 's/$/\r/' "$app/README.txt" "$app/NOTICES.txt"
rm -f "$out/$name.zip"
(cd "$out/stage" && zip -9 -X -q -r "$out/$name.zip" "$name")
(cd "$out" && sha256sum "$name.zip" > SHA256SUMS && sha256sum -c SHA256SUMS)
