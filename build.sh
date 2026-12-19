#!/bin/sh
set -eu
cd "$(dirname "$0")"
cmake -S native -B build -DCMAKE_BUILD_TYPE=Release -DLUMEN_VULKAN="${LUMEN_VULKAN:-ON}"
cmake --build build --config Release -j 4
