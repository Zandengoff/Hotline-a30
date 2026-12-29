#!/bin/sh
# Build the Hotline Miami A30 A30PORTS package (a30/dist/; includes bundled gmx/).
# Usage: sh a30/build.sh        (from anywhere; run in the repo)
# Requires python3, readelf/file, and Docker with a30-toolchain:latest for the
# read-only ARM strip step. Pins live in a30/pins.env.
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
exec python3 "$HERE/tools/build_package.py" "$@"
