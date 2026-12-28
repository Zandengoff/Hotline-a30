# Hotline Miami — Miyoo A30

A Miyoo A30 port of [Hotline Miami](https://store.steampowered.com/app/219150/Hotline_Miami/),
built on the runtime, GameMaker translator and asset pipeline from
[jorgechavezxyz/hotline-psp](https://github.com/jorgechavezxyz/hotline-psp), the
original PSP port.

> [!IMPORTANT]
> **AI Disclosure — this is a heavily AI-assisted port.**
>
> The A30 platform layer, GLES2 renderer, input mapping, audio backend, packaging
> tools, launcher, and this documentation were produced largely with AI coding
> agents under human direction, review, and hardware testing.
>
> AI-generated code can be incorrect, insecure, incomplete, or incompatible
> with your device or setup. Treat this port as experimental. The human
> maintainer is responsible for what is published here, but no warranty of any
> kind is provided. Review the code before relying on it.
>
> This is an unofficial, non-commercial fan port. It is **not** endorsed by,
> affiliated with, or supported by Dennaton Games, Devolver Digital, or the
> `hotline-psp` maintainers. If you are not comfortable with AI-generated code,
> use the original game or the upstream PSP project instead.

## What this is

- A port of Hotline Miami to the **Miyoo A30** (ARMv7-A, Mali-400 GLES2,
  480×640 portrait panel, glibc 2.23 / Linux 3.4, spruceOS).
- **No game assets, music, or generated game C++ are included.** The game
  assets are available from the original PSP project:
  **https://github.com/jorgechavezxyz/hotline-psp** (the GameMaker project,
  sounds and music are in `data/gmx/`).
- The desktop/Mac/PSP builds are left intact; all A30 work is in the A30
  platform layer, GLES2 backend and data-free package.
- Not affiliated with Dennaton Games, Devolver Digital, or the upstream PSP
  maintainers.

## A30 port features

- **Full GLES2 renderer for the Mali-400**, with batched drawing, surfaces,
  blending/fog modes and a 480×270 canvas rotated and stretched to the full
  640×480 landscape panel.
- **Tile-layer textures** are baked once per room into merged, padded chunk
  textures with bilinear filtering, avoiding per-tile seams and white-dot
  bleed while staying on the GPU for 60 fps gameplay.
- **60 Hz fixed-step game loop** with replay-verified deterministic game logic
  and matching ARM checksums.
- **Audio** through SDL2/ALSA, with Ogg Vorbis music decoded on a dedicated
  thread via patched `stb_vorbis`, or the PSP release's MP3 music decoded via
  the bundled CC0 `minimp3`; sound effects use the port's compressed sound
  pack.
- **Input**: analog stick movement, face-button aiming, R1 attack, L1
  pickup/throw, three layouts (Modern, Classic, D-Pad), and A30 prompt art.
  Physical **A** also activates arrow-marked interaction points (and pauses
  movement for that press).
- **Saves and clean exit**: atomic `save.dat`, rotated logs, clean return to
  spruceOS from Menu.
- **First-run setup**: put either the Hotline Miami PSP release zip (or its
  extracted `PSP/GAME/HOTLINE/data` folder) or the GMX source project
  (`HotlineMiami.project.gmx` + `datafiles/*.ogg`) in the game folder and the
  A30 converts it on first launch into the private `data/` directory. The
  setup screen shows progress over a scattered collage of the game's mask
  portraits. A GMX project is preferred when present (full-quality original
  PNG/OGG/WAV conversion).
- **Data-free package**: prebuilt stripped ARMv7 binary, launcher, on-device
  first-run setup, and PC-side `prep.sh` that converts `data/gmx`; no assets
  or generated game C++ are shipped.

## Install

### Requirements

| | |
| --- | --- |
| Device | Miyoo A30 running spruceOS |
| Card | SD card with `/mnt/SDCARD/Roms/A30PORTS/` |
| Assets build | PC with Python 3, `numpy`, `Pillow` (Linux x86_64 recommended) |
| Game assets | Download from the original PSP project: <https://github.com/jorgechavezxyz/hotline-psp> |

### Game assets

The game assets are **not included in this repository or release zip**.
Download them from the original PSP project:

**https://github.com/jorgechavezxyz/hotline-psp**

The tested revision is `12466cd`; the GameMaker source/assets are in its
`data/gmx/` folder (the folders `data/gmx/objects/`, `scripts/`, `sprites/`,
`rooms/`, `fonts/`, `background/`, `sound/audio/` and the music `.ogg` files
in `datafiles/`). That folder (containing `HotlineMiami.project.gmx`) can be
converted by the A30's first-run setup directly on the device. The project
also publishes a **PSP release zip** (`HotlineMiami-PSP-v1.3.zip` is the
tested one: <https://github.com/jorgechavezxyz/hotline-psp/releases>) whose
`PSP/GAME/HOTLINE/data` files the first-run setup can convert as well.

### Steps (first-run setup on the A30 — no PC data prep needed)

1. Download `Hotline-a30.zip` from this repository's
   [Releases](../../releases/latest).
2. Get one asset source from <https://github.com/jorgechavezxyz/hotline-psp>:
   either the **PSP release zip** (`HotlineMiami-PSP-v1.3.zip` from its
   releases) or the **GMX source folder** (`data/gmx`, containing
   `HotlineMiami.project.gmx`, `sprites/`, `rooms/`, `fonts/`, `background/`,
   `sound/` and `datafiles/*.ogg`; the community repo is
   <https://github.com/Pi0h1/HotlineMiami.gmx>).
3. Extract `Hotline-a30.zip` into `/mnt/SDCARD/Roms/A30PORTS/`.
4. Copy the asset source into `/mnt/SDCARD/Roms/A30PORTS/Hotline Miami/`:
   - the PSP zip (`HotlineMiami-PSP-v1.3.zip`; it may also sit next to the
     game folder in `A30PORTS/`), or its extracted
     `PSP/GAME/HOTLINE/data/` folder; **or**
   - the GMX project folder, e.g. `Hotline Miami/HotlineMiami.gmx/` or
     `Hotline Miami/gmx/`, or its contents directly in `Hotline Miami/`
     (`HotlineMiami.project.gmx` + `sprites/` ...), or a
     `hotline-psp/` checkout so `Hotline Miami/hotline-psp/data/gmx/` exists.
5. Launch **Hotline Miami** from **Games → Ports** in spruceOS. The first-run
   setup screen converts the source into `Hotline Miami/data/` (A30 prompt
   badges, A30 title wordmark, GLES2 atlas, rooms, sounds and music). A GMX
   project is preferred when both are present and produces full-quality
   PNG/OGG data (about 600 MB free during setup); the PSP zip path uses the
   release's palette textures and MP3s (about 300 MB free). Several minutes
   and no power-off are needed during setup. Later launches go straight to
   the game and `save.dat` is preserved. The source can be deleted afterwards.

### Alternative: prepare data on a PC from `data/gmx`

For the full-quality PC conversion (original `data/gmx` PNGs and OGG music):

1. Clone the PSP project at the tested revision:

   ```sh
   git clone https://github.com/jorgechavezxyz/hotline-psp
   git -C hotline-psp checkout 12466cd
   ```

2. Extract `Hotline-a30.zip` into `/mnt/SDCARD/Roms/A30PORTS/` (or anywhere
   on the PC).
3. Run `prep.sh` from the extracted package, passing the PSP project's
   `data/gmx` folder:

   ```sh
   sh "/path/to/Hotline Miami/.tools/prep.sh" /path/to/hotline-psp/data/gmx
   ```

   This creates `Hotline Miami/data/` next to the launcher. If you prepared it
   elsewhere with `--out DIR`, copy the contents of `DIR` into
   `/mnt/SDCARD/Roms/A30PORTS/Hotline Miami/data/`. PC prep requires Python 3
   with `numpy` and `Pillow` and about 400 MB free space.
4. Launch **Hotline Miami** from **Games → Ports** in spruceOS.

Expected layout on the SD card:

```
/mnt/SDCARD/Roms/A30PORTS/
  Hotline Miami.sh
  Hotline Miami/
    hotel-a30
    data/                    # prepared privately on device or PC
      meta.bin
      rooms.bin
      gfx.bin
      sound.z
      music/
        *.mp3 (first-run) or *.ogg (PC prep)
        songs.txt
    README.md
    NOTICE.md
    LICENSES/
    .tools/prep.sh
    # optionally HotlineMiami-PSP-v1.3.zip or a GMX project folder for first-run setup
```

The first title-screen visit generates menu artwork from the game's own data at
`/mnt/SDCARD/Roms/A30PORTS/Imgs/Hotline Miami.png` and `.qoi` (existing custom
artwork is left untouched).

## Controls

Physical face-button diamond: **X up, Y left, A right, B down**. L1/R1
shoulders, L2/R2 triggers, D-pad, Start, Select, Menu.

| Input | In game |
| --- | --- |
| Left analog stick | Move (Modern/D-Pad layouts: full 360°; Classic: 8-way walking). Aim follows movement unless aiming with face buttons. |
| A / B / X / Y | Aim in 8 directions by physical diamond position. A also activates arrow-marked interaction points (like R1; movement pauses for that press), confirms/talks/restarts; B backs out/cancels. Prompts show A/B/X/Y badges. |
| R1 (or R2) | Attack / shoot; also finishes downed enemies. |
| L1 (or L2) | Tap to pick up / throw a weapon; hold to look ahead (and strafe). |
| D-pad up | Lock-on (hold in Classic, tap in Modern/D-Pad). |
| D-pad down | Execute / ground finisher. |
| D-pad left/right | Classic look direction; menu movement. In the D-Pad layout the D-pad walks and the stick emulates D-pad up/down/left. |
| Start | Pause menu. |
| Select | Restart after death (A also restarts when dead). |
| Menu | Quit cleanly to the launcher/spruceOS. |

The title-screen Controls page has three layouts: **Modern** (default on first
run, aim assist on), **Classic**, and **D-Pad**. L2/R2 are alternates for
L1/R1. Optional tuning (`assist`, deadzone, timing thresholds) can be placed in
`Hotline Miami/controls.txt` next to the binary.

## Build from source

### Requirements

- Linux x86_64 PC with Python 3.8+ and `numpy` + `Pillow`
- Docker with the shared **`a30-toolchain:latest`** image (GCC 13.3 ARMv7
  hard-float toolchain, A30 sysroot and SDL2 headers)
- `git`, `readelf`/`file`, `zip`/`unzip`, `sh`
- The upstream PSP project checkout, used both as the build runtime and as the
  source of the game assets:

```sh
git clone https://github.com/jorgechavezxyz/hotline-psp upstream/hotline-psp
git -C upstream/hotline-psp checkout 12466cd
python3 -m pip install --user numpy pillow
```

### Build

From the repository root:

```sh
# 1. Build hotel-a30 (and the test binaries) from the PSP runtime + assets
sh spike/a30/build_a30.sh

# 2. Optional: ELF / GLIBC gate
sh spike/a30/gate.sh spike/a30/bin/hotel-a30 spike/a30/bin/hotel-bench \
  spike/a30/bin/probe_input spike/a30/bin/probe_visual

# 3. Build the host song counter used by prep (needs gcc/g++ and patch)
mkdir -p spike/a30/bin /tmp/hm-stb
cp spike/a30/third_party/stb_vorbis.c /tmp/hm-stb/stb_vorbis.c
(cd /tmp/hm-stb && patch -p1 < "$OLDPWD/spike/a30/third_party/stb_vorbis-granulepos-neg1.patch")
gcc -O2 -I spike/a30/third_party -c /tmp/hm-stb/stb_vorbis.c -o /tmp/hm-stb/stb_vorbis.o
g++ -O2 -I spike/a30/third_party spike/a30/tools/mksongs.cpp \
  /tmp/hm-stb/stb_vorbis.o -o spike/a30/bin/mksongs-host -lm

# 4. Build the data-free package and Hotline-a30.zip
sh a30/build.sh

# 5. Host end-to-end package test (uses the PSP repo's data/gmx)
sh a30/tools/test_package.sh
```

The package lands in `a30/dist/Hotline-a30.zip`. Build scripts expect the
upstream PSP project at `upstream/hotline-psp`; override the shared toolchain
root with `A30BUILD=/path/to/a30build` (default `$HOME/a30build`). `a30/pins.env`
contains the exact hashes of the reference build; if you rebuild `mksongs-host`
or the ARM binaries with a different compiler/toolchain, update the expected
hashes (or override the `EXPECT_*` environment variables) before running
`a30/build.sh`.

Technical notes and implementation details:
[`docs/A30.md`](docs/A30.md) · GLES2 backend notes:
[`spike/gl/README.md`](spike/gl/README.md) · package and prep details:
[`a30/package/README.md`](a30/package/README.md).

## Known limitations

- This is a work-in-progress, AI-assisted port; test on your own device and
  keep a backup of your saves.
- The Mali-400 is OpenGL ES 2.0 only; some rotated pixel-art sampling shimmer
  may remain, and the credits glow uses a reduced-resolution layer by default
  to hold 60 fps.
- The package is data-free: you must obtain the PSP release zip or `data/gmx`
  from the original PSP project and prepare `data/` (on-device first-run
  setup or PC `prep.sh`) before playing.
- First-run setup from the PSP release uses its palette textures (slightly
  lower color depth on a few large sprites) and MP3 music; first-run setup
  from a GMX project (or PC `prep.sh` from `data/gmx`) uses the original
  PNG/OGG assets and gives the full-quality data.
- Not tested on A30 operating systems other than spruceOS.

## Upstream and credits

- [jorgechavezxyz/hotline-psp](https://github.com/jorgechavezxyz/hotline-psp)
  — original PSP port, runtime, GameMaker translator, asset exporters and
  A30 game-asset download source (pinned at `12466cd`)
- [Pi0h1/HotlineMiami.gmx](https://github.com/Pi0h1/HotlineMiami.gmx) —
  community GameMaker source used by the PSP project (pinned at `d7dc510`)
- [nothings/stb](https://github.com/nothings/stb) — `stb_vorbis` Ogg Vorbis
  decoder and `stb_image` PNG decoder for first-run GMX extraction (MIT /
  Public Domain)
- [lieff/minimp3](https://github.com/lieff/minimp3) — MP3 decoder for the
  PSP release soundtrack on first-run setup (CC0 / Public Domain)
- Hotline Miami was created by Jonatan Söderström and Dennis Wedin (Dennaton
  Games) and published by Devolver Digital. The game, its art and its music
  belong to their respective owners. Buy the game:
  <https://store.steampowered.com/app/219150/Hotline_Miami/>.

## Licensing

This repository contains **no game assets, music, or generated game C++**.
The prebuilt binary shipped in release zips contains compiled translated game
logic derived from the community game project plus the CC0/minimp3 decoder, and
the first-run setup / preparation tools produce private data from assets you
download separately. The upstream PSP project has **no LICENSE file**, and the
community GameMaker source is **not open source** and is licensed for
non-commercial use only. No public license is granted for this port's code; a
public release requires permission from the `hotline-psp` author and
compliance with the game rights holders' terms.

See [`NOTICE.md`](NOTICE.md) and [`LICENSES/`](LICENSES/) for provenance and
third-party license texts. This is engineering provenance, not legal advice.
