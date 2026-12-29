# Hotline Miami on the Miyoo A30

ARMv7 port of Hotline Miami for the Miyoo A30 (Allwinner A33, Mali-400,
480×640 panel, glibc 2.23 / Linux 3.4, spruceOS).

The port keeps the upstream PSP runtime read-only in `upstream/hotline-psp`
(cloned separately) and keeps all A30-specific work here and under `spike/`.
The package bundles the GMX project source in `gmx/` (from
<https://github.com/Pi0h1/HotlineMiami.gmx> @ `d7dc510`; see that URL for the
source/license terms) and copies it to `Hotline Miami/gmx/` in the release, so
first-run setup works without a separate download. No prepared `data/` is
shipped; `prep.sh` can also convert the GMX source on a PC, and an external
PSP release zip is supported as a secondary fallback.

## Layout

| Path | Purpose |
| --- | --- |
| `spike/a30/` | A30 platform layer (`a30_main.cpp`, input, audio, first-run extractor, controls, prompt art) |
| `spike/gl/` | GLES2 renderer for the Mali-400 (`gfx_gles.cpp`, atlas exporter, host harness) |
| `spike/a30/build_a30.sh` | Cross-builds `hotel-a30` and test binaries in `a30-toolchain:latest` |
| `spike/a30/gate.sh` | ELF / GLIBC / FMA gate for the ARM binaries |
| `gmx/` | Bundled GMX project source from Pi0h1/HotlineMiami.gmx @ `d7dc510` |
| `a30/build.sh` | Builds the package and `a30/dist/Hotline-a30.zip` |
| `a30/tools/build_package.py` | Staging, ARM strip, gate, generated-data checks and zip |
| `a30/tools/test_package.sh` | End-to-end host test of the built package |
| `a30/tools/test_first_run.sh` | Host test of the PSP-zip/folder and GMX extractors |
| `a30/tools/build_mksongs_host.sh` | Builds the host OGG sample counter for `prep.sh` |
| `a30/package/` | Launcher, README, notices, licenses and PC-side `prep.sh` tools |
| `a30/pins.env` | Reference hashes for binaries and prepared data |

## 1. Prerequisites

- Linux x86_64 host with `sh`, `git`, `python3`, `gcc`/`g++`, `patch`,
  `file`, `readelf` and `zip`/`unzip`
- Python 3.8+ with `numpy` and `Pillow` for `prep.sh` / asset export
- Docker with the shared **`a30-toolchain:latest`** image (GCC 13.3 ARMv7
  hard-float toolchain, A30 root filesystem, SDL2 headers, buster sysroot)
- The upstream PSP project checkout (used as the read-only runtime and
  asset source for the build):

```sh
git clone https://github.com/jorgechavezxyz/hotline-psp upstream/hotline-psp
git -C upstream/hotline-psp checkout 12466cd
```

For player downloads, the primary asset source is the GMX project
<https://github.com/Pi0h1/HotlineMiami.gmx> (`Source/GameMaker Studio 1.4/`
at `d7dc510`, mirrored at
<https://github.com/jorgechavezxyz/hotline-psp/tree/12466cd/data/gmx>); the
secondary source is the PSP release zip at
<https://github.com/jorgechavezxyz/hotline-psp/releases>.

## 2. Build the A30 binary

```sh
sh spike/a30/build_a30.sh
sh spike/a30/gate.sh spike/a30/bin/hotel-a30 spike/a30/bin/hotel-bench \
  spike/a30/bin/probe_input spike/a30/bin/probe_visual
```

`build_a30.sh` exports the A30 pack and GLES2 atlas from
`upstream/hotline-psp/data/gmx`, then cross-builds the binaries in
`spike/a30/bin/`. Override the shared toolchain root with
`A30BUILD=/path/to/a30build` (default `$HOME/a30build`) and the Docker image
with `A30_IMAGE`.

## 3. Build the host song counter

`prep.sh` uses a bundled x86_64 Linux `mksongs-host` to count OGG samples:

```sh
sh a30/tools/build_mksongs_host.sh
```

The script patches a temporary copy of `stb_vorbis.c` and compiles
`mksongs.cpp` with `gcc`/`g++`; pass an output path as the first argument to
write it elsewhere.

## 4. Build and test the package

```sh
sh a30/build.sh
sh a30/tools/test_package.sh

# optional: also test first-run extraction from a PSP release zip
HOTLINE_PSP_ZIP=/path/to/HotlineMiami-PSP-v1.3.zip sh a30/tools/test_package.sh

# or run the extractor tests directly (PSP zip and/or GMX project folder)
sh a30/tools/test_first_run.sh /path/to/HotlineMiami-PSP-v1.3.zip upstream/hotline-psp/data/gmx
```

`build_package.py`:

1. verifies pinned inputs from `pins.env` (`spike/a30/bin/hotel-a30` and
   `spike/a30/bin/mksongs-host`);
2. copies `a30/package/` (including all `LICENSES/*.txt`), the bundled prep
   tools from `spike/a30/`, `spike/gl/` and `upstream/hotline-psp/tools/`, and
   the tracked `gmx/` project into `a30/dist/A30PORTS/` (`Hotline Miami/gmx/`);
3. strips `hotel-a30` with `a30-toolchain:latest` and runs the ELF/GLIBC gate;
4. rejects prepared data and generated files (`data/`, `meta.bin`,
   `rooms.bin`, `gfx.bin`, `pix.bin`, `sound.z`, `songs.txt`, saves, logs,
   MP3s), `__pycache__` and `.pyc` in the staged tree/zip;
5. writes the deterministic `a30/dist/Hotline-a30.zip`.

`test_package.sh` extracts the zip, checks permissions/syntax and the bundled
GMX source, runs `prep.sh` from the extracted package against its bundled
`gmx/`, verifies the prepared data hashes, the 23 copied OGGs, temp cleanup
and bad-input handling, checks that the launcher passes missing `data/`
through to `hotel-a30`'s first-run setup, and runs `test_first_run.sh` for the
GMX project (and a PSP release zip when `HOTLINE_PSP_ZIP` is set).

## 5. Install

Extract `a30/dist/Hotline-a30.zip` (or the release asset `Hotline-a30.zip`)
into `/mnt/SDCARD/Roms/A30PORTS/`; it includes `Hotline Miami/gmx/` for the
on-device first-run setup. Follow
[`package/README.md`](package/README.md):

```
A30PORTS/
  Hotline Miami.sh
  Hotline Miami/
    hotel-a30
    gmx/               # bundled GMX source (Pi0h1/HotlineMiami.gmx @ d7dc510)
    data/              # prepared privately on first launch or with prep.sh
    ...
```

The first launch converts the bundled GMX project (or any GMX project / PSP
release zip placed in the game folder) into `data/`. See [`package/README.md`](package/README.md) for
asset-source details, the PC-side `prep.sh` alternative, controls, files,
troubleshooting and licensing.

## Current source and binary pins

See [`pins.env`](pins.env) for the authoritative values:

| Artifact | Bytes | SHA-256 |
|---|---:|---|
| `spike/a30/bin/hotel-a30` (unstripped) | 4,746,884 | `4f4a178fc05ea544bc43a4a0ce4981faeecf854dea011383c80ed30c701f775c` |
| `Hotline Miami/hotel-a30` (stripped) | 3,993,260 | `83b648558df14d11cbbb4e6a581925ac69d68cc7f8276f174bbcfdf5f777b2a1` |
| `Hotline Miami/.tools/mksongs-host` | 94,144 | `12ce4a9c95192f12d5e76324bea7f212c5427b85a20544579ff2fc548ae4dee1` |

Rebuilds with a different compiler/toolchain may need these hashes updated
(or the `EXPECT_*` environment variables overridden). The launcher installs as
`Hotline Miami.sh`; the package's `.tools/prep.sh` is hidden so spruceOS does
not list the game folder as a separate menu entry.
