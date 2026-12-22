#!/bin/sh
# Build LumenDesk-<version>-x86_64.AppImage with linuxdeploy + linuxdeploy-plugin-qt, then run it
# offscreen as a smoke test (--version, a CLI render, the QML shell loading from the bundle).
#   QT       Qt kit (default $HOME/Qt/6.12.1/gcc_64)
#   SCRATCH  downloads (reused) and the AppDir (default $TMPDIR/lumendesk-package)
#   BUILD    build directory (default build/appimage); OUT output directory (default build/)
# Needs curl and network on the first run. The Vulkan loader and GPU drivers come from the host
# (libvulkan.so.1 is excluded: the host loader matches the host drivers).
set -eu
cd "$(dirname "$0")/.."
src="$(pwd)"
qt="${QT:-$HOME/Qt/6.12.1/gcc_64}"
scratch="${SCRATCH:-${TMPDIR:-/tmp}/lumendesk-package}"
build="${BUILD:-$src/build/appimage}"
ver="$(sed -n 's/^project(lumendesk2 VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
mkdir -p "${OUT:-$src/build}" "$scratch"
out="$(cd "${OUT:-$src/build}" && pwd)/LumenDesk-$ver-x86_64.AppImage"

fetch() {
    [ -s "$2" ] && return 0
    curl -fL --retry 2 -o "$2.part" "$1" || { echo "download failed: $1 (offline? place the file at $2)" >&2; exit 1; }
    chmod +x "$2.part" && mv "$2.part" "$2"
}
# ponytail: continuous builds; pin a release tag here if a linuxdeploy update breaks the bundle.
fetch https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage \
    "$scratch/linuxdeploy-x86_64.AppImage"
fetch https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage \
    "$scratch/linuxdeploy-plugin-qt-x86_64.AppImage"

cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qt" -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$build" -j "$(nproc)"
app="$scratch/AppDir"
rm -rf "$app" "$scratch/squashfs-root"
DESTDIR="$app" cmake --install "$build"

# One image, two programs: `LumenDesk.AppImage cli ...` runs lumen-cli, anything else the app.
cat > "$scratch/AppRun" <<'RUN'
#!/bin/sh
here="$(dirname "$(readlink -f "$0")")"
if [ "${1:-}" = cli ]; then shift; exec "$here/usr/bin/lumen-cli" "$@"; fi
exec "$here/usr/bin/lumendesk" "$@"
RUN
chmod +x "$scratch/AppRun"

# FUSE-less hosts: the tools (and the image below) extract themselves instead of mounting.
export APPIMAGE_EXTRACT_AND_RUN=1 ARCH=x86_64 OUTPUT="$out" LINUXDEPLOY_OUTPUT_VERSION="$ver"
export QMAKE="$qt/bin/qmake" QML_SOURCES_PATHS="$src/app/qml" EXTRA_PLATFORM_PLUGINS="libqoffscreen.so;libqwayland.so"
export LD_LIBRARY_PATH="$qt/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
rm -f "$out"
# libqwayland.so cannot draw OpenGL without the client EGL plugin, which linuxdeploy-plugin-qt skips
# (it deploys only the shell and decoration plugins); copy it and let linuxdeploy bundle its dependencies.
mkdir -p "$app/usr/plugins/wayland-graphics-integration-client"
cp "$qt/plugins/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so" "$app/usr/plugins/wayland-graphics-integration-client/"
# Theme.qml uses QtCore.Settings. Include the plugin even if qmlimportscanner
# misses the singleton import, and have linuxdeploy resolve its Qt6QmlCore library.
mkdir -p "$app/usr/qml/QtCore"
cp -R "$qt/qml/QtCore/." "$app/usr/qml/QtCore/"
(cd "$scratch" && ./linuxdeploy-x86_64.AppImage --appdir "$app" \
    --deploy-deps-only "$app/usr/qml/QtCore/libqtqmlcoreplugin.so" \
    -e "$app/usr/bin/lumendesk" -e "$app/usr/bin/lumen-cli" \
    -d "$app/usr/share/applications/lumendesk.desktop" -i "$app/usr/share/icons/hicolor/scalable/apps/lumendesk.svg" \
    --deploy-deps-only "$app/usr/plugins/wayland-graphics-integration-client" \
    --exclude-library 'libvulkan.so*' --custom-apprun "$scratch/AppRun" --plugin qt --output appimage)
unset LD_LIBRARY_PATH QMAKE QML_SOURCES_PATHS OUTPUT

for lib in libQt6Quick libOpenImageIO libOpenColorIO libraw_r libavcodec libavformat libswscale liblcms2; do
    ls "$app/usr/lib/$lib".so* >/dev/null 2>&1 || { echo "not bundled: $lib" >&2; exit 1; }
done
[ -d "$app/usr/qml/QtQuick/Controls" ] || { echo "QML modules not bundled" >&2; exit 1; }
[ -f "$app/usr/qml/QtCore/qmldir" ] && [ -f "$app/usr/lib/libQt6QmlCore.so.6" ] || { echo "QtCore settings module missing from the bundle" >&2; exit 1; }
ls "$app"/usr/plugins/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so "$app"/usr/plugins/wayland-shell-integration/libxdg-shell.so >/dev/null \
    || { echo "Wayland plugins not bundled" >&2; exit 1; }

# Smoke test, with no host Qt on the library path.
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
"$out" --version | grep -qx "Lumen Desk $ver"
"$out" cli --version | grep -qx "lumen-cli $ver"
rm -f "$scratch/smoke.png"
"$out" cli render "$src/Test_chart.png" "$scratch/smoke.png" Stock=GOLD_200 Grain=32 Physical=1 Halation=18
[ -s "$scratch/smoke.png" ]
case "$("$out" cli --data-dir)" in "$src"*) echo "the image reads data from the source tree" >&2; exit 1 ;; esac
[ ! -e "$app/usr/lib/libvulkan.so.1" ] || { echo "libvulkan.so.1 bundled" >&2; exit 1; }
(cd "$scratch" && "$out" --appimage-extract >/dev/null)
set +e
timeout -k 2 8 "$scratch/squashfs-root/AppRun" >"$scratch/shell.log" 2>&1
rc=$?
set -e
if [ "$rc" != 124 ] || grep -Eiq "not installed|error|failed" "$scratch/shell.log"; then
    cat "$scratch/shell.log" >&2; echo "QML shell did not stay up (exit $rc)" >&2; exit 1
fi
# On a Wayland session, also open a real window with OpenGL there (offscreen above never touches it).
if [ -n "${WAYLAND_DISPLAY:-}" ]; then
    set +e
    env -u QT_QUICK_BACKEND QT_QPA_PLATFORM=wayland timeout -k 2 8 "$scratch/squashfs-root/AppRun" >"$scratch/wayland.log" 2>&1
    rc=$?
    set -e
    if [ "$rc" != 124 ] || grep -Eiq "not installed|error|failed" "$scratch/wayland.log"; then
        cat "$scratch/wayland.log" >&2; echo "Wayland window did not stay up (exit $rc)" >&2; exit 1
    fi
fi
echo "wrote $out"
