#!/bin/sh
# build_in_docker.sh — runs INSIDE a30-toolchain:latest (orchestrated by
# build_a30.sh). Mounts: /src = the hotline-a30 repo (ro), /a30 = spike/a30
# (ro), /builddir = spike/a30/build (rw), /bindir = spike/a30/bin (rw),
# /a30build = shared A30 build root (ro).
set -e
CXX=arm-linux-gnueabihf-g++
CC=arm-linux-gnueabihf-gcc

# The image ships SDL2 headers flat (/workspace/SDL2-2.26.1/include/SDL.h);
# our sources use <SDL2/SDL.h> — the AM2R a30/build.sh symlink-farm pattern.
mkdir -p /tmp/inc/SDL2
for h in /workspace/SDL2-2.26.1/include/*.h; do ln -sf "$h" /tmp/inc/SDL2/; done

ARCH="-march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard"   # toolchain-a30.cmake:28-29
# DESIGN.md §7.2: -ffp-contract=off (host precedent build_mac.sh:6), no
# fast-math, per-function/data sections so --gc-sections can drop unused code
# (toolchain-a30.cmake:41-44). -w matches the host build (build_mac.sh:6).
BASE="$ARCH -O2 -w -ffunction-sections -fdata-sections -ffp-contract=off"
INC_GEN="-I/src/upstream/hotline-psp/runtime -I/src/upstream/hotline-psp/build/gen"
INC_A30="$INC_GEN -I/a30 -I/a30/third_party -I/tmp/inc -I/a30build/include"
LDFLAGS="$ARCH -static-libstdc++ -static-libgcc -Wl,--gc-sections"
DEVL=/workspace/miyooa30/usr/miyoo/lib      # libSDL2-2.0.so.0, libz.so.1 (PaperBoat-A30-PORT.md:27)
DEVL2=/workspace/miyooa30/usr/lib           # libGLESv2.so.2, libEGL (same)
RL="-Wl,-rpath-link,$DEVL -Wl,-rpath-link,$DEVL2"

rm -rf /builddir/obj-core /builddir/obj-full /builddir/obj-head
mkdir -p /builddir/obj-core /builddir/obj-full /builddir/obj-head

echo "== compile: generated game code + runtime (shared objects; PSP-only files self-exclude via #ifdef __PSP__) =="
# Same unit list as the host build (build_mac.sh:8: build/gen/*.cpp runtime/*.cpp),
# same language flags (build_mac.sh:6), ARM codegen.
# G2 (GLES2 renderer): gfx_soft.cpp is NOT in the shared set — hotel-a30 links
# spike/gl/gfx_gles.cpp instead (obj-full); the headless hotel-bench keeps
# gfx_soft.cpp (obj-head) so its qemu replay stays the gfx_soft reference.
ls /src/upstream/hotline-psp/build/gen/*.cpp /src/upstream/hotline-psp/runtime/*.cpp | grep -v '/gfx_soft\.cpp$' | \
  xargs -P "$(nproc)" -n 1 sh -c 'b=$(basename "$0" .cpp); arm-linux-gnueabihf-g++ -std=c++17 -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -O2 -w -ffunction-sections -fdata-sections -ffp-contract=off -I/src/upstream/hotline-psp/runtime -I/src/upstream/hotline-psp/build/gen -c "$0" -o "/builddir/obj-core/$b.o"'
echo "== compile: stb_vorbis.c (vendored verbatim + local granulepos patch; C TU) =="
# The vendored .c stays byte-identical to upstream (git blob sha in
# third_party/README.md); the one-line -1-granulepos fix is applied to a /tmp
# COPY here (third_party/stb_vorbis-granulepos-neg1.patch). Without it, 12 of
# the 23 original songs (11 game-referenced) fail to open with error 39.
cp /a30/third_party/stb_vorbis.c /tmp/stb_vorbis.c
(cd /tmp && patch -p1 < /a30/third_party/stb_vorbis-granulepos-neg1.patch)
# -ffp-contract=off here too: without it GCC (which defines __ARM_FEATURE_FMA
# for -mfpu=neon-vfpv4) emitted 45 vfma.f32 in this TU — a fused/unfused mix;
# found by the objdump FMA audit. (VFMA is legal on Cortex-A7 per the DDI0463
# FPU TRM, but consistency matters and audio must not diverge either.)
$CC -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -O2 -w -ffunction-sections -fdata-sections -ffp-contract=off -c /tmp/stb_vorbis.c -o /builddir/obj-core/stb_vorbis.o

echo "== compile: a30 platform sources (full + headless variants) + GLES2 backend =="
for v in full head; do
  case $v in full) D="-DHM_A30_SDL -DHM_A30_GLES";; head) D="";; esac
  for f in /a30/a30_main.cpp /a30/a30_input.cpp /a30/a30_audio.cpp /a30/a30_extract.cpp; do
    b=$(basename "$f" .cpp)
    $CXX -std=c++17 $BASE $D $INC_A30 -pthread -c "$f" -o "/builddir/obj-$v/$b.o" &
  done
done
# hotel-bench keeps the gfx_soft reference backend (no GL needed, qemu-runnable)
$CXX -std=c++17 $BASE -I/src/upstream/hotline-psp/runtime -I/src/upstream/hotline-psp/build/gen -c /src/upstream/hotline-psp/runtime/gfx_soft.cpp -o /builddir/obj-head/gfx_soft.o &
# hotel-a30: spike/gl/gfx_gles.cpp (Mali-400 GLES2 backend; GL headers from /a30build/include, atlas reader from /src/spike/gl)
$CXX -std=c++17 $BASE -DHM_A30_SDL -DHM_A30_GLES -I/src/upstream/hotline-psp/runtime -I/src/upstream/hotline-psp/build/gen -I/src/spike/gl -I/tmp/inc -I/a30build/include -c /src/spike/gl/gfx_gles.cpp -o /builddir/obj-full/gfx_gles.o &
wait
# `wait` with no operands reports 0 even when background jobs failed (POSIX):
# check the objects actually exist before linking.
for v in full head; do
  for b in a30_main a30_input a30_audio a30_extract; do
    [ -f "/builddir/obj-$v/$b.o" ] || { echo "FAIL: compile of obj-$v/$b.o did not produce an object"; exit 1; }
  done
done
[ -f /builddir/obj-full/gfx_gles.o ] || { echo "FAIL: gfx_gles.cpp did not compile"; exit 1; }
[ -f /builddir/obj-head/gfx_soft.o ] || { echo "FAIL: gfx_soft.cpp did not compile (bench reference)"; exit 1; }

echo "== link =="
OBJ_CORE=$(ls /builddir/obj-core/*.o)
# hotel-a30: device binary. libGLESv2 by SONAME-stub name because libMali.so
# has none (a30build/README.md:106); a full path would leak /workspace into
# DT_NEEDED (verify-all.sh:86-88).
$CXX $OBJ_CORE /builddir/obj-full/*.o $LDFLAGS -o /bindir/hotel-a30 \
  -L"$DEVL" -L"$DEVL2" $RL -l:libSDL2-2.0.so.0 -l:libGLESv2.so.2 -lz -lpthread -lm -pthread
# hotel-bench: NO SDL/GLES link at all, so DT_NEEDED stays resolvable by
# qemu-arm-static -L /opt/a30sysroot (DESIGN.md §7.4).
$CXX $OBJ_CORE /builddir/obj-head/*.o $LDFLAGS -o /bindir/hotel-bench \
  -L"$DEVL" -Wl,-rpath-link,"$DEVL" -lz -lpthread -lm -pthread

echo "== link: probe_input (standalone C, SDL2 only) =="
$CC -O2 -w -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -static-libgcc -I/tmp/inc -c /a30/probe_input.c -o /tmp/probe_input.o
$CC /tmp/probe_input.o -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -static-libgcc -Wl,--gc-sections -o /bindir/probe_input \
  -L"$DEVL" -Wl,-rpath-link,"$DEVL" -l:libSDL2-2.0.so.0

echo "== link: probe_visual (standalone C, SDL2 + SDL_ttf; no SDL_ttf.h in the sysroot — prototypes declared in the source) =="
$CC -O2 -w -ffp-contract=off -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -static-libgcc -I/tmp/inc -I/a30build/include -c /a30/probe_visual.c -o /tmp/probe_visual.o
# libSDL2_ttf-2.0.so.0 lives in the device rootfs lib dir (image: /workspace/miyooa30/usr/miyoo/lib);
# its DT_NEEDED chain (libfreetype.so.6, libz, libbz2 in usr/lib; libgcc_s/libm/libc in /lib) is
# verified present in the device rootfs — see spike/a30/REPORT.md §12.
$CC /tmp/probe_visual.o -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -static-libgcc -Wl,--gc-sections -o /bindir/probe_visual \
  -L"$DEVL" -L"$DEVL2" -Wl,-rpath-link,"$DEVL" -Wl,-rpath-link,"$DEVL2" \
  -l:libSDL2-2.0.so.0 -l:libGLESv2.so.2 -l:libSDL2_ttf-2.0.so.0

echo "== ELF summaries (in-container; the authoritative gate runs on the host: spike/a30/gate.sh) =="
for b in hotel-a30 hotel-bench probe_input probe_visual; do
  echo "--- $b"
  arm-linux-gnueabihf-readelf -h "/bindir/$b" | grep -E "Class:|Machine:|Type:"
  arm-linux-gnueabihf-readelf -d "/bindir/$b" | grep NEEDED || true
  echo -n "max GLIBC: "
  arm-linux-gnueabihf-readelf --version-info "/bindir/$b" 2>/dev/null | grep -o "GLIBC_[0-9.]*" | sort -Vu | tail -1 || echo none
done

echo "== FMA audit (expect vfma=0: -ffp-contract=off; vmla.f32 is the UNFUSED
   multiply-accumulate — two roundings like x86 mulss+addss — which GCC may
   legally emit for a*b+c; see spike/a30/REPORT.md 'FMA/VMLA analysis') =="
for b in hotel-a30 hotel-bench probe_visual; do
  d=$(arm-linux-gnueabihf-objdump -d "/bindir/$b")
  echo "$b: vfma=$(echo "$d" | grep -cE '\bvfma\b' || true) vmla.f=$(echo "$d" | grep -cE '\bvmla\.f(32|64)\b' || true)"
done
