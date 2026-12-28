# Data-free A30 package

This directory builds the data-free Miyoo A30 package
(`a30/dist/Hotline-a30.zip`) and its PC-side preparation tooling. The package
contains no game assets, music, saves, or generated game C++.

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
  package/
    Hotline.sh                   launcher (packaged as Hotline Miami.sh)
    README.md                    packaged README
    NOTICE.md                    packaged notices
    licenses/                    third-party license texts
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
```

`build_package.py`:

1. verifies pinned inputs from `pins.env` (`spike/a30/bin/hotel-a30` and
   `spike/a30/bin/mksongs-host`);
2. copies `a30/package/` and the bundled prep tools from `spike/a30/`,
   `spike/gl/` and `upstream/hotline-psp/tools/` into `a30/dist/A30PORTS/`;
3. strips `hotel-a30` with `a30-toolchain:latest` and runs the ELF/GLIBC gate;
4. rejects game data (`data/`, `meta.bin`, `rooms.bin`, `gfx.bin`, `pix.bin`,
   `sound.z`, `songs.txt`, OGG/WAV/MP3/GMX/GML), `__pycache__` and `.pyc` in
   the staged tree/zip;
5. writes the deterministic `a30/dist/Hotline-a30.zip`.

`test_package.sh` extracts the zip, checks permissions and syntax, runs
`prep.sh` against `upstream/hotline-psp/data/gmx` (the assets downloaded from
the original PSP project), and verifies the prepared data hashes, the 23
copied OGGs, temp cleanup, bad-input handling and the launcher's missing-data
message.

## Current source and binary pins

See [`pins.env`](pins.env) for the authoritative values:

| Artifact | Bytes | SHA-256 |
|---|---:|---|
| `spike/a30/bin/hotel-a30` (unstripped) | 4,468,004 | `570bae0f4ad89125569c1686289ff32f3b398bda55d28f98d2c39e6e81167755` |
| `Hotline Miami/hotel-a30` (stripped) | 3,763,812 | `b85034d1ce4db51a2164b0495f149161f84d5ab1357996516f38f2846b8cd933` |
| `Hotline Miami/.tools/mksongs-host` | 94,144 | `12ce4a9c95192f12d5e76324bea7f212c5427b85a20544579ff2fc548ae4dee1` |

The launcher installs as `Hotline Miami.sh`; the package's `.tools/prep.sh`
is hidden so spruceOS does not list the game folder as a separate menu entry.
