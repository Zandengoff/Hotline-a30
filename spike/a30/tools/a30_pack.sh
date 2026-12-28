#!/bin/sh
# a30_pack.sh -- build the Miyoo A30 game pack + GLES2 atlas from a HotlineMiami.gmx project.
#
#   usage: spike/a30/tools/a30_pack.sh <gmx-dir> <out-dir> [gfx.bin] [--drop-pix]
#
#   <gmx-dir>   a HotlineMiami.gmx project folder (Pi0h1/HotlineMiami.gmx @ d7dc510 layout:
#               HotlineMiami.project.gmx + objects/ scripts/ sprites/ rooms/ fonts/ sound/ ...).
#               Read-only input: the player's own .gmx copy, or the vendored upstream/hotline-psp/data/gmx.
#   <out-dir>   created; receives meta.bin, rooms.bin and pix.bin (137.5 MB intermediate).
#   [gfx.bin]   GLES2 atlas path (default <out-dir>/gfx.bin).
#   --drop-pix  delete <out-dir>/pix.bin afterwards: hotel-a30 (GLES2) does not read it; keep it
#               only for hotel-bench / the host gfx_soft build (build/hm <pack> ...).
#
# What runs (host PC, needs python3 + numpy + PIL -- spike/pylibs is appended to PYTHONPATH):
#   1. spike/a30/export_pack_a30.py <gmx> <out>   = upstream tools/export_pack.py with spike/a30/a30_art.py:
#        A/B/X/Y prompt badges, L1/R1 shoulders, same generic D-pad/stick icons; title logo unchanged.
#        (uses upstream/hotline-psp/tools for `project`/`gml`, read-only; override with HOTLINE_TOOLS=dir)
#   2. spike/gl/export_gles.py <out> [gfx.bin]    = the GLES2 texture atlas (31 pages, 73.6 MB) from the pack.
#
# For the device kit copy <out>/meta.bin, <out>/rooms.bin and the atlas (data/gfx.bin); pix.bin is not needed.
# Music is separate (spike/a30/tools/mksongs.cpp -> data/music/songs.txt) and SFX via
# upstream tools/sounds.py (.gmx/sound/audio/*.wav -> sound.z).
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../../.." && pwd)"
[ $# -ge 2 ] || { sed -n '2,22p' "$0"; exit 2; }
GMX="$1"; OUT="$2"; shift 2
GFX="$OUT/gfx.bin"; DROP=0
for a in "$@"; do
    case "$a" in
        --drop-pix) DROP=1 ;;
        --*) echo "unknown option: $a"; exit 2 ;;
        *) GFX="$a" ;;
    esac
done
[ -d "$GMX" ] || { echo "no such gmx dir: $GMX"; exit 1; }
mkdir -p "$OUT"
export PYTHONPATH="$ROOT/spike/pylibs${PYTHONPATH:+:$PYTHONPATH}"
echo "== 1/2 A30 pack (a30_art prompt glyphs) -> $OUT =="
python3 "$ROOT/spike/a30/export_pack_a30.py" "$GMX" "$OUT"
echo "== 2/2 GLES2 atlas -> $GFX =="
python3 "$ROOT/spike/gl/export_gles.py" "$OUT" "$GFX"
if [ "$DROP" = 1 ]; then
    rm -f "$OUT/pix.bin"
    echo "A30 pack ready: $OUT/meta.bin $OUT/rooms.bin $GFX (pix.bin dropped)"
else
    echo "A30 pack ready: $OUT/meta.bin $OUT/rooms.bin $OUT/pix.bin $GFX"
fi
