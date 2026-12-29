#!/bin/sh
# Host test of the on-device first-run extractor (a30_extract.cpp):
# converts the GMX project into A30 data/, verifies outputs and checks that a
# missing source fails cleanly.
#   usage: sh a30/tools/test_first_run.sh [GMX-project-folder]
# With no args it uses the repo's gmx/ folder.
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
A30="$(CDPATH= cd -- "$HERE/.." && pwd)"
REPO="$(CDPATH= cd -- "$A30/.." && pwd)"
. "$A30/pins.env"
GMX_DIR="${1:-$REPO/gmx}"
[ -d "$GMX_DIR" ] || { echo "missing GMX project folder: $GMX_DIR" >&2; exit 1; }
GMX_DIR="$(CDPATH= cd -- "$GMX_DIR" && pwd)"
fail() { echo "FAIL: $*" >&2; exit 1; }
ok() { echo "OK: $*"; }
T="$(mktemp -d "${TMPDIR:-/tmp}/hotline-firstrun-test.XXXXXX")"
trap 'rm -rf "$T"' EXIT HUP INT TERM

echo "-- building host extractor"
mkdir -p "$T/stb"
cp "$REPO/spike/a30/third_party/stb_vorbis.c" "$T/stb/stb_vorbis.c"
(cd "$T/stb" && patch -p1 < "$REPO/spike/a30/third_party/stb_vorbis-granulepos-neg1.patch" >/dev/null)
gcc -O2 -w -I"$REPO/spike/a30/third_party" -c "$T/stb/stb_vorbis.c" -o "$T/stb/stb_vorbis.o"
g++ -std=c++17 -O2 -w -I"$REPO/spike/a30" -I"$REPO/spike/a30/third_party" \
	"$REPO/spike/a30/a30_extract.cpp" "$REPO/spike/a30/tools/host_extract.cpp" \
	"$T/stb/stb_vorbis.o" -lz -lm -o "$T/host_extract"

check_common() {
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
}

total=2
step=0
if [ -n "$GMX_DIR" ]; then
	step=$((step + 1))
	echo "-- [$step/$total] GMX project source"
	mkdir -p "$T/game3"
	# Test auto-discovery through a subfolder symlink (device copy is a real folder).
	ln -s "$GMX_DIR" "$T/game3/HotlineMiami.gmx"
	"$T/host_extract" "$T/game3" >/dev/null 2>"$T/game3.log" || { cat "$T/game3.log"; fail "GMX extraction failed"; }
	D="$T/game3/data"
	check_common "$D"
	check_sha_tmp() {
		got=$(sha256sum "$1" | awk '{print $1}')
		[ "$got" = "$2" ] || fail "$3 sha256 mismatch: got $got want $2"
		ok "$3 sha256 $got"
	}
	check_size_tmp() {
		got=$(wc -c < "$1" | tr -d ' ')
		[ "$got" = "$2" ] || fail "$3 size mismatch: got $got want $2"
		ok "$3 size $2"
	}
	check_sha_tmp "$D/music/songs.txt" "$EXPECT_SONGS_SHA256" "GMX music/songs.txt"
	check_size_tmp "$D/meta.bin" "$EXPECT_META_SIZE" "GMX meta.bin"
	check_size_tmp "$D/gfx.bin" "$EXPECT_GFX_SIZE" "GMX gfx.bin"
	lines=$(grep -c . "$D/music/songs.txt")
	[ "$lines" = "$EXPECT_SONGS_LINES" ] || fail "GMX songs.txt lines $lines != $EXPECT_SONGS_LINES"
	oggs=$(find "$D/music" -maxdepth 1 -name '*.ogg' | wc -l | tr -d ' ')
	[ "$oggs" = "$EXPECT_OGG_COUNT" ] || fail "GMX OGG count $oggs != $EXPECT_OGG_COUNT"
	for f in "$D/music"/*.ogg; do
		cmp -s "$f" "$GMX_DIR/datafiles/$(basename "$f")" || fail "OGG copied bytes differ: $f"
	done
	[ ! -e "$T/game3/.hotline-firstrun-tmp" ] || fail "temp dir left behind (GMX)"
	ok "GMX project -> data/ ($oggs OGGs copied, audio/rooms/songs hashes match PC prep)"
fi

step=$((step + 1))
echo "-- [$step/$total] missing source fails cleanly"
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
