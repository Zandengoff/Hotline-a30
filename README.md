# Hotline Miami — Miyoo A30

A Miyoo A30 port of [Hotline Miami](https://store.steampowered.com/app/219150/Hotline_Miami/),
built on the runtime, GameMaker translator and asset pipeline from
[jorgechavezxyz/hotline-psp](https://github.com/jorgechavezxyz/hotline-psp), the
original PSP port.

This repository is the standalone A30 port. The upstream PSP project, its
assets and its releases live here:
**https://github.com/jorgechavezxyz/hotline-psp**

> [!IMPORTANT]
> **AI Disclosure — this is a heavily AI-assisted port.**
>
> The A30 platform layer, GLES2 renderer, input mapping, audio backend,
> first-run extraction tools, packaging tools, launcher, and this documentation
> were produced largely with AI coding agents under human direction, review,
> and hardware testing.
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
- **GMX project source included.** The GameMaker: Studio 1.4 project from
  **https://github.com/Pi0h1/HotlineMiami.gmx** (commit `d7dc510`) is bundled
  in `gmx/` and in the release package under `Hotline Miami/gmx/`, so
  first-run setup works without a separate asset download. See
  **https://github.com/Pi0h1/HotlineMiami.gmx** for its license/terms.
- **No prebuilt `data/` or generated game C++ is shipped.** The release
  contains the stripped A30 binary and the GMX source; `data/` is generated
  privately on first launch (or with PC `prep.sh`). The PSP project
  (**https://github.com/jorgechavezxyz/hotline-psp**) is the runtime build
  source and also hosts the original assets and a secondary PSP release zip.
- The PSP runtime is kept read-only in `upstream/hotline-psp` (cloned
  separately, not tracked); all A30 work lives in `spike/a30/`, `spike/gl/`,
  `a30/` and the bundled `gmx/` source.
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
- **First-run setup**: the release includes the GMX project in
  `Hotline Miami/gmx/`; on first launch the A30 converts it into the private
  `data/` directory with a progress screen over a collage of the game's mask
  portraits. A GMX project is preferred when present (full-quality original
  PNG/OGG/WAV conversion); an external PSP release zip (or its extracted
  `PSP/GAME/HOTLINE/data` folder) is supported as a secondary fallback.
- **Self-contained package, no prepared data**: prebuilt stripped ARMv7
  binary, launcher, bundled GMX source, on-device first-run setup, and
  PC-side `prep.sh` that converts `gmx/`; no `data/` or generated game C++ is
  shipped.

Technical notes and verified results: [`docs/A30.md`](docs/A30.md)

## Install

### Asset requirements

| | |
| --- | --- |
| Game | Hotline Miami (original game assets) |
| Primary asset source (GMX) | **Included in this repository (`gmx/`) and the release**; upstream: **<https://github.com/Pi0h1/HotlineMiami.gmx>** (`Source/GameMaker Studio 1.4/`, tested commit `d7dc510`; license/terms at that URL) |
| Secondary asset source (PSP release zip) | <https://github.com/jorgechavezxyz/hotline-psp/releases> (`HotlineMiami-PSP-v1.3.zip`) |
| Device | Miyoo A30 running spruceOS |
| Storage | SD card with `/mnt/SDCARD/Roms/A30PORTS/`; about 600 MB free for the GMX path or 300 MB free for the PSP zip path during first-run setup |

1. Download `Hotline-a30.zip` from this repository's
   [Releases](https://github.com/Zandengoff/hotline-a30/releases). It
   includes the GMX source in `Hotline Miami/gmx/` (from
   **https://github.com/Pi0h1/HotlineMiami.gmx** at commit `d7dc510`; see
   that repository for the source license/terms).
2. Extract `Hotline-a30.zip` into `/mnt/SDCARD/Roms/A30PORTS/`. No separate
   asset download is required: the bundled `Hotline Miami/gmx/` contains
   `HotlineMiami.project.gmx`, `sprites/`, `background/`, `fonts/`, `rooms/`,
   `objects/`, `sound/` and `datafiles/*.ogg`.
3. Launch **Hotline Miami** from **Games → Ports** in spruceOS. The first-run
   setup screen converts the bundled GMX source into `Hotline Miami/data/`
   (A30 prompt badges, title wordmark, GLES2 atlas, rooms, sounds and music).
   **GMX is the primary and preferred source** and gives full-quality PNG/OGG
   data. This takes several minutes; do not power off while it runs. Later
   launches skip setup and `save.dat` is preserved. The bundled GMX folder
   can be deleted after `data/` is prepared if you want to save space.

If you want to supply your own assets instead, copy either a GMX project
folder (from **https://github.com/Pi0h1/HotlineMiami.gmx**, e.g.
`HotlineMiami.gmx/` or `gmx/`, or its contents directly in `Hotline Miami/`)
or the **secondary PSP release zip** `HotlineMiami-PSP-v1.3.zip` from
<https://github.com/jorgechavezxyz/hotline-psp/releases> (or its extracted
`PSP/GAME/HOTLINE/data/` folder) into `Hotline Miami/`. The GMX path is
preferred when present; the PSP zip is the smaller fallback using palette
textures and MP3s.

Expected layout:

```
A30PORTS/
  Hotline Miami.sh
  Hotline Miami/
    hotel-a30
    data/                    # prepared privately on first launch
      meta.bin
      rooms.bin
      gfx.bin
      sound.z
      music/
        *.mp3 (PSP zip) or *.ogg (GMX)
        songs.txt
    gmx/                     # bundled GMX source (first-run setup uses this)
    README.md
    NOTICE.md
    LICENSES/
    .tools/
    # optionally remove gmx/ and supply your own GMX folder or PSP zip
```

For off-device preparation from `data/gmx`, a PC-side
[`prep.sh`](a30/package/README.md) is also included in the package. The first
title-screen visit generates menu artwork from the game's own data at
`/mnt/SDCARD/Roms/A30PORTS/Imgs/Hotline Miami.png` and `.qoi` (existing custom
artwork is left untouched).

## Controls

Physical face-button diamond: **X up, Y left, A right, B down**. L1/R1
shoulders, L2/R2 triggers, D-pad, Start, Select, Menu.

| Input | In game |
| --- | --- |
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

The title-screen Controls page has three layouts: **Modern** (default on first
run, aim assist on), **Classic**, and **D-Pad**. L2/R2 are alternates for
L1/R1. Optional tuning (`assist`, deadzone, timing thresholds) can be placed in
`Hotline Miami/controls.txt` next to the binary.

## Build from source

The A30 build needs the shared **`a30-toolchain:latest`** Docker image (GCC
13.3 ARMv7 hard-float toolchain, A30 sysroot and SDL2 headers), a host with
Python 3.8+ and `numpy` + `Pillow`, and the upstream PSP project:

```sh
git clone https://github.com/jorgechavezxyz/hotline-psp upstream/hotline-psp
git -C upstream/hotline-psp checkout 12466cd
sh spike/a30/build_a30.sh
sh a30/tools/build_mksongs_host.sh
sh a30/build.sh
```

Full requirements, package layout and test commands:
[`a30/README.md`](a30/README.md) · package and prep details:
[`a30/package/README.md`](a30/package/README.md) · GLES2 backend notes:
[`spike/gl/README.md`](spike/gl/README.md)

`a30/pins.env` contains the exact hashes of the reference build; rebuilds with
a different compiler/toolchain need the expected hashes updated (or the
`EXPECT_*` environment variables overridden).

## Known limitations

- This is a work-in-progress, AI-assisted port; test on your own device and
  keep a backup of your saves.
- The Mali-400 is OpenGL ES 2.0 only; some rotated pixel-art sampling shimmer
  may remain, and the credits glow uses a reduced-resolution layer by default
  to hold 60 fps.
- No prepared `data/` is bundled: the release includes the GMX source and
  generates `data/` privately on first launch (or with PC `prep.sh`). The
  bundled GMX source and assets are under the Pi0h1 repository terms
  (non-commercial; see **https://github.com/Pi0h1/HotlineMiami.gmx**).
- The primary GMX source (or PC `prep.sh` from `data/gmx`) uses the original
  PNG/OGG assets and gives full-quality data. The secondary PSP release zip
  path uses its palette textures (slightly lower color depth on a few large
  sprites) and MP3 music.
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

**GMX source license:** the bundled `gmx/` folder (and `Hotline Miami/gmx/` in
the release zip) comes from
**https://github.com/Pi0h1/HotlineMiami.gmx** at commit `d7dc510`. See that
repository for the license and terms: it is **not open source**; use is
permitted for recreational/educational purposes and free compiled
distribution only, with no commercial use or compensation; Hotline Miami is
copyright Dennaton Games and the source is used under those community terms.
This project grants no additional license for the GMX source or game assets.

The prebuilt binary shipped in release zips contains compiled translated game
logic derived from the GMX project plus the CC0/minimp3 decoder, and the
first-run setup / preparation tools produce private `data/` from the bundled
GMX (no prebuilt `data/` or generated game C++ is shipped). The upstream PSP
project has **no LICENSE file**. No public license is granted for this port's
code; a public release requires permission from the `hotline-psp` author and
compliance with the game rights holders' terms.

See [`NOTICE.md`](NOTICE.md) and [`LICENSES/`](LICENSES/) for provenance and
third-party license texts. This is engineering provenance, not legal advice.
