#!/bin/sh
set -eu
cd "$(dirname "$0")"
py="${PYTHON:-python3}"
if [ -z "${PYTHON:-}" ] && ! "$py" -c "import PyQt5,numpy,scipy,PIL" 2>/dev/null && [ -x /usr/bin/python3 ]; then
    py=/usr/bin/python3
fi
exec "$py" "$@"
