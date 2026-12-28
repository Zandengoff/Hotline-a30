#!/bin/sh
# Host test of the on-device first-run extractor (a30_extract.cpp):
# converts a PSP release zip (HotlineMiami-PSP-v*.zip) and an extracted
# PSP/GAME/HOTLINE/data folder into A30 data/, verifies the data and checks
# that a missing source fails cleanly.
#   usage: sh a30/tools/test_first_run.sh /path/to/HotlineMiami-PSP-v1.3.zip
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
A30="$(CDPATH= cd -- "$HERE/.." && pwd)"
REPO="$(CDPATH= cd -- "$A30/.." && pwd)"
. "$A30/pins.env"
ZIP="${1:-${HOTLINE_PSP_ZIP:-}}"
[ -n "$ZIP" ] && [ -f "$ZIP" ] || { echo "usage: $0 /path/to/HotlineMiami-PSP-v1.3.zip" >&2; exit 1; }
fail() { echo "FAIL: $*" >&2; exit 1; }
ok() { echo "OK: $*"; }
T="$(mktemp -d "${TMPDIR:-/tmp}/hotline-firstrun-test.XXXXXX")"
trap 'rm -rf "$T"' EXIT HUP INT TERM

echo "-- building host extractor"
g++ -std=c++17 -O2 -w -I"$REPO/spike/a30" \
	"$REPO/spike/a30/a30_extract.cpp" "$REPO/spike/a30/tools/host_extract.cpp" \
	-lz -o "$T/host_extract"

check_data() {
	D="$1"
	for f in meta.bin rooms.bin gfx.bin sound.z music/songs.txt; do
		[ -f "$D/$f" ] || fail "missing $D/$f"
	done
	[ "$(head -c 4 "$D/meta.bin")" = "HMP2" ] || fail "meta.bin header"
	[ "$(head -c 4 "$D/gfx.bin")" = "HMGA" ] || fail "gfx.bin header"
	sha256sum "$D/rooms.bin" | awk '{print $1}' | grep -qx "$EXPECT_ROOMS_SHA256" || fail "rooms.bin hash"
	sha256sum "$D/sound.z" | awk '{print $1}' | grep -qx "$EXPECT_SOUND_SHA256" || fail "sound.z hash"
	[ "$(wc -c < "$D/rooms.bin" | tr -d ' ')" = "$EXPECT_ROOMS_SIZE" ] || fail "rooms.bin size"
	[ "$(wc -c < "$D/sound.z" | tr -d ' ')" = "$EXPECT_SOUND_SIZE" ] || fail "sound.z size"
	lines=$(grep -c . "$D/music/songs.txt")
	[ "$lines" -ge 20 ] || fail "songs.txt only $lines lines"
	mp3s=$(find "$D/music" -maxdepth 1 -name '*.mp3' | wc -l | tr -d ' ')
	[ "$mp3s" = "$lines" ] || fail "mp3 count $mp3s != songs.txt lines $lines"
	while read -r name samples frames; do
		[ -f "$D/music/$name.mp3" ] || fail "songs.txt names missing mp3 $name"
	done < "$D/music/songs.txt"
}

echo "-- [1/3] PSP zip source"
mkdir -p "$T/game1"
cp "$ZIP" "$T/game1/HotlineMiami-PSP-v1.3.zip"
"$T/host_extract" "$T/game1" >/dev/null 2>"$T/game1.log" || { cat "$T/game1.log"; fail "zip extraction failed"; }
check_data "$T/game1/data"
[ ! -e "$T/game1/.hotline-firstrun-tmp" ] || fail "temp dir left behind (zip)"
[ ! -e "$T/game1/.hotline-firstrun-old" ] || fail "old dir left behind (zip)"
[ -f "$T/game1/HotlineMiami-PSP-v1.3.zip" ] || fail "source zip was deleted"
ok "zip source -> data/ ($(du -sh "$T/game1/data" | awk '{print $1}'))"

echo "-- [2/3] extracted PSP/GAME/HOTLINE/data folder source"
mkdir -p "$T/game2"
unzip -q "$ZIP" 'PSP/GAME/HOTLINE/data/*' -d "$T/game2"
"$T/host_extract" "$T/game2" "$T/game2/PSP/GAME/HOTLINE/data" >/dev/null 2>"$T/game2.log" || { cat "$T/game2.log"; fail "folder extraction failed"; }
check_data "$T/game2/data"
for f in meta.bin rooms.bin gfx.bin sound.z music/songs.txt; do
	cmp -s "$T/game1/data/$f" "$T/game2/data/$f" || fail "zip/folder output differs: $f"
done
first_mp3=$(find "$T/game1/data/music" -name '*.mp3' | sort | head -1)
rel_mp3=${first_mp3#"$T/game1/data/"}
cmp -s "$first_mp3" "$T/game2/data/$rel_mp3" || fail "music copy differs"
ok "folder source -> identical data/"

echo "-- [3/3] missing source fails cleanly"
mkdir -p "$T/empty"
set +e
"$T/host_extract" "$T/empty" >"$T/empty.out" 2>&1
rc=$?
set -e
[ "$rc" -ne 0 ] || fail "missing source unexpectedly succeeded"
[ ! -e "$T/empty/data" ] || fail "missing source created data/"
[ ! -e "$T/empty/.hotline-firstrun-tmp" ] || fail "missing source left temp dir"
ok "missing asset source refused without touching data/"

echo "FIRST-RUN EXTRACTOR TESTS PASSED"
