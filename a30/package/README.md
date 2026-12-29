# Hotline Miami — Miyoo A30 (spruceOS / A30PORTS) private package

An unofficial, **private/personal** port of *Hotline Miami* to the Miyoo A30
(ARMv7, Mali-400 GLES2, spruceOS). The package ships the A30 port binary,
launcher, PC-side preparation tools and the bundled **GMX project source**
(`Hotline Miami/gmx/`, from **https://github.com/Pi0h1/HotlineMiami.gmx** at
commit `d7dc510`). It contains **no prepared `data/` files, saves, or generated
game C++**: the game's `data/` folder is generated privately on first launch
from the bundled GMX source (or with PC `prep.sh`).

**License pointer:** the bundled GMX source and its game assets/music are
governed by the terms of **https://github.com/Pi0h1/HotlineMiami.gmx** (not
open source; non-commercial/free distribution terms, copyright Dennaton
Games). See `gmx/README.md`, `NOTICE.md` and `LICENSES/`; do not redistribute
prepared `data/` or this package contrary to those terms.

## Menu artwork

No menu artwork is shipped in the package.  On the first title screen the game
isolates the HOTLINE MIAMI title wordmark (the game's own `sprTitle` sprite,
transparent background), colors it teal with a magenta drop shadow and tilts it
~3.2 degrees like the in-game logo, places the rooster mask (`sprMasksBig`
frame 0) beneath the letters, then writes the spruceOS A30PORTS menu artwork
next to the game folder:

    /mnt/SDCARD/Roms/A30PORTS/Imgs/Hotline Miami.png
    /mnt/SDCARD/Roms/A30PORTS/Imgs/Hotline Miami.qoi

(304x241 transparent artwork, the JSR/RCR pattern).  If another valid PNG
already exists (including your own custom artwork) it is left untouched; older
generated icons (304x171 full-screen, 304x56 plain white or 304x75 wordmark
without the mask) are regenerated once.

## Package layout

Zip contents (extract into `/mnt/SDCARD/Roms/A30PORTS/`):

```
Hotline Miami.sh                 launcher (spruceOS menu entry)
Hotline Miami/
  hotel-a30                prebuilt, stripped ARMv7 binary (GLES2 + SDL2 + ALSA)
  .tools/                  PC-side preparation tools (Python + x86_64 counter)
  gmx/                     bundled GMX source from Pi0h1/HotlineMiami.gmx @ d7dc510
  README.md                this file
  NOTICE.md, LICENSES/     notices and third-party license texts
  data/                    NOT created by the zip; prepared on device or PC
```

`data/` after preparation (all derived from **your** input, never shipped):

```
Hotline Miami/data/
  meta.bin        sprites/fonts/backgrounds table + collision masks (A30 prompt art)
  rooms.bin       room records
  gfx.bin         GLES2 texture atlas for Mali-400
  sound.z         75 sound effects (IMA ADPCM + zlib)
  music/*.mp3     first-run path: PSP release MP3s copied unchanged (decoded by minimp3)
  music/*.ogg     PC-prep path: your original OGG files copied unchanged (stb_vorbis)
  music/songs.txt sample counts for the music thread
```

`pix.bin` (137.5 MB intermediate) is never part of the finished data; the PC
path creates it only in a temporary folder and drops it.

## First-run setup on the A30 (recommended, no PC needed for data)

The release includes the **GMX source project** at `Hotline Miami/gmx/`. It is
the GameMaker: Studio 1.4 project from
**https://github.com/Pi0h1/HotlineMiami.gmx** (tested commit `d7dc510`; see
that repository for the license/terms) and contains `HotlineMiami.project.gmx`,
`sprites/`, `background/`, `fonts/`, `rooms/`, `objects/`, `sound/` and
`datafiles/*.ogg`. No separate asset download is required for normal use.

Steps:

1. Extract `Hotline-a30.zip` into `/mnt/SDCARD/Roms/A30PORTS/`. The zip
   already contains `Hotline Miami/gmx/`.
2. Launch **Hotline Miami** from **Games → Ports** in spruceOS.
3. On a first launch with missing `data/`, the game starts a **first-run
   setup** screen and converts the bundled `Hotline Miami/gmx/` into your
   private `Hotline Miami/data/` via a temporary folder, then renames it into
   place. This uses the original PNG sprites/backgrounds/fonts, room XML,
   sound effects and OGG music and gives full-quality data (matching PC
   `prep.sh`, apart from a tiny anti-aliasing difference in the generated
   title wordmark). It takes several minutes on the A30; do not power off
   while the progress bar is moving. About 600 MB of free SD card space is
   needed during setup (final data is about 239 MB with the full soundtrack).
4. When setup completes the game continues straight to the title screen.
   Later launches skip extraction and use `data/` directly. The bundled `gmx/`
   folder may be deleted after setup to save space.

**Secondary asset source (optional):** if you prefer the smaller PSP release
package, remove or replace `Hotline Miami/gmx/` and put
`HotlineMiami-PSP-v1.3.zip` from
<https://github.com/jorgechavezxyz/hotline-psp/releases> into
`/mnt/SDCARD/Roms/A30PORTS/Hotline Miami/` (or put its extracted
`PSP/GAME/HOTLINE/data/` folder there). The PSP path uses the release's
palette textures and MP3 music (`minimp3` decoder in the binary) and needs
about 300 MB free during setup.

**Overriding the primary GMX source:** you can instead put any other GMX
project folder (from **https://github.com/Pi0h1/HotlineMiami.gmx**, e.g.
`HotlineMiami.gmx/` or `gmx/`, or the PSP project's `data/gmx/`) in
`Hotline Miami/`; a GMX project is preferred over the PSP zip when both are
present.

First-run setup preserves `save.dat`, leaves existing files such as
`controls.txt` alone, and if the source is missing or damaged shows an error
screen without leaving a partial `data/` folder.

## PC-side preparation from `data/gmx` (alternative, full-quality path)

### 1. Requirements on the PC

- Linux (x86_64 recommended), POSIX shell, Python 3.8+
- Python packages **numpy** and **Pillow** (PIL). Without root:
  `python3 -m pip install --user numpy pillow`
  (Debian/Ubuntu: `sudo apt install python3-numpy python3-pil`)
- ~400 MB free disk space during preparation (final prepared data is ≈83 MB
  plus your music — about 239 MB total with the full 23-song soundtrack)
- Usually nothing else: `.tools/mksongs-host` is a bundled x86_64 Linux
  binary. On another machine/architecture, `gcc`/`g++` are used to build it
  from the bundled `mksongs.cpp` + `stb_vorbis.c` in a temp folder.

Inputs you supply (read-only, never modified or bundled):

- the GMX source: already bundled as `Hotline Miami/gmx/` (from
  **https://github.com/Pi0h1/HotlineMiami.gmx**, `Source/GameMaker Studio 1.4`
  at `d7dc510`, mirrored in the original PSP project
  **https://github.com/jorgechavezxyz/hotline-psp** `data/gmx` at tested
  revision `12466cd`). The folder contains `HotlineMiami.project.gmx`,
  `objects/`, `scripts/`, `sprites/`, `rooms/`, `fonts/`, `background/`,
  `sound/audio/` and the original `.ogg` songs in `datafiles/`;
- optionally a separate music folder with the `.ogg` songs. If omitted,
  `prep.sh` uses `<gmx>/datafiles`.

Unzip `Hotline-a30.zip` on the PC and run from anywhere:

```
# bundled GMX (no download needed):
sh "/path/to/Hotline Miami/.tools/prep.sh" "/path/to/Hotline Miami/gmx"
# or your own GMX folder (https://github.com/Pi0h1/HotlineMiami.gmx):
sh "/path/to/Hotline Miami/.tools/prep.sh" /path/to/HotlineMiami.gmx
# with an explicit music folder:
sh "/path/to/Hotline Miami/.tools/prep.sh" /path/to/HotlineMiami.gmx /path/to/music-folder
# optional: write the prepared data somewhere else
sh "/path/to/Hotline Miami/.tools/prep.sh" /path/to/HotlineMiami.gmx /path/to/music-folder --out /path/to/data-out
```

`prep.sh` prints progress and a final SHA-256 summary. By default it writes
the prepared data into `Hotline Miami/data/` inside the extracted package. It
needs no root, downloads nothing, leaves no temp folders, and refuses bad or
incomplete input with an explanation (missing `.gmx` files, no `.ogg` files,
unreadable songs, missing numpy/Pillow, low disk space).

### 2. Copy to the A30

- If you extracted and prepared the zip directly on the SD card at
  `/mnt/SDCARD/Roms/A30PORTS/` (so `Hotline Miami.sh` and prepared `Hotline Miami/data/`
  are already there), just eject safely.
- Otherwise copy `Hotline Miami.sh` and the whole prepared `Hotline Miami/` folder to
  `/mnt/SDCARD/Roms/A30PORTS/`. If you used `--out DIR`, copy the contents of
  `DIR` (`meta.bin`, `rooms.bin`, `gfx.bin`, `sound.z`, `music/`) into
  `/mnt/SDCARD/Roms/A30PORTS/Hotline Miami/data/`.
- Updating the package: the zip contains no `save.dat`, so re-extracting /
  copying over it keeps your saves and settings; it also contains no `data/`,
  so an already prepared `data/` is kept unless you remove it.

Expected layout on the SD card:

```
/mnt/SDCARD/Roms/A30PORTS/
  Hotline Miami.sh
  Hotline Miami/
    hotel-a30
    gmx/                    # bundled GMX source (from Pi0h1/HotlineMiami.gmx @ d7dc510)
    data/{meta.bin,rooms.bin,gfx.bin,sound.z,music/*.ogg OR *.mp3,music/songs.txt}
    README.md, NOTICE.md, LICENSES/, .tools/
```

### 3. Launch

Refresh/launch from the **spruceOS menu** (A30PORTS section). The launcher
changes into `Hotline Miami/` and runs `./hotel-a30 data`. It never touches MainUI
itself: launch from spruce, or through the project's build-test harness
(which stops MainUI first and restores it after exit). Do not start it from
a shell while MainUI is running.

If `data/` is missing, `hotel-a30` enters first-run setup: it prefers the
bundled `gmx/` or any GMX project (primary, full-quality), then falls back to
a PSP release zip/folder (secondary), otherwise shows an error screen
explaining what to copy. The launcher itself only checks that the game folder
and executable exist.

## Controls (A30)

Physical layout: face buttons by position (X top, Y left, A right, B bottom),
L1/R1 shoulders, L2/R2 triggers, D-pad, Start, Select, Menu.

| Input | In game |
|---|---|
| Left analog stick | Move (Modern/D-Pad layouts: full 360°; Classic: 8-way walking). Aim follows movement unless you aim with the face buttons. |
| A / B / X / Y | Aim in 8 directions by physical diamond position. A also activates arrow-marked interaction points (like R1; walking pauses for that A press), confirms/talks/restarts; B backs out/cancels. Prompts show A/B/X/Y badges. |
| R1 (or R2) | Attack / shoot; also finishes downed enemies. |
| L1 (or L2) | Tap to pick up / throw a weapon; hold to look ahead (and strafe). |
| D-pad up | Lock-on (hold in Classic, tap in Modern/D-Pad). |
| D-pad down | Execute / ground finisher. |
| D-pad left/right | Classic look direction; menu movement. In the D-Pad layout the D-pad walks and the stick emulates D-pad up/down/left. |
| Start | Pause menu. |
| Select | Restart after death (A also restarts when dead). |
| Menu | Quit cleanly to the launcher/spruceOS. |

The Controls page on the title screen has three layouts: **Modern** (default
on first run, aim assist on), **Classic**, and **D-Pad**. L2/R2 are alternates
for L1/R1. Optional tuning (assist, deadzone, timing thresholds) can be put
in `Hotline Miami/controls.txt` next to the binary; see the game's own controls
documentation/`runtime/controls.h`.

## Files, saves and logs

Everything lives in the game folder (`Hotline Miami/`, the launcher's working
directory):

- `save.dat` — progress and settings (layout/assist included). Written
  atomically via `save.new`; a bad file is kept as `save.bad`. Keep it when
  updating. First-run setup and PC prep never touch it.
- `log.txt` — each run's log, rotated to `log-prev.txt` at start. The game
  writes its own log; the launcher does **not** redirect stdout into it.
  First-run setup stages and errors are logged there too.
- `controls.txt` — optional control tuning overrides.
- `/tmp/hotline-a30-launcher.log` — launcher trace (`HOTLINE_LAUNCHER_LOG`
  overrides). Not on the SD card.
- `data/` — private prepared game data. Do not share or upload it.
- `pad.txt`, `acts.txt`, `unlock` — optional scripted-test hooks only; ignore
  in normal play.

## Launcher environment defaults

`Hotline Miami.sh` sets these defaults (override by exporting before launch):

| Variable | Default | Purpose |
|---|---|---|
| `LD_LIBRARY_PATH` | `/usr/miyoo/lib:/usr/miyoo/lib/sdl2:/usr/lib:$GAME/lib:$LD_LIBRARY_PATH` | Device SDL2/GLES/lib paths |
| `SDL_VIDEODRIVER` | `mali` | Mali-400 framebuffer/GLES2 |
| `SDL_AUDIODRIVER` | `alsa` | ALSA audio |
| `A30_ROT` | `3` | Panel rotation (upright on A30) |
| `A30_VSYNC` | `1` | Vsync on (avoids tearing) |
| `A30_GLOW_SCALE` | `2` | Credits glow FBO scale: 2 keeps the credits near 60 fps (3 is sharper but slow) |

Other behavior:

- `HOME` is preserved if already set (e.g. a harness-isolated HOME),
  otherwise `/mnt/SDCARD`.
- If `AUDIODEV` is unset, no `~/.asoundrc` is present and
  `/mnt/SDCARD/spruce/scripts/asound-setup.sh` is executable, the launcher
  runs it (same as the TMNT A30 launcher) so ALSA output follows spruce.
- The stick daemon is kept in analog mode:
  `killall -q -USR1 joystickinput` on start and again on cleanup. The game
  ignores keyboard events for gameplay (buttons double-report as keys on the
  A30) and uses only SDL joystick axes/buttons/hat.
- On exit/signal the cleanup trap sends `SIGTERM` to `hotel-a30`, waits up to
  5 s for its clean save/exit, then restores `joystickinput`.

## Troubleshooting

- **First-run setup fails: no game assets found** — the bundled
  `Hotline Miami/gmx/` folder may have been deleted or moved. Put it back, or
  copy a GMX project folder from
  <https://github.com/Pi0h1/HotlineMiami.gmx>
  (`Source/GameMaker Studio 1.4`, mirrored at
  <https://github.com/jorgechavezxyz/hotline-psp/tree/12466cd/data/gmx>) into
  `/mnt/SDCARD/Roms/A30PORTS/Hotline Miami/` (it must contain
  `HotlineMiami.project.gmx` and `datafiles/*.ogg`). Alternatively use the
  secondary PSP release zip `HotlineMiami-PSP-v*.zip` from
  <https://github.com/jorgechavezxyz/hotline-psp/releases> (or its extracted
  `PSP/GAME/HOTLINE/data/` folder). Then launch again, or prepare `data/` on a
  PC with `prep.sh` from the bundled or downloaded GMX folder.
- **"data is missing"** — the game/launcher reports which files are absent;
  either let first-run setup run with a PSP release zip present, or run
  `prep.sh` on the PC and make sure `Hotline Miami/data/{meta.bin,rooms.bin,gfx.bin,sound.z,music/songs.txt}`
  exist on the card.
- **First-run setup is slow** — the conversion reads/decodes the PSP textures
  and copies ~100 MB of music to the SD card; allow several minutes and do not
  power off until the progress screen finishes.
- **"missing executable"** or permission errors — some unzip tools drop the
  executable bit: `chmod +x Hotline Miami.sh Hotline Miami/hotel-a30 Hotline Miami/.tools/prep.sh
  Hotline Miami/.tools/mksongs-host`.
- **Game starts then exits / black screen** — check `Hotline Miami/log.txt` and
  `/tmp/hotline-a30-launcher.log`. Verify the device has SDL2/GLES2 in
  `/usr/miyoo/lib`.
- **No sound** — check `AUDIODEV`/spruce audio setup; the game logs audio
  init, music format/open and decode lines in `log.txt`. Ensure
  `data/sound.z` and `data/music/songs.txt` plus the `.mp3` (first-run) or
  `.ogg` (PC prep) files exist.
- **`prep.sh` refuses input** — make sure you pass the `HotlineMiami.gmx`
  folder itself (not its parent/zip) and a folder containing `.ogg` music
  files; on failure no partial output is installed.

## Licensing (summary — see `NOTICE.md`)

This is an unofficial, non-commercial fan port, not affiliated with or
endorsed by Dennaton Games or Devolver Digital. *Hotline Miami* and its
assets/music belong to their respective owners. The bundled GMX source is from
**https://github.com/Pi0h1/HotlineMiami.gmx** (commit `d7dc510`); see that
URL for its license/terms: it is **not open source**, allows
recreational/educational use and free compiled distribution only, and forbids
commercial use or compensation (Hotline Miami is copyright Dennaton Games).
The prebuilt `hotel-a30` binary includes translated game logic derived from
that source plus the CC0 minimp3 decoder; `prep.sh` and first-run setup produce
private `data/` from the GMX source. The upstream PSP project
(`https://github.com/jorgechavezxyz/hotline-psp`) has **no LICENSE file**.
Keep prepared `data/` private; comply with the GMX terms and the rights
holders' terms. A public release requires permission from the upstream PSP
author and compliance with the rights holders' terms.
