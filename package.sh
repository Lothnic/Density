#!/bin/sh
set -eu
cd "$(dirname "$0")"
here="$(pwd -P)"
ver="$(cat VERSION)"
name="LumenDesk_$ver"
outdir="${OUT:-$(cd .. && pwd)}"
out="$(cd "$outdir" && pwd)/$name.zip"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

# Allowlist by pattern: sources, scripts, docs, LUTs, styles, recipes, native
# build inputs and the prebuilt library. New files matching these ship
# automatically. Builds, venvs, media, private assets and links that leave
# this folder never ship.
for f in main.py VERSION requirements.txt bin/liblumencore.so; do
    [ -e "$f" ] || { echo "missing $f" >&2; exit 1; }
done
{
    for f in *.py *.sh *.md *.cube *.qss VERSION requirements.txt Tests_*.txt \
             Test_chart.png Gold200_Results.csv lumen-desk.desktop lumen-desk.svg \
             native/CMakeLists.txt native/*.cpp native/*.h native/*.inc native/*.comp native/*.cmake run.bat \
             bin/liblumencore.so; do
        if [ -f "$f" ]; then echo "$f"; fi
    done
    for d in recipes styles; do
        if [ -d "$d" ]; then find "$d" -type f ! -path '*/__pycache__/*' ! -name '*.pyc'; fi
    done
} > "$tmp/list"

mkdir -p "$tmp/CoreDesk"
while IFS= read -r f; do
    case "$f" in *_private_assets*) echo "refusing $f" >&2; exit 1;; esac
    case "$(realpath "$f")" in "$here"/*) ;; *) echo "refusing $f: outside $here" >&2; exit 1;; esac
    mkdir -p "$tmp/CoreDesk/$(dirname "$f")"
    cp -pL "$f" "$tmp/CoreDesk/$f"
done < "$tmp/list"

rm -f "$out"
(cd "$tmp" && zip -qrX "$out" CoreDesk)
echo "wrote $out"
unzip -l "$out" | tail -1
