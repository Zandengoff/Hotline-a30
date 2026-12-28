#!/bin/sh
# build_host_gles.sh — HOST (x86) test build of the GLES2 backend on Mesa EGL
# surfaceless (llvmpipe). Not part of any device artifact: it compiles the
# real runtime + generated game code + spike/gl/gfx_gles.cpp + a small script
# harness (spike/gl/tools/host_gles_main.cpp) so the renderer can be exercised
# and picture-compared against gfx_soft (upstream build/hm) offline.
#
#   outputs: spike/gl/build/host_gles
#            spike/gl/build/testdata/{meta.bin,rooms.bin,gfx.bin} (symlinks)
#
# Needs: host g++, Mesa libEGL.so.1/libGLESv2.so.2, zlib; GLES2/EGL headers from
# $A30BUILD/include (generic Khronos headers).
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../.." && pwd)"
UP="$ROOT/upstream/hotline-psp"
A30BUILD="${A30BUILD:-$HOME/a30build}"
OUT="$HERE/build"
mkdir -p "$OUT/obj" "$OUT/testdata"
# data dir for the harness: the A30 pack (a30_art prompt glyphs) when present, else the G0 pack;
# gfx.bin is always the atlas built from whichever pack is selected (spike/gl/data/gfx.bin).
if [ -f "$ROOT/spike/a30/data-pack-a30/meta.bin" ]; then PACK="$ROOT/spike/a30/data-pack-a30"; else PACK="$UP/data/pack"; fi
ln -sf "$PACK/meta.bin" "$OUT/testdata/meta.bin"
ln -sf "$PACK/rooms.bin" "$OUT/testdata/rooms.bin"
ln -sf "$HERE/data/gfx.bin" "$OUT/testdata/gfx.bin"
F="-std=c++17 -O2 -w -ffp-contract=off -DHM_GLES_NO_SDL -I$UP/runtime -I$UP/build/gen -I$HERE -I$A30BUILD/include"
SRCS="$(ls "$UP"/build/gen/*.cpp "$UP"/runtime/*.cpp | grep -v '/gfx_soft\.cpp$') $HERE/gfx_gles.cpp $HERE/tools/host_gles_main.cpp"
echo "$SRCS" | tr ' ' '\n' | xargs -P "$(nproc)" -n 1 sh -c 'b=$(basename "$0" .cpp); g++ '"$F"' -c "$0" -o "'"$OUT"'/obj/$b.o"'
O=$(echo "$SRCS" | tr ' ' '\n' | sed 's/.*\///;s/cpp$/o/' | sed "s|^|$OUT/obj/|")
g++ $O -o "$OUT/host_gles" -L/usr/lib/x86_64-linux-gnu -l:libEGL.so.1 -l:libGLESv2.so.2 -lz -lpthread -lm
echo "built $OUT/host_gles"
