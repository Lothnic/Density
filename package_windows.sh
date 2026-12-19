#!/bin/sh
# Build LumenDesk_<version>_windows.zip: the package.sh allowlist plus run.bat
# and WINDOWS.txt. Python is not bundled; WINDOWS.txt explains how to drop the
# official embeddable CPython into python\. Native lib: bin/lumencore.dll if
# present, otherwise the app uses its Python render path.
set -eu
cd "$(dirname "$0")"
ver="$(cat VERSION)"
outdir="$(cd "${OUT:-..}" && pwd)"
name="LumenDesk_${ver}_windows"
out="$outdir/$name.zip"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

OUT="$tmp" sh ./package.sh >/dev/null
unzip -q "$tmp/LumenDesk_$ver.zip" -d "$tmp"
mv "$tmp/CoreDesk" "$tmp/$name"
d="$tmp/$name"
rm -f "$d/bin/liblumencore.so" "$d"/*.sh
if [ -f bin/lumencore.dll ]; then cp -p bin/lumencore.dll "$d/bin/"; fi

crlf() { sed 's/$/\r/' > "$1"; }
crlf "$d/run.bat" <<'BAT'
@echo off
setlocal
cd /d "%~dp0"
rem PYTHON overrides, then the bundled python\, then python on PATH.
set "PY=%PYTHON%"
if not defined PY if exist "%~dp0python\python.exe" set "PY=%~dp0python\python.exe"
if not defined PY set "PY=python"
if exist "%~dp0ffmpeg\ffmpeg.exe" set "PATH=%~dp0ffmpeg;%PATH%"
"%PY%" main.py %*
if errorlevel 1 pause
BAT
crlf "$d/WINDOWS.txt" <<TXT
Lumen Desk $ver for Windows (x64)

Requirements
  Python 3.14 (64-bit). Either a system install on PATH, or the official
  "Windows embeddable package (64-bit)" from python.org unzipped into python\
  next to run.bat.
  FFmpeg and FFprobe for video: on PATH, or ffmpeg.exe and ffprobe.exe in ffmpeg\.

Embeddable Python setup (once)
  1. Unzip python-3.14.x-embed-amd64.zip into python\
  2. Edit python\python314._pth: add a line with  ..  and uncomment  import site
  3. Download https://bootstrap.pypa.io/get-pip.py and run:
       python\python.exe get-pip.py
       python\python.exe -m pip install -r requirements.txt

Run
  Double-click run.bat.

Native renderer: put lumencore.dll in bin\ to use it. Without it Lumen Desk
uses its slower Python render path. Windows has not been tested.
TXT

rm -f "$out"
(cd "$tmp" && zip -qrX "$out" "$name")
echo "wrote $out"
