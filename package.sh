#!/bin/sh
set -eu
cd "$(dirname "$0")"
name="LumenDesk_0.4.0"
out="$(cd .. && pwd)/$name.zip"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

# Explicit allowlist: sources, native build inputs, prebuilt library, original
# tables, docs, tests and benchmark. Anything not listed here is not shipped.
mkdir -p "$tmp/CoreDesk"
for f in *.py *.sh *.md *.qss requirements.txt Tests_0.4.0.txt Test_chart.png \
         Gold200_Physical_Preview.cube Gold200_Results.csv Delta100_study.cube recipes/*.lrecipe \
         Portrait160.cube Night500T.cube Slide100.cube MonoFine100.cube MonoCine250.cube Expired400.cube Reel8.cube \
         native/CMakeLists.txt native/*.cpp native/*.h native/*.inc native/*.comp native/*.cmake run.bat bin/liblumencore.so; do
    [ -e "$f" ] || { echo "missing $f" >&2; exit 1; }
    mkdir -p "$tmp/CoreDesk/$(dirname "$f")"
    cp -p "$f" "$tmp/CoreDesk/$f"
done

rm -f "$out"
(cd "$tmp" && zip -qr "$out" CoreDesk)
echo "wrote $out"
unzip -l "$out" | tail -3
