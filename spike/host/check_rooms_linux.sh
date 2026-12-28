#!/bin/bash
# check_rooms_linux.sh — Linux/bash equivalent of upstream check_rooms.sh (zsh) for gate G0.
# Upstream check_rooms.sh reads build/run/roomlist.txt plus one script per room, but no
# script in the repo generates either (verified by grep over the whole tree). This script
# generates both, mirroring the upstream intent: run every room headless for ~300 steps
# (--fast), then list crashes (non-zero exits), warnings, and the room/warning summary.
# Differences from upstream: bash + xargs instead of zsh; room list and per-room scripts
# generated here (upstream's roomlist.txt and the per-room scripts are not in the repo);
# the per-room goto is delayed to step 60 (a step-0 jump segfaults 21 state-dependent
# rooms — see the comment below and spike/host/REPORT.md); JOBS defaults to 8 (upstream 4).
# Usage: spike/host/check_rooms_linux.sh   (needs build/hm: run spike/host/build_host.sh first)
set -e
cd "$(dirname "$0")/../../upstream/hotline-psp"
out=build/run/rooms; mkdir -p "$out"
# 1. room list: "<name> <source file>" per room. First field is the room name, exactly the
#    field upstream's `sed 's/ .*//'` would keep. Source = data/gmx/rooms/*.room.gmx, the
#    same files tools/project.py scans for p.res['room'].
for f in data/gmx/rooms/*.room.gmx; do r=$(basename "$f" .room.gmx); echo "$r $f"; done | sort -u > build/run/roomlist.txt
# 2. one short script per room: ~300 steps inside the room, then report memory.
#    The goto is delayed to step 60 on purpose: jumping at step 0 segfaults in 21
#    state-dependent rooms (rmSequence*, rmMCSequence*, rmPause, rmRewind, rmUnlock,
#    rmHospital*), because the first steps of the title room set up state those rooms
#    read; at step 60 all 159 rooms run clean (verified 2026-12-25, see REPORT.md).
#    (Same shape as the recorded test scripts in tests/scripts/, e.g. "60 goto rmSequence1".)
cut -d' ' -f1 build/run/roomlist.txt | while read -r r; do printf '60 goto %s\n360 info\n' "$r" > "$out/$r.txt"; done
# 3. run every room, in parallel, headless. Log and result file per room, as upstream.
run() { build/hm data/pack --fast --script "$2/$1.txt" --out "$2" > "$2/$1.log" 2>&1; echo "$1 exit $?"; }
export -f run
cut -d' ' -f1 build/run/roomlist.txt | xargs -P ${JOBS:-8} -I{} bash -c 'run "$1" "$2"' _ {} "$out" > "$out/result.txt"
echo "$(wc -l < "$out/result.txt") rooms, $(grep -vc 'exit 0$' "$out/result.txt") failed"
grep -v 'exit 0$' "$out/result.txt" || true
grep -h '\[warn\]' "$out"/*.log 2>/dev/null | sed 's|.*/rooms/||' | sort | uniq -c || true
