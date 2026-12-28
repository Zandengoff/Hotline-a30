#!/bin/sh
# Hotline Miami - Miyoo A30 (spruceOS / A30PORTS) launcher.
#
# Installed layout (extract Hotline-a30.zip into /mnt/SDCARD/Roms/A30PORTS/):
#   /mnt/SDCARD/Roms/A30PORTS/Hotline Miami.sh      this launcher
#   /mnt/SDCARD/Roms/A30PORTS/Hotline Miami/        game folder (working directory):
#       hotel-a30                             A30 port binary
#       data/                                 PRIVATE data prepared on a PC with
#                                             prep.sh from the player's own
#                                             HotlineMiami.gmx + music (never
#                                             shipped in the zip)
#       README.md, NOTICE.md, LICENSES/, prep.sh, .tools/
#
# Start it from the spruceOS menu (or through the build-test harness, which
# stops MainUI first and reopens it after exit). This launcher intentionally
# does not touch MainUI itself. Never start it from a shell next to MainUI.
#
# The game writes save.dat/.new/.bad, log.txt (previous run rotated to
# log-prev.txt), optional controls.txt and controls/layout state in the game
# folder, so the working directory below is always the Hotline Miami/ folder.
#
# Environment overrides (defaults in brackets):
#   SDL_VIDEODRIVER [mali], SDL_AUDIODRIVER [alsa], A30_ROT [3],
#   A30_VSYNC [1], A30_GLOW_SCALE [2], A30_TRACE [unset],
#   HOTLINE_GAME_DIR [resolved next to this script],
#   HOTLINE_LAUNCHER_LOG [/tmp/hotline-a30-launcher.log]
# HOME is preserved when already set (e.g. a harness-isolated HOME), otherwise
# defaults to /mnt/SDCARD.

SELF_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"

if [ -n "${HOTLINE_GAME_DIR:-}" ]; then
	GAME="$HOTLINE_GAME_DIR"
elif [ -d "$SELF_DIR/Hotline Miami" ]; then
	GAME="$SELF_DIR/Hotline Miami"
elif [ -d "$SELF_DIR/Hotline" ]; then
	GAME="$SELF_DIR/Hotline"
elif [ -x "$SELF_DIR/hotel-a30" ] && [ -d "$SELF_DIR/data" ]; then
	GAME="$SELF_DIR"
else
	GAME="$SELF_DIR/Hotline Miami"
fi

LOG="${HOTLINE_LAUNCHER_LOG:-/tmp/hotline-a30-launcher.log}"
if [ -f "$LOG" ]; then
	mv -f "$LOG" "$LOG.prev" 2>/dev/null || true
fi
log() {
	printf '%s\n' "$*" >> "$LOG" 2>/dev/null || true
}
say() {
	printf '%s\n' "$*"
	printf '%s\n' "$*" >> "$LOG" 2>/dev/null || true
	printf '%s\n' "$*" > /dev/tty1 2>/dev/null || true
}

# HOME: keep a harness-isolated HOME; default to the SD card otherwise.
if [ -z "${HOME:-}" ] || [ "$HOME" = "/" ]; then
	HOME=/mnt/SDCARD
	export HOME
fi

# Audio: keep spruce's ALSA route for USB/headphone audio (TMNT.sh pattern).
if [ -z "${AUDIODEV:-}" ] && [ ! -f "$HOME/.asoundrc" ] && [ -x /mnt/SDCARD/spruce/scripts/asound-setup.sh ]; then
	/mnt/SDCARD/spruce/scripts/asound-setup.sh "$HOME" >/dev/null 2>&1 || true
fi

# Input: analog mode (spruce default), restored on exit. The game reads the
# stick through SDL joystick axes; keyboard events are ignored for gameplay.
killall -q -USR1 joystickinput 2>/dev/null || true

# Defaults (all overridable from the environment).
: "${SDL_VIDEODRIVER:=mali}"
: "${SDL_AUDIODRIVER:=alsa}"
: "${A30_ROT:=3}"
: "${A30_VSYNC:=1}"
: "${A30_GLOW_SCALE:=2}"
export SDL_VIDEODRIVER SDL_AUDIODRIVER A30_ROT A30_VSYNC A30_GLOW_SCALE
export LD_LIBRARY_PATH="/usr/miyoo/lib:/usr/miyoo/lib/sdl2:/usr/lib:$GAME/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

GAME_PID=""
cleanup() {
	if [ -n "$GAME_PID" ] && kill -0 "$GAME_PID" 2>/dev/null; then
		log "cleanup: TERM game pid $GAME_PID"
		kill -TERM "$GAME_PID" 2>/dev/null || true
		n=0
		while [ "$n" -lt 5 ] && kill -0 "$GAME_PID" 2>/dev/null; do
			sleep 1
			n=$((n + 1))
		done
		if kill -0 "$GAME_PID" 2>/dev/null; then
			log "cleanup: KILL game pid $GAME_PID"
			kill -KILL "$GAME_PID" 2>/dev/null || true
		fi
		wait "$GAME_PID" 2>/dev/null || true
	fi
	killall -q -USR1 joystickinput 2>/dev/null || true
	log "cleanup done"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

log "=== Hotline Miami A30 launcher start ==="
log "SELF_DIR=$SELF_DIR GAME=$GAME HOME=$HOME"
log "SDL_VIDEODRIVER=$SDL_VIDEODRIVER SDL_AUDIODRIVER=$SDL_AUDIODRIVER A30_ROT=$A30_ROT A30_VSYNC=$A30_VSYNC A30_GLOW_SCALE=$A30_GLOW_SCALE"
log "LD_LIBRARY_PATH=$LD_LIBRARY_PATH"

# Refuse to start with missing private data: tell the player what to do.
if [ ! -d "$GAME" ]; then
	say "Hotline Miami A30: game folder not found: $GAME"
	say "Extract Hotline-a30.zip into /mnt/SDCARD/Roms/A30PORTS/ so Hotline Miami.sh and Hotline Miami/ sit together."
	exit 1
fi
cd "$GAME" || { say "Hotline Miami A30: cannot enter $GAME"; exit 1; }

MISSING=""
for f in data/meta.bin data/rooms.bin data/gfx.bin data/sound.z data/music/songs.txt; do
	[ -f "$f" ] || MISSING="$MISSING $f"
done
if [ -n "$MISSING" ]; then
	say "Hotline Miami A30: game data has not been prepared (missing:$MISSING)."
	say "Download the game assets from https://github.com/jorgechavezxyz/hotline-psp (data/gmx), then run prep.sh on a PC:"
	say "  sh Hotline Miami/.tools/prep.sh /path/to/hotline-psp/data/gmx [music-dir]"
	say "If you used --out DIR, copy the prepared data into Hotline Miami/data/ (or copy the prepared Hotline Miami/ folder)."
	say "Then launch again from the spruce menu. See Hotline Miami/README.md."
	log "missing data:$MISSING"
	exit 1
fi
if [ ! -x ./hotel-a30 ]; then
	say "Hotline Miami A30: missing executable $GAME/hotel-a30 (check file permissions after unzip)."
	log "missing executable ./hotel-a30"
	exit 1
fi

# Run in the background and wait so signals reach the cleanup trap (POSIX sh
# does not run traps while blocked on a foreground child). The binary itself
# owns log.txt; launcher diagnostics stay in $LOG and stdout is never
# redirected into log.txt.
./hotel-a30 data &
GAME_PID=$!
log "game pid=$GAME_PID"
wait "$GAME_PID"
rc=$?
GAME_PID=""
log "game exit=$rc"
exit "$rc"
