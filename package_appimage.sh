#!/bin/sh
# Build LumenDesk-<version>-<arch>.AppImage: the package.sh allowlist, a
# relocatable CPython with requirements.txt installed, and bin/liblumencore.so.
# Downloads go to $SCRATCH and are reused. Needs curl, unzip and network on the
# first run. FFmpeg and the Vulkan loader come from the host.
set -eu
cd "$(dirname "$0")"
ver="$(cat VERSION)"
arch="${ARCH:-x86_64}"
scratch="${SCRATCH:-${TMPDIR:-/tmp}/lumendesk-appimage}"
outdir="$(cd "${OUT:-..}" && pwd)"
# ponytail: pinned python-build-standalone release; bump PY_URL with new CPython releases.
py_url="${PY_URL:-https://github.com/astral-sh/python-build-standalone/releases/download/20261215/cpython-3.14.11%2B20261215-$arch-unknown-linux-gnu-install_only.tar.gz}"
tool_url="${APPIMAGETOOL_URL:-https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-$arch.AppImage}"

mkdir -p "$scratch"
fetch() {
    [ -s "$2" ] && return 0
    curl -fL --retry 2 -o "$2.part" "$1" || { echo "download failed: $1 (offline? place the file at $2)" >&2; exit 1; }
    mv "$2.part" "$2"
}
tool="$scratch/appimagetool-$arch.AppImage"
fetch "$tool_url" "$tool"
chmod +x "$tool"
fetch "$py_url" "$scratch/python-$arch.tar.gz"

app="$scratch/AppDir"
rm -rf "$app" "$scratch/LumenDesk_$ver.zip"
mkdir -p "$app/usr/lib"
OUT="$scratch" sh ./package.sh
unzip -q "$scratch/LumenDesk_$ver.zip" -d "$app/usr"
mv "$app/usr/CoreDesk" "$app/usr/lumendesk"
tar -xzf "$scratch/python-$arch.tar.gz" -C "$app/usr"
# The standalone interpreter is the bundled environment; a venv would pin an
# absolute host path in pyvenv.cfg and break once the image is mounted.
"$app/usr/python/bin/python3" -m pip install --no-cache-dir --disable-pip-version-check -r requirements.txt
gomp="$(ldconfig -p 2>/dev/null | awk '/libgomp\.so\.1 /{print $NF; exit}')"
if [ -n "$gomp" ]; then cp -L "$gomp" "$app/usr/lib/"; fi

cp lumen-desk.desktop lumen-desk.svg "$app/"
ln -sf lumen-desk.svg "$app/.DirIcon"
cat > "$app/AppRun" <<'RUN'
#!/bin/sh
here="$(dirname "$(readlink -f "$0")")"
export PATH="$here/usr/bin:$PATH" PYTHONDONTWRITEBYTECODE=1
export LD_LIBRARY_PATH="$here/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$here/usr/python/bin/python3" "$here/usr/lumendesk/main.py" "$@"
RUN
chmod +x "$app/AppRun"

out="$outdir/LumenDesk-$ver-$arch.AppImage"
ARCH="$arch" "$tool" --appimage-extract-and-run "$app" "$out"
echo "wrote $out"
