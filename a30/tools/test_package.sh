#!/bin/sh
# End-to-end host test for the Hotline Miami A30 package.
#   usage: sh a30/tools/test_package.sh
# Extracts a30/dist/Hotline-a30.zip to a temp dir, checks the bundled GMX
# source and license pointer, runs Hotline Miami/.tools/prep.sh on the bundled
# gmx/ (default music dir), verifies G3/G1 output hashes, permissions,
# generated-data checks and launcher behavior.
# Uses numpy+Pillow from spike/pylibs when present (host only); cleans up.
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
A30="$(CDPATH= cd -- "$HERE/.." && pwd)"
REPO="$(CDPATH= cd -- "$A30/.." && pwd)"
ZIP="$A30/dist/Hotline-a30.zip"
GMX="$REPO/gmx"
. "$A30/pins.env"

if [ ! -f "$ZIP" ]; then
	echo "missing $ZIP; run: sh a30/build.sh" >&2
	exit 1
fi
if [ -d "$REPO/spike/pylibs" ]; then
	PYTHONPATH="$REPO/spike/pylibs${PYTHONPATH:+:$PYTHONPATH}"
	export PYTHONPATH
fi

fail() { echo "FAIL: $*" >&2; exit 1; }
ok() { echo "OK: $*"; }
check_sha() {
	got=$(sha256sum "$1" | awk '{print $1}')
	[ "$got" = "$2" ] || fail "$3 sha256 mismatch: got $got want $2"
	ok "$3 sha256 $got"
}
check_size() {
	got=$(wc -c < "$1" | tr -d ' ')
	[ "$got" = "$2" ] || fail "$3 size mismatch: got $got want $2"
	ok "$3 size $2"
}

T="$(mktemp -d "${TMPDIR:-/tmp}/hotline-g4-test.XXXXXX")"
trap 'rm -rf "$T"' EXIT HUP INT TERM

echo "== [1/6] zip structure and generated-data check =="
echo "zip: $ZIP ($(wc -c < "$ZIP" | tr -d ' ') bytes)"
zipinfo -1 "$ZIP" | sort > "$T/ziplist"
zipinfo -1 "$ZIP" | grep -v '^Hotline Miami/gmx/' | sort
if grep -E '(^|/)data/|(^|/)(pix|meta|rooms|gfx)\.bin$|(^|/)sound\.z$|(^|/)songs\.txt$|(^|/)save\.dat$|(^|/)log(-prev)?\.txt$|(^|/)(save\.new|save\.bad)$|\.mp3$|\.pyc$' "$T/ziplist"; then
	fail "zip contains prepared data/, generated files, MP3 or pyc"
fi
grep -qx 'Hotline Miami/gmx/HotlineMiami.project.gmx' "$T/ziplist" || fail "zip missing bundled GMX project"
grep -qx 'Hotline Miami/gmx/README.md' "$T/ziplist" || fail "zip missing bundled GMX license/readme pointer"
gmx_oggs=$(grep -c '^Hotline Miami/gmx/datafiles/.*\.ogg$' "$T/ziplist" || true)
[ "$gmx_oggs" = "$EXPECT_OGG_COUNT" ] || fail "bundled GMX OGG count $gmx_oggs != $EXPECT_OGG_COUNT"
grep -qx 'Hotline Miami/gmx/datafiles/songs.txt' "$T/ziplist" && fail "bundled GMX should not contain generated songs.txt"
unzip -p "$ZIP" 'Hotline Miami/gmx/README.md' | grep -q 'https://github.com/Pi0h1/HotlineMiami.gmx' || fail "bundled GMX README missing Pi0h1 license URL"
ok "zip includes GMX source ($gmx_oggs OGGs) and license pointer; no prepared data/, saves or generated C++"

echo "== [2/6] extract + permissions =="
mkdir -p "$T/pkg"
unzip -q "$ZIP" -d "$T/pkg"
for pair in "Hotline Miami.sh:755" "Hotline Miami/.tools/prep.sh:755" "Hotline Miami/hotel-a30:755" "Hotline Miami/.tools/mksongs-host:755"; do
	f="${pair%%:*}"; want="${pair##*:}"
	mode=$(stat -c '%a' "$T/pkg/$f")
	[ "$mode" = "$want" ] || fail "$f mode $mode != $want after unzip"
	ok "$f extracted mode $mode"
done
entry_mode=$(unzip -Z -v "$ZIP" "Hotline Miami/.tools/prep.sh" | grep -m1 'Unix file attributes' || true)
echo "  zip entry (prep.sh): $entry_mode"
sh -n "$T/pkg/Hotline Miami.sh" || fail "Hotline Miami.sh syntax"
sh -n "$T/pkg/Hotline Miami/.tools/prep.sh" || fail "prep.sh syntax"
"$T/pkg/Hotline Miami/.tools/mksongs-host" 2>/dev/null || true
file -b "$T/pkg/Hotline Miami/hotel-a30"
ok "sh -n syntax OK for Hotline Miami.sh and prep.sh"

echo "== [3/6] prep.sh end-to-end (bundled GMX + default music dir) =="
PKG_GMX="$T/pkg/Hotline Miami/gmx"
[ -f "$PKG_GMX/HotlineMiami.project.gmx" ] || fail "missing bundled GMX in extracted package"
sh "$T/pkg/Hotline Miami/.tools/prep.sh" "$PKG_GMX"
D="$T/pkg/Hotline Miami/data"
check_size "$D/meta.bin" "$EXPECT_META_SIZE" meta.bin
check_sha "$D/meta.bin" "$EXPECT_META_SHA256" meta.bin
check_size "$D/rooms.bin" "$EXPECT_ROOMS_SIZE" rooms.bin
check_sha "$D/rooms.bin" "$EXPECT_ROOMS_SHA256" rooms.bin
check_size "$D/gfx.bin" "$EXPECT_GFX_SIZE" gfx.bin
check_sha "$D/gfx.bin" "$EXPECT_GFX_SHA256" gfx.bin
check_size "$D/sound.z" "$EXPECT_SOUND_SIZE" sound.z
check_sha "$D/sound.z" "$EXPECT_SOUND_SHA256" sound.z
[ "$(md5sum "$D/sound.z" | awk '{print $1}')" = "$EXPECT_SOUND_MD5" ] || fail "sound.z md5 mismatch"
ok "sound.z md5 $EXPECT_SOUND_MD5"
check_sha "$D/music/songs.txt" "$EXPECT_SONGS_SHA256" music/songs.txt
lines=$(grep -c . "$D/music/songs.txt")
[ "$lines" = "$EXPECT_SONGS_LINES" ] || fail "songs.txt lines $lines != $EXPECT_SONGS_LINES"
ok "songs.txt $lines lines"
oggs=$(find "$D/music" -maxdepth 1 -name '*.ogg' | wc -l | tr -d ' ')
[ "$oggs" = "$EXPECT_OGG_COUNT" ] || fail "music OGG count $oggs != $EXPECT_OGG_COUNT"
for f in "$D/music"/*.ogg; do
	cmp -s "$f" "$PKG_GMX/datafiles/$(basename "$f")" || fail "OGG copied bytes differ: $f"
done
ok "$oggs OGGs copied byte-identical from bundled gmx/datafiles"
[ ! -e "$D/pix.bin" ] || fail "pix.bin still present in output"
ok "no pix.bin in output"
leftovers=$(find "$T/pkg" -name '.hotline-prep-*' -o -name '__pycache__' -o -name '*.pyc')
[ -z "$leftovers" ] || fail "temp/pycache leftovers: $leftovers"
ok "no temp dirs or __pycache__ leftovers in package tree"
[ ! -e "$T/pkg/Hotline Miami/log.txt" ] && [ ! -e "$T/pkg/Hotline Miami/save.dat" ] || fail "prep wrote runtime files"

echo "== [4/6] prep.sh rejects wrong input =="
mkdir -p "$T/empty-music"
if sh "$T/pkg/Hotline Miami/.tools/prep.sh" "$GMX" "$T/empty-music" --out "$T/bad-out" >"$T/bad.log" 2>&1; then
	fail "prep.sh accepted an empty music dir"
fi
grep -q "no .ogg files" "$T/bad.log" || { cat "$T/bad.log"; fail "missing clear no-OGG error"; }
[ ! -e "$T/bad-out" ] || fail "prep.sh created output for bad input"
ok "empty music dir rejected with clear error, no output created"

echo "== [5/6] Hotline Miami.sh hands missing data to the binary (first-run setup) =="
mkdir -p "$T/nodata"
unzip -q "$ZIP" -d "$T/nodata"
# Replace the ARM binary with a host stub (the launcher itself is POSIX sh).
cat > "$T/nodata/Hotline Miami/hotel-a30" <<'STUB'
#!/bin/sh
printf 'STUB cwd=%s args=%s HOME=%s\n' "$PWD" "$*" "$HOME"
exit 0
STUB
chmod 755 "$T/nodata/Hotline Miami/hotel-a30"
set +e
HOME="$T/fake-home" HOTLINE_LAUNCHER_LOG="$T/launcher.log" \
	sh "$T/nodata/Hotline Miami.sh" >"$T/nodata.out" 2>&1
rc=$?
set -e
[ "$rc" -eq 0 ] || { cat "$T/nodata.out"; fail "launcher exit $rc != 0 when binary handles first-run setup"; }
grep -q "^STUB cwd=$T/nodata/Hotline Miami args=data HOME=$T/fake-home$" "$T/nodata.out" || { cat "$T/nodata.out"; fail "launcher did not start hotel-a30 data in the game folder"; }
grep -q "game data has not been prepared" "$T/nodata.out" && fail "launcher still refuses missing data instead of first-run setup"
[ ! -e "$T/nodata/Hotline Miami/log.txt" ] || fail "launcher wrote log.txt before game start"
[ ! -e "$T/nodata/Hotline Miami/data" ] || fail "launcher created data dir"
ok "Hotline Miami.sh starts hotel-a30 data even when data/ is missing (first-run setup handles it)"

echo "== [6/6] first-run extraction (PSP zip and/or GMX project) =="
if { [ -n "${HOTLINE_PSP_ZIP:-}" ] && [ -f "$HOTLINE_PSP_ZIP" ]; } || [ -f "$GMX/HotlineMiami.project.gmx" ]; then
	sh "$HERE/test_first_run.sh" ${HOTLINE_PSP_ZIP:+"$HOTLINE_PSP_ZIP"} "$GMX"
else
	echo "SKIP: no PSP zip or GMX project available"
fi

echo
echo "ALL PACKAGE TESTS PASSED"
