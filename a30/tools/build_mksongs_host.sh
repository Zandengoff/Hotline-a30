#!/bin/sh
# Build the host x86_64 OGG sample counter bundled as .tools/mksongs-host.
# usage: sh a30/tools/build_mksongs_host.sh [output-path]
# Needs gcc, g++ and patch. The bundled stb_vorbis.c is patched in a temp copy
# (see spike/a30/third_party/README.md).
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../.." && pwd)"
OUT="${1:-$ROOT/spike/a30/bin/mksongs-host}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/hm-stb.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT HUP INT TERM
cp "$ROOT/spike/a30/third_party/stb_vorbis.c" "$WORK/stb_vorbis.c"
(cd "$WORK" && patch -p1 < "$ROOT/spike/a30/third_party/stb_vorbis-granulepos-neg1.patch" >/dev/null)
gcc -O2 -I "$ROOT/spike/a30/third_party" -c "$WORK/stb_vorbis.c" -o "$WORK/stb_vorbis.o"
mkdir -p "$(dirname -- "$OUT")"
g++ -O2 -I "$ROOT/spike/a30/third_party" "$ROOT/spike/a30/tools/mksongs.cpp" \
  "$WORK/stb_vorbis.o" -o "$OUT" -lm
echo "built $OUT"
