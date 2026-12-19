#!/bin/sh
set -eu
cd "$(dirname "$0")"
export QT_QPA_PLATFORM=offscreen
for t in test_*.py; do
    echo "Running $t"
    sh ./python.sh "$t"
done
