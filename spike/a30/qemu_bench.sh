#!/bin/sh
# qemu_bench.sh — headless determinism smoke test (G1 task item 6, DESIGN.md
# §7.4): run hotel-bench (the no-SDL build) under qemu-arm-static from the
# toolchain image and replay data/replays/metro.hmr. The .hmr carries the x86
# host's checksums every 60 steps (replay.h:1-2); G0's host baseline is
# spike/host/logs/replay_metro.log: "replay: 12453 steps, 0 of 207 checksums
# differ". A matching "0 of 207" from ARM proves the engine + generated code
# are bit-identical on ARMv7 before any device time is spent.
#
# Usage: spike/a30/qemu_bench.sh [MAX_STEPS]   (MAX_STEPS for a quick smoke;
#        omit for the full 12,453-step run — slow under qemu emulation)
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../.." && pwd)"
IMAGE="${A30_IMAGE:-a30-toolchain:latest}"
[ -f "$HERE/bin/hotel-bench" ] || { echo "build first: sh $HERE/build_a30.sh"; exit 1; }
mkdir -p "$HERE/build/qemu-run"
# Container paths: the repo is mounted at /src (read-only), this script's args
# run INSIDE the image.
ARGS="--bench /src/upstream/hotline-psp/data/replays/metro.hmr /src/upstream/hotline-psp/data/pack"
[ $# -ge 1 ] && ARGS="$ARGS --max-steps $1"
echo "qemu: hotel-bench $ARGS"
docker run --rm \
    -v "$ROOT":/src:ro \
    -v "$HERE/bin":/bindir:ro \
    -v "$HERE/build/qemu-run":/run \
    -w /run \
    "$IMAGE" qemu-arm-static -L /opt/a30sysroot /bindir/hotel-bench $ARGS
# qemu ran as root; hand the log back to the invoking user.
docker run --rm -v "$HERE/build/qemu-run":/run "$IMAGE" \
    chown -R "$(id -u):$(id -g)" /run >/dev/null 2>&1 || true
echo "qemu log: $HERE/build/qemu-run/log.txt"
