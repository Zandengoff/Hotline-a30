#!/bin/sh
# Prepare private Hotline Miami game data for the Miyoo A30 port from YOUR
# own HotlineMiami.gmx project folder and music OGGs. Run on a PC (x86_64
# Linux recommended; Python 3 + numpy + Pillow required).
#
#   usage: prep.sh <path-to-HotlineMiami.gmx> [music-dir] [--out DIR]
#
# Defaults: music-dir = <HotlineMiami.gmx>/datafiles
#           output    = <this package's Hotline Miami>/data
# With --out DIR the prepared data files are written directly into DIR
# (meta.bin, rooms.bin, gfx.bin, sound.z, music/); copy them to
# /mnt/SDCARD/Roms/A30PORTS/Hotline Miami/data/ afterwards.
# This wrapper lives in .tools/ next to prep.py (hidden so PyUI does not list the game folder as a menu entry). See README.md.
set -eu
SELF_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
if [ ! -f "$SELF_DIR/prep.py" ]; then
	echo "prep.sh: missing $SELF_DIR/prep.py (extract the whole Hotline Miami folder)" >&2
	exit 1
fi
exec python3 "$SELF_DIR/prep.py" "$@"
