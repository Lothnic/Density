#!/bin/sh
set -eu
cd "$(dirname "$0")"
exec sh ./python.sh benchmark.py "$@"
