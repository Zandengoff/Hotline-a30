#!/bin/sh
# gate.sh — ELF / GLIBC binary gate for the A30 scaffold, mirroring
# the shared verify-all.sh check_binary gate, check for check:
#   1. 32-bit ARM ELF            (verify-all.sh:71-74)
#   2. max GLIBC_x.y <= 2.23     (verify-all.sh:18,75-81; A30 ships glibc 2.23)
#   3. no host libstdc++.so.6    (verify-all.sh:82-85)
#   4. no absolute /workspace path in DT_NEEDED (verify-all.sh:86-88)
# Usage: spike/a30/gate.sh BIN [BIN...]     (exit 0 = GATE PASS)
set -u
MAX_GLIBC="${A30_MAX_GLIBC:-2.23}"   # verify-all.sh:18
fail=0
[ $# -ge 1 ] || { echo "usage: gate.sh BIN [BIN...]"; exit 2; }
for bin in "$@"; do
    echo "== $bin =="
    if [ ! -f "$bin" ]; then echo "FAIL: missing binary $bin"; fail=1; continue; fi
    f=$(file -b "$bin")
    case "$f" in
        *"ELF 32-bit"*ARM*) echo "OK: $f" ;;
        *) echo "FAIL: not a 32-bit ARM ELF: $f"; fail=1; continue ;;
    esac
    hi=$(readelf --version-info "$bin" 2>/dev/null | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)
    if [ -n "$hi" ]; then
        top=$(printf '%s\n%s' "$hi" "GLIBC_${MAX_GLIBC}" | sort -V | tail -1)
        if [ "$top" != "GLIBC_${MAX_GLIBC}" ]; then
            echo "FAIL: $bin: GLIBC $hi > $MAX_GLIBC"; fail=1
        else
            echo "OK: max $hi <= GLIBC_${MAX_GLIBC}"
        fi
    else
        echo "OK: no GLIBC versioned symbols"
    fi
    needed=$(readelf -d "$bin" 2>/dev/null | grep NEEDED || true)
    if printf '%s\n' "$needed" | grep -q 'libstdc++\.so\.6'; then
        echo "FAIL: host libstdc++.so.6 leaked"; fail=1
    fi
    if printf '%s\n' "$needed" | grep -q '/workspace/'; then
        echo "FAIL: absolute /workspace path in DT_NEEDED"; fail=1
    fi
    printf '%s\n' "$needed" | sed 's/^/  /'
    echo "   $(wc -c < "$bin") bytes"
done
if [ "$fail" -eq 0 ]; then echo "GATE PASS"; else echo "GATE FAIL"; exit 1; fi
