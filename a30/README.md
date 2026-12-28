# Data-free A30 package

This directory builds the data-free Miyoo A30 package
(`a30/dist/Hotline-a30.zip`) and its preparation tooling. The package contains
no game assets, music, saves, or generated game C++. Its binary supports
first-run extraction on the device from either the PSP project's release zip
or a GMX source project (`HotlineMiami.project.gmx` + assets), plus the
PC-side `prep.sh` conversion from `data/gmx`.

See [`package/README.md`](package/README.md) for the user-facing install and
prep instructions and [`package/NOTICE.md`](package/NOTICE.md) for provenance
and licensing.

## Contents

```
a30/
  build.sh                       build the package (tools/build_package.py)
  pins.env                       binary and prep-output hashes
  tools/build_package.py         stage, strip, gate, verify data-free, zip
  tools/test_package.sh          end-to-end host test of the built zip
  tools/test_first_run.sh        host test of PSP-zip/folder and GMX extractors
  package/
    Hotline.sh                   launcher (packaged as Hotline Miami.sh)
    README.md                    packaged README
    NOTICE.md                    packaged notices
    licenses/                    third-party license texts (incl. minimp3)
    tools/prep.sh                PC prep wrapper
    tools/prep.py                prep implementation
    tools/export_pack_a30.py     A30 pack exporter
  dist/                          build output (not tracked)
```

## Build

From the repository root (needs `python3`, `file`, `readelf`, and Docker with
the shared `a30-toolchain:latest` image for the read-only ARM strip step;
override with `A30_IMAGE`):

```sh
sh a30/build.sh
sh a30/tools/test_package.sh
# optional, with a PSP release zip handy:
HOTLINE_PSP_ZIP=/path/to/HotlineMiami-PSP-v1.3.zip sh a30/tools/test_package.sh
# or on its own (compiles the host extractor with g++):
sh a30/tools/test_first_run.sh /path/to/HotlineMiami-PSP-v1.3.zip
```

`build_package.py`:

1. verifies pinned inputs from `pins.env` (`spike/a30/bin/hotel-a30` and
   `spike/a30/bin/mksongs-host`);
2. copies `a30/package/` (including all `LICENSES/*.txt`) and the bundled
   prep tools from `spike/a30/`, `spike/gl/` and `upstream/hotline-psp/tools/`
   into `a30/dist/A30PORTS/`;
3. strips `hotel-a30` with `a30-toolchain:latest` and runs the ELF/GLIBC gate;
4. rejects game data (`data/`, `meta.bin`, `rooms.bin`, `gfx.bin`, `pix.bin`,
   `sound.z`, `songs.txt`, OGG/WAV/MP3/GMX/GML), `__pycache__` and `.pyc` in
   the staged tree/zip;
5. writes the deterministic `a30/dist/Hotline-a30.zip`.

`test_package.sh` extracts the zip, checks permissions and syntax, runs
`prep.sh` against `upstream/hotline-psp/data/gmx` (the assets downloaded from
the original PSP project), verifies the prepared data hashes, the 23 copied
OGGs, temp cleanup and bad-input handling, checks that the launcher passes
missing `data/` through to `hotel-a30`'s first-run setup, and runs
`test_first_run.sh` to convert a GMX project (and, when `HOTLINE_PSP_ZIP` is
set, a PSP release zip and extracted folder) on the host.

## Current source and binary pins

See [`pins.env`](pins.env) for the authoritative values:

| Artifact | Bytes | SHA-256 |
|---|---:|---|
| `spike/a30/bin/hotel-a30` (unstripped) | 4,728,308 | `3ddeae54bd7ad79a3e47d8f75a7527ac61728763b9669591c8348b6af4601a2a` |
| `Hotline Miami/hotel-a30` (stripped) | 3,980,972 | `8a7cc2dc028c3873e509c06b9440f7d5d482a883605f21d35b67b9f7f1602f68` |
| `Hotline Miami/.tools/mksongs-host` | 94,144 | `12ce4a9c95192f12d5e76324bea7f212c5427b85a20544579ff2fc548ae4dee1` |

The launcher installs as `Hotline Miami.sh`; the package's `.tools/prep.sh`
is hidden so spruceOS does not list the game folder as a separate menu entry.
