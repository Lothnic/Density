#!/bin/bash
# Package Density as an AppImage for Linux x86-64 that also starts on older distributions.
#
# Everything is compiled inside an unpacked Ubuntu 22.04 (bubblewrap; no root, no containers), so that glibc 2.35 and the libstdc++ of
# GCC 12 are enough. The libraries that system has too old, or only together with FFmpeg, GDAL and the like, are built from source with
# just the picture formats of latent/photo.cpp. Downloads are checked against the sums below; apt checks its own.
#
#   GODOT      Godot 4.8 with its Linux export template (default: godot)
#   WORK       downloads, the old system and all that is built, 5 GB (default: build/appimage-work); a second run goes on from there
#   OUT        where the AppImage goes (default: build/appimage)
#   JOBS       compilers at a time (default 4)
#   SNAPSHOT   build this copy of the source instead of the files here
# Needs bwrap, curl, mksquashfs, readelf, objdump and, the first time, the network.
set -euo pipefail
umask 022
llvm=21

# name  version  sha256  address
sources='
base       22.04.5     242cd8898b33ea806ef5f13b1076ed7c76f9f989d18384452f7166692438ff1a https://cdimage.ubuntu.com/ubuntu-base/releases/22.04/release/ubuntu-base-22.04.5-base-amd64.tar.gz
llvm.asc   2013        8b2a587ffd672c4687e7581dad4b2f6c1bb2ad6b480cd9771ba2ff48e0b8c75d https://apt.llvm.org/llvm-snapshot.gpg.key
runtime    20251108    2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
runtime.license 20251108 aa154fc9070614bbe7921f89db11efd1dba7a1f3a41685958110e2230f9c0ca1 https://raw.githubusercontent.com/AppImage/type2-runtime/20251108/LICENSE
cmake      3.31.10     - https://github.com/Kitware/CMake/releases/download/v3.31.10/cmake-3.31.10-linux-x86_64.tar.gz
zlib       1.4         02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584 https://zlib.net/zlib-1.4.tar.gz
zstd       1.6.0       289bb207935e5b4f241239f9832e665fa6b9636c3f87f479e125371e13842b8e https://github.com/meta/zstd/archive/refs/tags/v1.6.0.tar.gz
jpeg       3.2.2       6d47c2b56790451c118a7a5d6a905c7a0f0ca51ba7adeaf5321f576d95ed385a https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.2/libjpeg-turbo-3.2.2.tar.gz
png        1.6.59      d80dd2a38a37f803cb9b6ac7b14bd6e74ddc3b654780a8380bdf93523fdb4389 https://downloads.sourceforge.net/project/libpng/libpng16/1.6.59/libpng-1.6.59.tar.xz
webp       1.6.0       e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564 https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz
tiff       4.7.2       672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a https://download.osgeo.org/libtiff/tiff-4.7.2.tar.gz
openjpeg   2.5.4       a695fbe19c0165f295a8531b1e4e855cd94d0875d2f88ec4b61080677e27188a https://github.com/uclouvain/openjpeg/archive/refs/tags/v2.5.4.tar.gz
lcms       2.20        18ff5504fa9cc8a2b1f3591180d90ead16c8a2ea78e530523b46eab70e1ca6b9 https://downloads.sourceforge.net/project/lcms/lcms/2.20/lcms2-2.20.tar.gz
dav1d      1.5.5       afc5378daba30eafd11d7b4f0ec863270d7b175f38393a2e1e0ff76f3a45c8b9 https://code.videolan.org/videolan/dav1d/-/archive/1.5.5/dav1d-1.5.5.tar.bz2
libde265   1.1.3       554228bd17788c99a7e63b37ab5634722190e6e2bf60c1dcb01cef328e133905 https://github.com/strukturag/libde265/releases/download/v1.1.3/libde265-1.1.3.tar.gz
libheif    1.23.7      f7483e818503ea6224c8863e4a56ac02c7089021a98472c811c12aa19faf2475 https://github.com/strukturag/libheif/releases/download/v1.23.7/libheif-1.23.7.tar.gz
imath      3.2.3       e10c12b3f21f45bf08e09d4215d9c7691368d747beebd840de0b6fefed2df9f8 https://github.com/AcademySoftwareFoundation/Imath/archive/refs/tags/v3.2.3.tar.gz
openexr    3.5.5       c31d62f76cec06f738d4521f4062b51977e3cf6fb2644a1d505de3d291d78e2d https://github.com/AcademySoftwareFoundation/openexr/archive/refs/tags/v3.5.5.tar.gz
libraw     0.21.5b     f60e8377dec42e50f59ed2860ba00bcb59773e04afbf7bd6bd9367ac3529e0e8 https://github.com/LibRaw/LibRaw/archive/0.21.5b.tar.gz
robinmap   1.4.0       7930dbf9634acfc02686d87f615c0f4f33135948130b8922331c16d90a03250c https://github.com/Tessil/robin-map/archive/v1.4.0.tar.gz
fmt        10.2.1      312151a2d13c8327f5c9c586ac6cf7cddc1658e8f53edae0ec56509c8fa516c9 https://github.com/fmtlib/fmt/releases/download/10.2.1/fmt-10.2.1.zip
boost      1.92.0      ea7b982002cc9dfbe59b0b217b206f470dc75f3de0bb2973d844118934d82411 https://github.com/boostorg/boost/releases/download/boost-1.92.0/boost-1.92.0-b2-nodocs.tar.xz
oiio       2.5.19.1    adb73f270f2eaae81c3c7cde311239944ae9faf6d206552da4ee12d746628b26 https://github.com/AcademySoftwareFoundation/OpenImageIO/archive/refs/tags/v2.5.19.1.tar.gz
expat      2.11.0      61e7614b602201c28a189dafee78f5bceaee192bbde46a930752ff09cf5542fa https://github.com/libexpat/libexpat/releases/download/R_2_11_0/expat-2.11.0.tar.xz
yaml       0.9.0       25cb043240f828a8c51beb830569634bc7ac603978e0f69d6b63558dadefd49a https://github.com/jbeder/yaml-cpp/archive/refs/tags/yaml-cpp-0.9.0.tar.gz
minizip    4.2.2       71af7b9799856d8b03619df3949e9c1be9703f8de0795af71399ba283cb27aac https://github.com/zlib-ng/minizip-ng/archive/refs/tags/4.2.2.tar.gz
pystring   1.2.0       020a603a757ba1e429f4b1ea6feb3afbe0fb34bcafa355032e1f1b8a0019d198 https://github.com/imageworks/pystring/archive/refs/tags/v1.2.0.tar.gz
ocio       2.6.0       784ac37bde5b9c6e5dc15f23d1235bd1452d376cdc03627d6d6dd310f375a735 https://github.com/AcademySoftwareFoundation/OpenColorIO/archive/refs/tags/v2.6.0.tar.gz
glslang    16.7.0      68b6beb0d4575fdac61b0530a46a427993543124f751fd08954048b4bf6ec04e https://github.com/KhronosGroup/glslang/archive/refs/tags/16.7.0.tar.gz
vkheaders  1.4.370.0   e5c30210ffe513138552c12f5e3cc98224c9982df6ed93a4b7c76e7a8524ac1e https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.370.0.tar.gz
vkloader   1.4.370.0   9cee8f35624609197e5d9893867bd49b6be2c527099925bf782c916883abaff3 https://github.com/KhronosGroup/Vulkan-Loader/archive/refs/tags/vulkan-sdk-1.4.370.0.tar.gz
json       3.11.3      d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
sqlite     3.46.1      77823cb110929c2bcb0f5d48e4833b5c59a8a6e40cdea3936b99e199dbbe5784 https://www.sqlite.org/2024/sqlite-amalgamation-3460100.zip
godotcpp   10.0.1      a342b531be78c49af85cbec33103c908821fb12bfff940e80bb4ea1cd57579a0 https://github.com/godotengine/godot-cpp/archive/7d69bf214ce5f4bd2a75ce9047f606bdd536e679.tar.gz
'
# In the order they need each other. OpenColorIO is only there to compile core/colour.cpp: Density uses nothing of it, and it stays out.
libraries='zlib zstd jpeg png webp tiff openjpeg lcms dav1d libde265 libheif imath openexr libraw robinmap fmt boost oiio expat yaml minizip pystring ocio glslang vkheaders vkloader'

# ---- Inside the old system -------------------------------------------------------------------------------------
if [[ ${1:-} == --inside ]]; then
    name=$2 D=/build/dl P=/build/work/prefix S=/build/work/deps
    export PATH=$P/bin:$PATH PKG_CONFIG_PATH=$P/lib/pkgconfig CMAKE_PREFIX_PATH=$P CFLAGS="-O2 -fPIC" CXXFLAGS="-O2 -fPIC" CPPFLAGS=-I$P/include
    # Static libraries go into the shared ones and stay hidden there: none of them can meet another version of itself.
    hide="-Wl,--as-needed -Wl,--exclude-libs,ALL"
    cm() {
        LDFLAGS="-L$P/lib $hide" cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$P -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBUILD_SHARED_LIBS=OFF "$@"
        ninja -C b -j"$JOBS"
        ninja -C b install
    }
    shared=-DBUILD_SHARED_LIBS=ON
    if [[ $name != density && $name != finish ]]; then
        rm -rf "/build/work/deps/${name:?}"
        mkdir -p "$S/$name"; cd "$S/$name"
        case $name in
            fmt|sqlite) unzip -q "$D/$name"; mv ./*/* . ;;
            *) tar xf "$D/$name" --strip-components 1 ;;
        esac
    fi
    case $name in
        zlib) ./configure --static --prefix=$P; make -j"$JOBS" install ;;
        zstd) cd build/cmake; cm -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_PROGRAMS=OFF ;;
        jpeg) cm -DENABLE_SHARED=OFF -DWITH_JPEG8=ON -DWITH_TOOLS=OFF -DWITH_TESTS=OFF ;;
        png) cm -DPNG_SHARED=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF ;;
        webp) cm -DWEBP_BUILD_{ANIM_UTILS,CWEBP,DWEBP,GIF2WEBP,IMG2WEBP,VWEBP,WEBPINFO,WEBPMUX,EXTRAS}=OFF ;;
        tiff) cm -Dtiff-{tools,tests,contrib,docs,opengl}=OFF -D{lzma,jbig,lerc,libdeflate,webp}=OFF ;;
        openjpeg) cm -DBUILD_CODEC=OFF ;;
        lcms) ./configure --prefix=$P --enable-static --disable-shared --without-jpeg --without-tiff; make -j"$JOBS"; make install ;;
        dav1d) meson setup b --prefix=$P --libdir=lib --buildtype=release -Ddefault_library=static -Denable_tools=false -Denable_tests=false; ninja -C b -j"$JOBS" install ;;
        libde265) cm $shared -DENABLE_{SDL,DECODER,ENCODER}=OFF ;;
        # Reads HEIC and AVIF. No encoders: x265 is GPL.
        libheif) cm $shared -DENABLE_PLUGIN_LOADING=OFF -DWITH_LIBDE265=ON -DWITH_DAV1D=ON -DWITH_{DAV1D,LIBDE265}_PLUGIN=OFF -DBUILD_{TESTING,DOCUMENTATION}=OFF \
            -DWITH_{X265,X264,KVAZAAR,AOM_DECODER,AOM_ENCODER,SvtEnc,RAV1E,OpenH264_DECODER,UVG266,VVDEC,VVENC,JPEG_DECODER,JPEG_ENCODER}=OFF \
            -DWITH_{OpenJPEG_DECODER,OpenJPEG_ENCODER,OPENJPH_ENCODER,FFMPEG_DECODER,GDK_PIXBUF,EXAMPLES,LIBSHARPYUV}=OFF ;;
        imath) cm -DBUILD_TESTING=OFF ;;
        openexr) cm -DBUILD_TESTING=OFF -DOPENEXR_BUILD_{TOOLS,EXAMPLES}=OFF -DOPENEXR_INSTALL_TOOLS=OFF ;;
        libraw) autoreconf -fi
            ./configure --prefix=$P --enable-shared --disable-static --disable-examples --disable-jasper --enable-{lcms,jpeg,zlib,openmp} LDFLAGS="-L$P/lib $hide"
            make -j"$JOBS"; make install ;;
        robinmap|vkheaders) cm ;;
        fmt) cm -DFMT_TEST=OFF -DFMT_DOC=OFF ;;
        boost) ./bootstrap.sh --with-libraries=thread,atomic,chrono,date_time,container --prefix=$P
            ./b2 -j"$JOBS" link=static variant=release threading=multi cxxflags=-fPIC cflags=-fPIC cxxstd=17 install ;;
        oiio) # libtiff's CMake files name this target without looking for it
            echo "add_library(ZSTD::ZSTD STATIC IMPORTED GLOBAL)
                set_target_properties(ZSTD::ZSTD PROPERTIES IMPORTED_LOCATION $P/lib/libzstd.a INTERFACE_INCLUDE_DIRECTORIES $P/include)" > zstd.cmake
            cm $shared -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES=$PWD/zstd.cmake -DCMAKE_CXX_STANDARD=17 -DDOWNSTREAM_CXX_STANDARD=17 -DLINKSTATIC=ON -DBoost_USE_STATIC_LIBS=ON \
                -DUSE_STD_FILESYSTEM=ON -DUSE_{PYTHON,QT,OpenColorIO,OpenCV,TBB,DCMTK,FFmpeg,GIF,LibRaw,OpenVDB,Ptex,Nuke,R3DSDK,Freetype}=OFF \
                -DOIIO_BUILD_{TOOLS,TESTS}=OFF -DBUILD_{TESTING,DOCS}=OFF -DINSTALL_{DOCS,FONTS}=OFF -DSTOP_ON_WARNING=OFF -DOIIO_DISABLE_BOOST_STACKTRACE=ON -DINTERNALIZE_FMT=ON \
                -DENABLE_{CINEON,DDS,DICOM,DPX,FFMPEG,FITS,GIF,ICO,IFF,NULL,OPENVDB,PNM,PSD,PTEX,RAW,RLA,SGI,SOFTIMAGE,TARGA,TERM,ZFILE}=OFF ;;
        expat) cm -DEXPAT_BUILD_{TOOLS,EXAMPLES,TESTS,DOCS}=OFF -DEXPAT_SHARED_LIBS=OFF ;;
        yaml) cm -DYAML_CPP_BUILD_{TOOLS,TESTS}=OFF ;;
        minizip) cm -DMZ_{BZIP2,LZMA,ZSTD,LIBCOMP,PKCRYPT,WZAES,OPENSSL,ICONV,FETCH_LIBS,PPMD,COMPAT}=OFF ;;
        pystring) cm -DBUILD_TESTING=OFF ;;
        ocio) cm $shared -DOCIO_BUILD_{APPS,TESTS,GPU_TESTS,DOCS,PYTHON,JAVA,NUKE,OPENFX}=OFF -DOCIO_INSTALL_EXT_PACKAGES=NONE ;;
        glslang) cm -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF ;;
        vkloader) cm $shared -DBUILD_TESTS=OFF -DCMAKE_INSTALL_SYSCONFDIR=/etc -DFALLBACK_CONFIG_DIRS=/etc/xdg -DFALLBACK_DATA_DIRS=/usr/local/share:/usr/share ;;
        json|sqlite|godotcpp) ;;  # compiled with Density
        density)
            export LIBRARY_PATH=$P/lib CPATH=$P/include
            make -C /build/src/engine/native -j"$JOBS" LIBS="-L$P/lib -Wl,-rpath-link,$P/lib -Wl,--as-needed -lvulkan $P/lib/libz.a -lpthread -lraw_r"
            # The repository's CMake files also look for FFmpeg. Nothing of Density uses it and no target built here does.
            mkdir -p /build/work/unused
            for m in libavcodec libavformat libavutil libavfilter libswscale libswresample libwebpmux; do
                printf 'Name: %s\nDescription: not used\nVersion: 99\n' $m > /build/work/unused/$m.pc
            done
            export PKG_CONFIG_PATH=/build/work/unused:$PKG_CONFIG_PATH
            cmake --fresh -S /build/src -B /build/work/density -G Ninja -DCMAKE_BUILD_TYPE=Release -DLUMEN_APP=OFF -DDENSITY_APP=ON -DCMAKE_SKIP_RPATH=ON \
                -DVulkan_INCLUDE_DIR=$P/include -DVulkan_LIBRARY=$P/lib/libvulkan.so -DCMAKE_{C,CXX}_FLAGS="-ffunction-sections -fdata-sections" \
                -DFETCHCONTENT_SOURCE_DIR_{JSON=$S/json,SQLITE=$S/sqlite,GODOT-CPP=$S/godotcpp} \
                -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-rpath-link,$P/lib -Wl,--as-needed -Wl,--gc-sections -Wl,-z,defs"
            ninja -C /build/work/density -j"$JOBS" density_bridge ;;
        finish)
            cd /build/src/godot/bin
            strip --strip-unneeded ./*.so* loader/*.so* density-engine
            chmod 755 ./*.so* loader/*.so* density-engine
            for f in ./*.so* density-engine; do patchelf --set-rpath '$ORIGIN' "$f"; done
            symbols() { nm -D "$1" "$2" | sed 's/.* //; s/@.*//' | LC_ALL=C sort -u; }
            used=$(LC_ALL=C comm -12 <(symbols --undefined-only libdensity.so) <(symbols --defined-only $P/lib/libOpenColorIO.so))
            [[ -z $used ]] || { echo "Density uses OpenColorIO now, so it has to be bundled: $used"; exit 1; }
            patchelf --remove-needed libOpenColorIO.so.2.6 libdensity.so ;;
    esac
    exit
fi

# ---- Outside ---------------------------------------------------------------------------------------------------
self=$(realpath "$0")
root=$(dirname "$(dirname "$self")")
godot=${GODOT:-godot}
work=${WORK:-"$root/build/appimage-work"} out=${OUT:-"$root/build/appimage"}
mkdir -p "$work"/{dl,done,log,stage,work} "$out"
work=$(realpath "$work") out=$(realpath "$out")
src=$work/src old=$work/root

while read -r name version sum url; do
    [[ -n $name ]] || continue
    [[ -e $work/done/get-$name-$version ]] && continue
    echo "fetch $name $version"
    curl -fsSL --retry 3 -o "$work/dl/$name" "$url"
    [[ $sum != - ]] || sum=$(curl -fsSL "${url%-linux*}-SHA-256.txt" | sed -n 's/^\([0-9a-f]*\) .*-linux-x86_64\.tar\.gz$/\1/p')
    echo "$sum  $work/dl/$name" | sha256sum -c --quiet
    touch "$work/done/get-$name-$version"
done <<< "$sources"

inside() {
    bwrap --unshare-user --unshare-pid --uid 0 --gid 0 --die-with-parent --bind "$old" / --proc /proc --dev /dev --tmpfs /run --ro-bind /etc/resolv.conf /etc/resolv.conf \
        --bind "$src" /build/src --bind "$work/work" /build/work --ro-bind "$work/dl" /build/dl --ro-bind "$self" /build/package.sh \
        --clearenv --setenv PATH /opt/cmake/bin:/usr/sbin:/usr/bin --setenv HOME /root --setenv LANG C.UTF-8 --setenv DEBIAN_FRONTEND noninteractive --setenv TAR_OPTIONS --no-same-owner --setenv JOBS "${JOBS:-4}" "$@"
}
logged() {  # name command...
    local log=$work/log/$1; shift
    "$@" > "$log" 2>&1 < /dev/null || { tail -30 "$log" >&2; echo "failed: $log has the rest" >&2; exit 1; }
}
rm -rf "${work:?}/src"
mkdir -p "$src"
if [[ ! -e $work/done/root ]]; then
    echo "Ubuntu 22.04"
    rm -rf "${work:?}/root"
    mkdir -p "$old"/build/{src,work,dl} "$old/opt/cmake"
    tar xzf "$work/dl/base" -C "$old" --no-same-owner
    tar xzf "$work/dl/cmake" -C "$old/opt/cmake" --strip-components 1
    rm -f "${old:?}/etc/resolv.conf"
    touch "$old/etc/resolv.conf" "$old/build/package.sh"
    echo 'APT::Sandbox::User "root"; APT::Install-Recommends "0"; Acquire::Languages "none";' > "$old/etc/apt/apt.conf.d/99box"  # one user is all there is in here
    logged apt-certificates inside sh -c 'apt-get update && apt-get install -y ca-certificates'
    install -m644 "$work/dl/llvm.asc" "$old/etc/apt/trusted.gpg.d/llvm.asc"
    echo "deb https://apt.llvm.org/jammy/ llvm-toolchain-jammy-$llvm main" > "$old/etc/apt/sources.list.d/llvm.list"
    logged apt inside sh -c "apt-get update && apt-get install -y g++ make ninja-build pkg-config python3 nasm meson unzip xz-utils bzip2 patchelf autoconf automake libtool \
        clang-$llvm libssl-dev libx11-dev libx11-xcb-dev libxcb1-dev libxrandr-dev libwayland-dev && ln -sf clang++-$llvm /usr/bin/clang++"
    touch "$work/done/root"
fi
for name in $libraries json sqlite godotcpp; do
    [[ -e $work/done/$name ]] && continue
    echo "build $name"
    logged "$name" inside bash /build/package.sh --inside "$name"
    touch "$work/done/$name"
done

echo "Density"
if [[ -n ${SNAPSHOT:-} ]]; then
    tar -C "$SNAPSHOT" --exclude=./build --exclude=./engine/build --exclude=./godot/bin --exclude=./godot/.godot -cf - . | tar -C "$src" -xf -
else  # the files of the repository as they are now, committed or not
    (cd "$root" && git ls-files -z --cached --others --exclude-standard -- . ':!mobile' | while IFS= read -r -d '' f; do [[ ! -f $f ]] || printf '%s\0' "$f"; done |
        tar --null -T - -cf -) | tar -C "$src" -xf -
fi
logged density inside bash /build/package.sh --inside density
release=$(sed -n 's/^config\/version="\([0-9.]*\)"$/\1/p' "$src/godot/project.godot")
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]

# Godot opens the bridge while it exports, so the libraries lie beside it there too.
prefix=$work/work/prefix/lib bin=$src/godot/bin
for l in libOpenImageIO.so.2.5 libOpenImageIO_Util.so.2.5 libraw_r.so.23 libheif.so.1 libde265.so.0; do cp -L "$prefix/$l" "$bin/$l"; done
cp -L "$old/usr/lib/x86_64-linux-gnu/libgomp.so.1" "$bin/"
mkdir "$bin/loader"
cp -L "$prefix/libvulkan.so.1" "$bin/loader/"
logged finish inside bash /build/package.sh --inside finish

stage=$(mktemp -d "$work/stage/XXXXXXXX")
trap 'rm -rf "${stage:?}"' EXIT
app=$stage/AppDir lib=$stage/AppDir/usr/lib/density
mkdir -p "$lib/loader" "$app"/usr/{bin,share/applications,share/icons/hicolor/{scalable,256x256}/apps,share/doc/density-darkroom}
logged import "$godot" --headless --path "$src/godot" --import
logged export "$godot" --headless --path "$src/godot" --export-release Linux "$lib/density"
cp "$bin"/lib*.so* "$lib/"
cp "$bin/loader/libvulkan.so.1" "$lib/loader/"
cmp "$bin/density-engine" "$lib/density-engine"
chmod 755 "$lib/density" "$lib/density-engine" "$lib"/lib*.so* "$lib/loader/libvulkan.so.1"
ln -s ../lib/density/density "$app/usr/bin/density"
install -m755 "$root/scripts/appimage/AppRun" "$app/AppRun"
install -m644 "$root/scripts/appimage/density-darkroom.desktop" "$app/usr/share/applications/"
ln -s usr/share/applications/density-darkroom.desktop "$app/density-darkroom.desktop"
install -m644 "$src/godot/icon.svg" "$app/usr/share/icons/hicolor/scalable/apps/density-darkroom.svg"
ln -s usr/share/icons/hicolor/scalable/apps/density-darkroom.svg "$app/density-darkroom.svg"
cat > "$stage/icon.gd" <<'GD'
extends SceneTree
func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	var picture := Image.new()
	var text := FileAccess.get_file_as_string(args[0])
	picture.load_svg_from_string(text, 1.0)
	picture.load_svg_from_string(text, 256.0 / picture.get_width())
	quit(picture.save_png(args[1]))
GD
png=$app/usr/share/icons/hicolor/256x256/apps/density-darkroom.png
logged icon "$godot" --headless --path "$src/godot" --script "$stage/icon.gd" -- "$src/godot/icon.svg" "$png"
test -s "$png"
ln -s usr/share/icons/hicolor/256x256/apps/density-darkroom.png "$app/.DirIcon"

# Notices: Godot's own, and those of everything that was compiled in or lies beside it.
notices=$app/usr/share/doc/density-darkroom/NOTICES.txt deps=$work/work/deps
logged notices "$godot" --headless --path "$src/godot" --script "$src/scripts/godot_notices.gd" -- "$notices"
test -s "$notices"
notice() {  # name files...
    local name=$1 f; shift
    for f; do test -s "$f"; printf '\n\n---- %s: %s ----\n\n' "$name" "$(basename "$f")"; cat "$f"; done
}
{
    printf '\n\n==== Libraries of this AppImage ====\n\n'
    echo 'libraw_r, libheif, libde265 and libgomp are separate files in usr/lib/density. To use changed versions of them, unpack the AppImage with'
    echo '--appimage-extract, replace the files and start AppRun. LibRaw is used under the GNU LGPL 2.1, libheif and libde265 under the GNU LGPL 3.'
    printf 'They are unchanged. Their source, and that of the others, is at these addresses:\n\n'
    while read -r name version _ url; do case $name in ''|base|llvm.asc|runtime.license|cmake|glslang|vkheaders|ocio|expat|yaml|minizip|pystring) ;; *) echo "$name $version  $url" ;; esac; done <<< "$sources"
    echo "libgomp $(sed -n '/^Package: libgomp1$/,/^$/s/^Version: //p' "$old/var/lib/dpkg/status")  http://archive.ubuntu.com/ubuntu/pool/main/g/gcc-12/"
    notice godot-cpp "$deps/godotcpp/LICENSE.md"
    notice 'Fonts of Density' "$src/godot/fonts/OFL.txt"
    notice OpenImageIO "$deps"/oiio/{LICENSE.md,THIRD-PARTY.md}
    notice LibRaw "$deps"/libraw/{COPYRIGHT,LICENSE.LGPL}
    notice libheif "$deps/libheif/COPYING"
    notice libde265 "$deps/libde265/COPYING"
    notice dav1d "$deps/dav1d/COPYING"
    notice libjpeg-turbo "$deps"/jpeg/{LICENSE.md,README.ijg}
    notice libpng "$deps/png/LICENSE"
    notice libtiff "$deps/tiff/LICENSE.md"
    notice libwebp "$deps"/webp/{COPYING,PATENTS}
    notice OpenJPEG "$deps/openjpeg/LICENSE"
    notice OpenEXR "$deps/openexr/LICENSE.md"
    notice libdeflate "$deps/openexr/external/deflate/COPYING"
    notice OpenJPH "$deps/openexr/external/OpenJPH/LICENSE"
    notice Imath "$deps/imath/LICENSE.md"
    notice 'Little CMS' "$deps/lcms/LICENSE"
    notice zlib "$deps/zlib/LICENSE"
    notice zstd "$deps/zstd/LICENSE"
    notice Boost "$deps/boost/LICENSE_1_0.txt"
    notice fmt "$deps/fmt/LICENSE"
    notice robin-map "$deps/robinmap/LICENSE"
    notice 'JSON for Modern C++' "$deps/json/LICENSE.MIT"
    notice 'Vulkan loader' "$deps/vkloader/LICENSE.txt"
    notice 'libgomp (GNU GPL 3 with the GCC Runtime Library Exception)' "$old/usr/share/doc/gcc-12-base/copyright"
    notice 'AppImage runtime' "$work/dl/runtime.license"
    printf '\nSQLite is in the public domain.\n'
} >> "$notices"

# What it needs of the computer: nothing newer than the old system, no library but these, and no trace of the folders here.
allowed=' ld-linux-x86-64.so.2 libc.so.6 libm.so.6 libstdc++.so.6 libgcc_s.so.1 libvulkan.so.1 '
while IFS= read -r -d '' f; do
    readelf -h "$f" > /dev/null 2>&1 || continue
    for n in $(readelf -d "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do
        [[ $allowed == *" $n "* || -e $lib/$n ]] || { echo "$f needs $n" >&2; exit 1; }
    done
    for limit in GLIBC_2.35 GLIBCXX_3.4.30 CXXABI_1.3.13; do
        most=$(objdump -T "$f" | grep -oE "\b${limit%%_*}_[0-9.]+" | sort -Vu | tail -1 || true)
        [[ $(printf '%s\n' "$most" "$limit" | sort -V | tail -1) == "$limit" ]] || { echo "$f needs $most" >&2; exit 1; }
        printf '%-28s %s\n' "$(basename "$f")" "${most:--}"
    done
done < <(find "$app" -type f -print0) > "$work/log/symbols"
# (Godot's own template has folders of the machine at GitHub that built it, /home/runner.)
if grep -rlaF -e "$HOME" -e "$root" -e "$work" "$app" >&2; then echo 'These have a folder of this computer in them.' >&2; exit 1; fi

mksquashfs "$app" "$stage/image" -all-root -noappend -comp zstd -Xcompression-level 19 -no-xattrs -quiet -no-progress
cat "$work/dl/runtime" "$stage/image" > "$stage/whole"
chmod 755 "$stage/whole"
mkdir "$stage/tmp"
TMPDIR=$stage/tmp APPIMAGE_EXTRACT_AND_RUN=1 "$stage/whole" --headless --version  # this runtime leaves what it unpacked (type2-runtime issue 166)
image=$out/Density-$release-x86_64.AppImage
mv -f "$stage/whole" "$image"
(cd "$out" && sha256sum "$(basename "$image")" > SHA256SUMS && sha256sum -c SHA256SUMS)
