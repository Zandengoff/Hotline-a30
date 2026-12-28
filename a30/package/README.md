# Hotline Miami — Miyoo A30 (spruceOS / A30PORTS) private package

An unofficial, **private/personal** port of *Hotline Miami* to the Miyoo A30
(ARMv7, Mali-400 GLES2, spruceOS). The package itself is **data-free**: it
ships the A30 port binary and preparation tools, but **no game assets, music,
or generated game C++**. You prepare the private game data on a PC from your
own copy of the original game assets downloaded from the PSP project
(<https://github.com/jorgechavezxyz/hotline-psp>).

See `NOTICE.md` and `LICENSES/` for licensing and provenance. Do not share
prepared `data/` files, and do not redistribute this package publicly without
permission (see *Licensing* below).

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
  prep.sh                  PC-side data preparation script
  .tools/                  bundled preparation tools (Python + x86_64 counter)
  README.md                this file
  NOTICE.md, LICENSES/     notices and third-party license texts
  data/                    NOT created by the zip; filled in by prep.sh
```

`data/` after preparation (all derived from **your** input, never shipped):

```
Hotline Miami/data/
  meta.bin        sprites/fonts/backgrounds table + collision masks (A30 prompt art)
  rooms.bin       room records
  gfx.bin         GLES2 texture atlas (73.6 MB, 31 pages)
  sound.z         75 sound effects (IMA ADPCM + zlib)
  music/*.ogg     your original OGG files, copied unchanged
  music/songs.txt sample counts for the music thread
```

`pix.bin` (137.5 MB intermediate) is created only in a temporary folder and
dropped; `hotel-a30` does not need it.

## Install and prepare

### 1. PC-side preparation (required once)

Requirements on the PC:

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

- the game assets from the original PSP project:
  **https://github.com/jorgechavezxyz/hotline-psp** — clone/download it and
  use its `data/gmx` folder (tested revision `12466cd`). It contains
  `HotlineMiami.project.gmx`, `objects/`, `scripts/`, `sprites/`, `rooms/`,
  `fonts/`, `background/`, `sound/audio/`, and the original `.ogg` songs in
  `datafiles/`;
- optionally a separate music folder with the `.ogg` songs. If omitted,
  `prep.sh` uses `<data/gmx>/datafiles`.

Unzip `Hotline-a30.zip` on the PC and run from anywhere:

```
git clone https://github.com/jorgechavezxyz/hotline-psp
git -C hotline-psp checkout 12466cd
sh /path/to/Hotline Miami/.tools/prep.sh /path/to/hotline-psp/data/gmx
# or with an explicit music folder:
sh /path/to/Hotline Miami/.tools/prep.sh /path/to/hotline-psp/data/gmx /path/to/music-folder
# optional: write the prepared data somewhere else
sh /path/to/Hotline Miami/.tools/prep.sh /path/to/hotline-psp/data/gmx /path/to/music-folder --out /path/to/data-out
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
  copying over it keeps your saves and settings.

Expected layout on the SD card:

```
/mnt/SDCARD/Roms/A30PORTS/
  Hotline Miami.sh
  Hotline Miami/
    hotel-a30
    data/{meta.bin,rooms.bin,gfx.bin,sound.z,music/*.ogg,music/songs.txt}
    ...
```

### 3. Launch

Refresh/launch from the **spruceOS menu** (A30PORTS section). The launcher
changes into `Hotline Miami/` and runs `./hotel-a30 data`. It never touches MainUI
itself: launch from spruce, or through the project's build-test harness
(which stops MainUI first and restores it after exit). Do not start it from
a shell while MainUI is running.

If the data is missing, `Hotline Miami.sh` prints a clear error telling you which
files are absent and to run `prep.sh` on a PC first.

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
  updating.
- `log.txt` — each run's log, rotated to `log-prev.txt` at start. The game
  writes its own log; the launcher does **not** redirect stdout into it.
- `controls.txt` — optional control tuning overrides.
- `/tmp/hotline-a30-launcher.log` — launcher trace (`HOTLINE_LAUNCHER_LOG`
  overrides). Not on the SD card.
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

- **"game data has not been prepared"** — run `prep.sh` on the PC (see above)
  and make sure `Hotline Miami/data/{meta.bin,rooms.bin,gfx.bin,sound.z,music/songs.txt}`
  exist on the card.
- **"missing executable"** or permission errors — some unzip tools drop the
  executable bit: `chmod +x Hotline Miami.sh Hotline Miami/hotel-a30 Hotline Miami/.tools/prep.sh
  Hotline Miami/.tools/mksongs-host`.
- **Game starts then exits / black screen** — check `Hotline Miami/log.txt` and
  `/tmp/hotline-a30-launcher.log`. Verify the device has SDL2/GLES2 in
  `/usr/miyoo/lib`.
- **No sound** — check `AUDIODEV`/spruce audio setup; the game logs audio
  init and music decode lines in `log.txt`. Ensure `data/sound.z` and
  `data/music/songs.txt` exist.
- **`prep.sh` refuses input** — make sure you pass the `HotlineMiami.gmx`
  folder itself (not its parent/zip) and a folder containing `.ogg` music
  files; on failure no partial output is installed.

## Licensing (summary — see `NOTICE.md`)

This is an unofficial, non-commercial fan port, not affiliated with or
endorsed by Dennaton Games or Devolver Digital. *Hotline Miami* and its
assets/music belong to their respective owners. The upstream PSP port
(`https://github.com/jorgechavezxyz/hotline-psp`) has **no LICENSE file**, and the community
`HotlineMiami.gmx` source is **not open source** and is licensed for
non-commercial use only. The prebuilt `hotel-a30` binary includes translated
game logic derived from that source, and `prep.sh` produces private data from
your own files. Keep this package and any prepared data private; never
redistribute game assets, music, generated C++, or prepared `data/`. A public
release requires permission from the upstream PSP author and compliance with
the rights holders' terms.
