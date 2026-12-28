#!/bin/bash
# check_equiv_linux.sh — Linux/g++ adaptation of upstream check_translation.sh (optional G0 check).
# Question it answers: does the translated C++ agree with an independent GML interpreter on
# every seeded random run? Mirrors check_translation.sh; deviations (all forced by the host):
#   1. g++ instead of clang++ (absent).
#   2. Shared library built with -fPIC (required on Linux; macOS defaults to PIC) and named
#      build/libfmath.so, plus a symlink build/libfmath.dylib, because tools/equiv.py line 64
#      hardcodes ../build/libfmath.dylib and upstream tools are read-only. dlopen() does not
#      care about the extension; the .so is a normal ELF shared object.
#   3. Same UBSan flags — g++ 13 accepts them verbatim (verified 2026-12-25).
# Usage: spike/host/check_equiv_linux.sh [gmx project] [seeds]   (defaults: data/gmx, 8)
# Note:  re-runs gml2cpp.py with --tests, which regenerates build/gen; afterwards re-run
#        build_host.sh (incremental) to bring build/hm back in sync.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
cd "$ROOT/upstream/hotline-psp"
O=build/obj_test; mkdir -p $O
g++ -fPIC -O1 -ffp-contract=off -shared runtime/fmath.cpp -o build/libfmath.so
ln -sf libfmath.so build/libfmath.dylib
python3 tools/gml2cpp.py "${1:-data/gmx}" build/gen --tests > build/translate.log
head -1 build/translate.log
export O F='-std=c++17 -O1 -w -fsanitize=undefined -fno-sanitize-recover=bounds,null,alignment -fno-sanitize=float-cast-overflow,shift,vptr -ffp-contract=off -Iruntime -Ibuild/gen -Itests -include tests/tick.h'
export CC=g++ OUT=$O; . ./one.sh
t0=$(date +%s.%N)
ls build/gen/g*.cpp build/gen/tables.cpp build/equiv_gen.cpp runtime/core.cpp runtime/fmath.cpp tests/equiv.cpp | xargs -P ${JOBS:-8} -n 1 bash -c 'cc1 "$0" $OUT/$(basename "$0" .cpp).o'
t1=$(date +%s.%N); echo "--- equiv compile: $(awk -v a=$t0 -v b=$t1 'BEGIN{printf "%.1f", b-a}')s"
g++ -fsanitize=undefined $O/*.o -o build/equiv
JOBS=${JOBS:-8} python3 tools/equiv.py "${1:-data/gmx}" build/gen build/equiv "${2:-8}"
