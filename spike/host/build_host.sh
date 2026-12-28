#!/bin/bash
# build_host.sh — Linux/g++ host baseline build for the A30 port (gate G0).
# Mirrors upstream build_mac.sh step for step (upstream stays read-only); every
# deviation is listed here and in spike/host/REPORT.md:
#   1. CC=g++ instead of clang++ (clang++ is absent on this host).
#   2. -I spike/host/shim supplies the macOS-only <malloc/malloc.h> that
#      tests/hm.cpp includes (glibc has no malloc zones; see the shim header).
#   3. tests/hm.cpp is compiled from a generated copy, build/obj/hm_linux.cpp,
#      with exactly three surgical edits (asserted; diff kept in build/hm_linux.diff):
#      a. its strictFpu() contains ARM64-only inline asm (mrs/msr fpcr), which the
#         x86-64 assembler rejects (verified 2026-12-25). The copy wraps those two
#         asm statements in an __aarch64__/__arm__ guard; strictFpu is only reached
#         with --strict, which no baseline check passes.
#      b. #include "thumbs.h" becomes #include "../tests/thumbs.h", since the copy
#         no longer sits in tests/ (quoted includes resolve against the file's dir).
#      c. #include <algorithm> is added: tests/hm.cpp calls std::find relying on
#         libc++'s transitive include, which libstdc++ 13 does not provide.
#      Compile flags stay byte-identical to build_mac.sh plus the shim -I.
#   4. Export runs python3 with PYTHONPATH=spike/pylibs (numpy, PIL) instead of
#      ../class09-psp/.venv/bin/python, which does not exist on this host.
#   5. No SDL2 (sdl2-config absent): headless build without -DHM_SDL — the same
#      branch build_mac.sh takes when sdl2-config is missing.
# Usage: spike/host/build_host.sh [gmx project]   (default data/gmx; runs from upstream/hotline-psp)
# Env:   JOBS=parallel compiles (default 8; upstream build_mac.sh defaults to 6)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"            # spike/host
ROOT="$(cd "$HERE/../.." && pwd)"                # repo root
cd "$ROOT/upstream/hotline-psp"
SHIM="$HERE/shim"
PYLIBS="$ROOT/spike/pylibs"
mkdir -p build/obj
S="${1:-data/gmx}"
secs() { awk -v a="$1" -v b="$2" 'BEGIN{printf "%.3f s", b-a}'; }

# 1. translate the GameMaker project to C++ (same command as build_mac.sh)
t0=$(date +%s.%N)
python3 tools/gml2cpp.py "$S" build/gen > build/translate.log
t1=$(date +%s.%N)
head -1 build/translate.log
echo "--- translate: $(secs $t0 $t1)"

# 2. export the asset pack (freshness guard as in build_mac.sh; first run always exports)
if [ data/pack/meta.bin -nt tools/export_pack.py ] && [ data/pack/meta.bin -nt tools/psp_art.py ]; then
  echo "export: data/pack up to date (delete data/pack/meta.bin to force)"
else
  t0=$(date +%s.%N)
  PYTHONPATH="$PYLIBS" python3 tools/export_pack.py "$S" data/pack
  t1=$(date +%s.%N)
  echo "--- export: $(secs $t0 $t1)"
fi
ls -l data/pack/*.bin 2>/dev/null || true

# 3. compile: same flags as build_mac.sh plus the malloc shim include path
export F="-std=c++17 -O2 -w -ffp-contract=off -Iruntime -Ibuild/gen -I$SHIM"
export CC=g++ OUT=build/obj
. ./one.sh
# generated copy of tests/hm.cpp for out-of-tree compiling (deviation 3):
#   a. strictFpu()'s ARM64-only fpcr asm wrapped in an __aarch64__/__arm__ guard.
#   b. #include "thumbs.h" -> #include "../tests/thumbs.h" (copy lives in build/obj).
#   c. #include <algorithm> added after #include <csignal>: tests/hm.cpp calls
#      std::find (bot()) relying on libc++'s transitive include; libstdc++ 13 does
#      not provide it there (verified: "no matching function for call to find").
python3 - <<'EOF'
src, dst = 'tests/hm.cpp', 'build/obj/hm_linux.cpp'
s = open(src).read()
old = 'static void strictFpu() { signal(SIGILL, trapped); signal(SIGFPE, trapped); uint64_t r; asm volatile("mrs %0, fpcr" : "=r"(r)); r |= 7 << 8; asm volatile("msr fpcr, %0" : : "r"(r)); }'
new = '''static void strictFpu() { signal(SIGILL, trapped); signal(SIGFPE, trapped);
#if defined(__aarch64__) || defined(__arm__)
  uint64_t r; asm volatile("mrs %0, fpcr" : "=r"(r)); r |= 7 << 8; asm volatile("msr fpcr, %0" : : "r"(r));
#endif
}'''
assert s.count(old) == 1, 'strictFpu line not found verbatim in tests/hm.cpp - upstream changed, review the guard before building'
s = s.replace(old, new)
old2 = '#include "thumbs.h"'
assert s.count(old2) == 1, 'thumbs.h include not found verbatim in tests/hm.cpp - review before building'
s = s.replace(old2, '#include "../tests/thumbs.h"')
old3 = '#include <csignal>'
assert s.count(old3) == 1, 'csignal include not found verbatim in tests/hm.cpp - review before building'
s = s.replace(old3, '#include <csignal>\n#include <algorithm>')
open(dst, 'w').write(s)
print('hm_linux.cpp generated: fpcr asm guarded, thumbs.h path fixed, <algorithm> added; nothing else changed')
EOF
diff -u tests/hm.cpp build/obj/hm_linux.cpp > build/hm_linux.diff || true   # diff exits 1 when files differ: expected
echo "--- diff tests/hm.cpp -> build/obj/hm_linux.cpp:"; cat build/hm_linux.diff
t0=$(date +%s.%N)
printf '%s\n' build/gen/*.cpp runtime/*.cpp build/obj/hm_linux.cpp | xargs -P ${JOBS:-8} -n 1 bash -c 'cc1 "$0" $OUT/$(basename "$0" .cpp).o'
t1=$(date +%s.%N)
echo "--- compile: $(secs $t0 $t1) ($(ls build/gen/*.cpp runtime/*.cpp build/obj/hm_linux.cpp | wc -l) sources, JOBS=${JOBS:-8})"

# 4. link (build_mac.sh links clang++ $O $L -lz; no SDL2 here so $L is empty)
O=$(ls build/gen/*.cpp runtime/*.cpp build/obj/hm_linux.cpp | sed 's/.*\//build\/obj\//;s/cpp$/o/')
t0=$(date +%s.%N)
g++ $O -lz -o build/hm
t1=$(date +%s.%N)
echo "--- link: $(secs $t0 $t1)"
echo "built build/hm"
