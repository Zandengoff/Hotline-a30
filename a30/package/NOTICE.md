# Notices, provenance and licenses

This package contains **no prepared `data/` files, saves, or generated game C++
source files**, but it **does include the GMX project source** in
`Hotline Miami/gmx/` (the GameMaker: Studio 1.4 source and its sprites, sounds
and OGG music from **https://github.com/Pi0h1/HotlineMiami.gmx** at commit
`d7dc510`). **License pointer:** see
**https://github.com/Pi0h1/HotlineMiami.gmx** for the GMX source/asset terms
(not open source; non-commercial, free distribution of compiled projects only;
Hotline Miami copyright Dennaton Games). This package grants no additional
license. Prepared `data/` (`meta.bin`, `rooms.bin`, `gfx.bin`, `sound.z`,
`music/*.mp3` or `music/*.ogg`, `music/songs.txt`) is generated privately on
first launch from the bundled GMX source (or a user-supplied GMX/PSP source)
or on a PC with `prep.sh`; keep prepared data private.

*Hotline Miami* — Copyright 2012 Dennaton Games. All rights reserved.
Published by Devolver Digital. *Hotline Miami* and related names/logos/assets
are trademarks and copyrights of their respective owners. This is an
unofficial fan port, not affiliated with or endorsed by Dennaton Games,
Devolver Digital, or the Hotline Miami community source maintainers.

## Upstream provenance and licensing

| Component | Role | Source / license |
|---|---|---|
| `hotline-psp` PSP port | Runtime (engine, controls, layout, mixer, saves), GameMaker GML translator, data exporters, prompt art | `https://github.com/jorgechavezxyz/hotline-psp` @ `12466cd`. **No LICENSE file is present in the upstream repository.** Used here as a private base for a personal port. No permission for public redistribution has been obtained. |
| `HotlineMiami.gmx` community source | GameMaker: Studio 1.4 project used to produce the translated game logic in `hotel-a30`, converted on first run/prep to `data/`; **included** at `Hotline Miami/gmx/` | `https://github.com/Pi0h1/HotlineMiami.gmx` @ `d7dc510`. **License/terms:** see **https://github.com/Pi0h1/HotlineMiami.gmx**; its README states it is **not open source**: no commercial use, no selling or compensation; recreational/educational use and free distribution of compiled projects only; Hotline Miami © 2012 Dennaton Games, used under those community terms. No additional license is granted. |
| A30 port code | A30 platform layer (`a30_main.cpp`, `a30_input.cpp`, `a30_audio.cpp`), first-run PSP/GMX asset converter (`a30_extract.cpp`, `a30_extract.h`, `a30_font.h`), GLES2 renderer (`gfx_gles.cpp`, `gfx_atlas.h`), A30 prompt art (`a30_art.py`, `export_pack_a30.py`), GLES2 atlas exporter (`export_gles.py`), `mksongs.cpp`, `prep.py`, launcher and packaging | Written for this private port, derived from the `hotline-psp` runtime/tools above. `a30_font.h` is the public-domain 8x8 font from PaperBoat (`src/port/A30Font.h`, after `font8x8_basic.h` by Daniel Hepper / IBM VGA by Marcel Sondaar). No separate public license is granted; treat as private/personal use only, subject to the upstream terms. |
| `hotel-a30` (prebuilt ARMv7 binary) | Stripped A30 executable: ported runtime + translated Hotline Miami game code + GLES2 renderer + first-run asset converter + MP3 decoder, linked dynamically to device SDL2/GLES2/zlib | Built from the sources above (including the CC0 minimp3 decoder). The binary contains compiled translated game logic from the community `.gmx` source. No generated game C++ source is shipped in this package. Private/personal use only; public distribution requires permission from the upstream PSP author and compliance with the game rights holders' terms. |
| `.tools/` preparation tools | `prep.py`, `export_pack_a30.py`, `a30_art.py`, `export_gles.py`, `sounds.py`, `project.py`, `gml.py`, `psp_art.py`, `mksongs-host`, `mksongs.cpp`, `stb_vorbis.c`, `stb_vorbis.h`, `stb_vorbis-granulepos-neg1.patch`, `THIRD_PARTY.md` | Adapted/bundled from `hotline-psp` tools and the A30 port work above; used on the PC with the bundled GMX project or a user-supplied GMX/PSP source. See the component table below. |
| stb_vorbis v1.25 | Ogg Vorbis decoder: compiled into `hotel-a30` for music playback, into `mksongs-host` for sample counting, and shipped as source for fallback building | `nothings/stb` (`stb_vorbis.c`, blob `ca371fce974f5ace7a050a73a1047f1059546343`). Dual-licensed **MIT / Public Domain** (see `LICENSES/stb_vorbis.txt`). `stb_vorbis-granulepos-neg1.patch` is a local one-line bug fix (accept legal Ogg header granule position `-1`), applied at build time to a temporary copy; the vendored `.c` is unchanged. |
| stb_image v2.34 | PNG decoder compiled into `hotel-a30` for first-run GMX sprite/font/background images | `https://github.com/nothings/stb` (`stb_image.h`). Dual-licensed **MIT / Public Domain** (see `LICENSES/stb_image.txt`). |
| minimp3 | MP3 decoder compiled into `hotel-a30` for the PSP release soundtrack copied by first-run setup | `https://github.com/lieff/minimp3` (`minimp3.h`). **CC0 1.0 Universal / public domain** (see `LICENSES/minimp3.txt`). |
| SDL2 | Window/GLES2 context, input, audio (device system libraries; **not bundled** in this package) | Linked dynamically from `/usr/miyoo/lib` on the A30. SDL2 is zlib-licensed; notice in `LICENSES/sdl2.zlib.txt`. |
| zlib | `sound.z` compression (device `libz.so.1`; not bundled) and Python's stdlib | zlib license; notice in `LICENSES/zlib.zlib.txt`. |

## What is and is not in this package

- **Not included:** prepared `data/` files (`meta.bin`, `rooms.bin`, `gfx.bin`,
  `pix.bin`, `sound.z`, `songs.txt`), generated C++ sources, or save files.
- **Included:** launcher `Hotline Miami.sh`; stripped prebuilt `hotel-a30`;
  PC-side `prep.sh` + `.tools/` (including a compiled x86_64 Linux
  `mksongs-host` binary, ~94 KB); documentation and license notices
  (`NOTICE.md`, `LICENSES/`); and the bundled GMX source `Hotline Miami/gmx/`
  (`HotlineMiami.project.gmx`, `sprites/`, `background/`, `fonts/`, `rooms/`,
  `objects/`, `sound/`, `datafiles/*.ogg`, `README.md`) from
  **https://github.com/Pi0h1/HotlineMiami.gmx** @ `d7dc510`.
- **Prepared privately by the user:** everything under `Hotline Miami/data/`,
  either by first-run setup on the A30 from the bundled/other GMX project or
  optional PSP release zip, or on a PC with `prep.sh`. Keep prepared data
  private and follow the GMX terms at
  **https://github.com/Pi0h1/HotlineMiami.gmx**.
- **Public release:** this package is for private/personal use. A public
  release requires explicit permission from the `hotline-psp` author,
  compliance with the Hotline Miami rights holders' terms, and review of the
  notices above. This notice is engineering provenance, not legal advice.

## Third-party details

### stb_vorbis

- Version v1.25 (2026-11-19 revision vendored in the project at
  `spike/a30/third_party/stb_vorbis.c`).
- License: MIT or Public Domain (dual, choose either); full text in
  `LICENSES/stb_vorbis.txt`.
- Local patch `stb_vorbis-granulepos-neg1.patch`: lets pages with the legal
  Ogg granule position `-1` through to stb_vorbis's existing `-1` handling, so
  12 of the 23 original songs (whose header page uses `-1`) decode. Applied
  only to a temp copy when building from source; no behavior change for
  seeking (the A30 port never seeks; loops by sample count).

### stb_image

- Version v2.34 from <https://github.com/nothings/stb> (`stb_image.h`).
- License: MIT or Public Domain (dual, choose either); full text in
  `LICENSES/stb_image.txt`.
- Compiled into `hotel-a30` only for decoding PNGs from a GMX project during
  first-run extraction; the PSP zip path reads its own texture data.

### HotlineMiami.gmx source

- Source: **<https://github.com/Pi0h1/HotlineMiami.gmx>** (`Source/GameMaker Studio 1.4`, commit `d7dc510`), included at `Hotline Miami/gmx/`.
- License/terms: **https://github.com/Pi0h1/HotlineMiami.gmx** (not open source; non-commercial; copyright Dennaton Games). No separate license text is granted by this package.
- Includes the GameMaker project code, sprites, backgrounds, fonts, rooms, sound effects/WAVs and OGG music.

### minimp3

- Single-header MP3 decoder from <https://github.com/lieff/minimp3>.
- License: CC0 1.0 Universal / public domain dedication; full text in
  `LICENSES/minimp3.txt`.
- Used only to decode the MP3 music files copied from the PSP release zip by
  the A30's first-run setup; no MP3 audio is bundled in this package.

### SDL2 and zlib

- The A30 device firmware provides `libSDL2-2.0.so.0` and `libz.so.1`; this
  package does not ship them. The notices in `LICENSES/sdl2.zlib.txt` and
  `LICENSES/zlib.zlib.txt` are retained for completeness.
- PC-side preparation requires Python 3 with numpy and Pillow on the user's
  PC. Those packages are not bundled and remain under their own licenses.

### No warranty

The package is provided "as is", without warranty of any kind, for private
personal use. See the upstream components for their terms.
