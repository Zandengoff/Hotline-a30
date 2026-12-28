#!/bin/sh
# build_a30.sh — cross-build the G1 A30 scaffold through a30-toolchain:latest.
#
# The image is used READ-ONLY (COORDINATOR-PROMPT.md:45-46): nothing in
# the shared a30build root or the image changes; upstream/hotline-psp is a read-only
# input; all outputs land in spike/a30/{build,bin} (this agent's exclusive area).
#
# Outputs (spike/a30/bin/):
#   hotel-a30    full binary: SDL2 window + GLES2 renderer (spike/gl/gfx_gles.cpp,
#                G2) + GLES2 present + audio + pad + bench
#   hotel-bench  headless binary (no HM_A30_SDL, links no SDL/GLES, keeps the
#                gfx_soft reference backend): bench only, runs under
#                qemu-arm-static for the pre-device checksum smoke
#   probe_input  device input probe (DESIGN.md Q1-Q3), standalone SDL2 C
#   probe_visual visual input probe (SDL2 + SDL_ttf)
#   (mksongs-host is a HOST x86 tool, built separately — see tools/mksongs.cpp)
#
# Host step: runs spike/gl/export_gles.py to (re)build the GLES2 atlas
# spike/gl/data/gfx.bin from the G0 pack (device kit: copy it to data/gfx.bin;
# hotel-a30 no longer reads pix.bin, hotel-bench still does).
#
# Flags follow spike/g1-analysis/DESIGN.md §7.2: ARMv7 hard-float
# (toolchain-a30.cmake:28-29), -ffp-contract=off (host precedent
# build_mac.sh:6), no fast-math, -static-libstdc++ -static-libgcc with
# --gc-sections (toolchain-a30.cmake:41-44). The a30-shims.c getentropy shim is
# NOT linked: nothing here uses <random>, AM2R's equivalent build passed the
# gate without it (AM2R-A30-PORT.md:33-34, max GLIBC_2.7) — if the gate ever
# reports GLIBC_2.25 getentropy, add a30-shims.c to the link.
#
# Usage:  spike/a30/build_a30.sh          (build + in-container ELF summaries)
#         then: spike/a30/gate.sh bin/... (host-side ELF/GLIBC gate)
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../.." && pwd)"
IMAGE="${A30_IMAGE:-a30-toolchain:latest}"
A30BUILD="${A30BUILD:-$HOME/a30build}"
mkdir -p "$HERE/build" "$HERE/bin"

# ---- host step (G3): A30 pack from the vendored .gmx + A30 prompt art, then the
# GLES2 atlas. spike/a30/tools/a30_pack.sh = export_pack_a30.py (upstream
# export_pack.py with a30_art.py: A/B/X/Y badges, L1/R1 shoulders, generic
# D-pad/stick icons; title logo unchanged) + spike/gl/export_gles.py.
# Outputs: spike/a30/data-pack-a30/{meta,rooms,pix}.bin (derived; ~137 MB) and
# spike/gl/data/gfx.bin (73.6 MB). The upstream data/pack (PSP art) is left
# alone (G0 host build/hm still uses it). Deterministic: re-running gives
# byte-identical files. Device kit needs data-pack-a30/{meta,rooms}.bin +
# gfx.bin as data/{meta.bin,rooms.bin,gfx.bin}; pix.bin is not read by hotel-a30.
GMX="$ROOT/upstream/hotline-psp/data/gmx"
A30PACK="$HERE/data-pack-a30"
if [ -d "$GMX" ]; then
    echo "== export: A30 pack ($A30PACK) + GLES2 atlas (spike/gl/data/gfx.bin) =="
    sh "$HERE/tools/a30_pack.sh" "$GMX" "$A30PACK" "$ROOT/spike/gl/data/gfx.bin"
else
    echo "== export skipped: $GMX missing (vendored .gmx not present) =="
fi

docker run --rm \
    -v "$ROOT":/src:ro \
    -v "$HERE":/a30:ro \
    -v "$HERE/build":/builddir \
    -v "$HERE/bin":/bindir \
    -v "$A30BUILD":/a30build:ro \
    "$IMAGE" sh /a30/build_in_docker.sh

# Docker owns the bind-mounted trees; hand them back (run-cmake-build.sh pattern).
docker run --rm -v "$HERE/build":/builddir -v "$HERE/bin":/bindir "$IMAGE" \
    chown -R "$(id -u):$(id -g)" /builddir /bindir >/dev/null

echo
echo "== built =="
ls -l "$HERE/bin"
echo
echo "run the gate:  sh $HERE/gate.sh $HERE/bin/hotel-a30 $HERE/bin/hotel-bench $HERE/bin/probe_input $HERE/bin/probe_visual"
