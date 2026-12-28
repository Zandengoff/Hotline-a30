# spike/a30/third_party — vendored dependencies

## stb_image (PNG decoder for first-run GMX assets)

- **Upstream:** https://github.com/nothings/stb (master), single header
  `stb_image.h` v2.34.
- **License:** MIT / Public Domain (dual, choose either); license text in
  `LICENSES/stb_image.txt`.
- **Use:** `spike/a30/a30_extract.cpp` defines `STB_IMAGE_IMPLEMENTATION` and
  decodes the GMX project's PNG sprites, fonts and backgrounds during
  on-device first-run extraction. Not used for the PSP release zip path.

## minimp3 (MP3 decoder for first-run PSP assets)

- **Upstream:** https://github.com/lieff/minimp3 (master), single header
  `minimp3.h`.
- **License:** CC0 1.0 Universal / public domain dedication (license text in
  `LICENSES/minimp3.txt`).
- **Use:** `spike/a30/a30_audio.cpp` defines `MINIMP3_IMPLEMENTATION` and
  compiles minimp3 into `hotel-a30` so the music thread can decode the MP3
  files copied from the PSP release zip by the first-run extractor. OGG files
  from PC `prep.sh` (gmx `datafiles`) continue to use `stb_vorbis`.
- **Modes:** 44.1 kHz stereo files from the PSP release; mono is duplicated to
  stereo, and the fixed 1105-sample encoder/decoder delay is skipped exactly
  like `runtime/snd_psp.cpp`.

## stb_vorbis (Ogg Vorbis decoder)

- **Upstream:** https://github.com/nothings/stb (master), file `stb_vorbis.c`
  v1.25 (2026-11-19), public domain / CC0 (license text at the end of the .c).
- **Provenance verification (2026-12-25):** `stb_vorbis.c` in this directory is
  byte-identical to the upstream blob — `git hash-object stb_vorbis.c` =
  `ca371fce974f5ace7a050a73a1047f1059546343`, which is the blob sha reported by
  `https://api.github.com/repos/nothings/stb/git/trees/master`.
- **Why there is no upstream `stb_vorbis.h`:** the nothings/stb repository
  ships stb_vorbis only as the self-contained .c (verified via the same tree
  API — no `stb_vorbis.h` in the repo). Its header section (between the
  `HEADER BEGINS HERE` / `HEADER ENDS HERE` markers, lines 87-450, guarded by
  `STB_VORBIS_INCLUDE_STB_VORBIS_H`) IS the public API. `stb_vorbis.h` here is
  that section extracted verbatim (lines 15+ of the .h == lines 87-450 of the
  .c, diff-verified) so A30 sources can declare the API while
  `stb_vorbis.c` compiles as its own translation unit.

## stb_vorbis-granulepos-neg1.patch — LOCAL bug fix, required for this port

**Problem:** 12 of the 23 original songs in `upstream/hotline-psp/data/gmx/datafiles/`
(11 of them referenced by the game: Crystals, ElectricDreams, HorseSteppin,
Hotline, Hydrogen, ItsSafeNow, Perturbator, Release, SilverLights, ToTheTop,
TurfMain; plus unreferenced Crush) fail `stb_vorbis_open_filename` with error 39
(`VORBIS_invalid_granule_pos`). Verified cause: each of those files has exactly
one page — **page index 1, a header page** — with the legal Ogg granulepos
`-1` ("sample position unknown"; the other 11 files have none). stb_vorbis
v1.25's sanity check at `stb_vorbis.c:1507`
(`if (loc >= ((uint64)1 << 50)) return error(...)`) rejects `-1` (0xFFFF... as
u64) **before** the explicit `-1` handling eight lines below
(`end_seg_with_known_loc = -2`, "assume we _don't_ know any the sample position
of any segments", `stb_vorbis.c:1519-1522`) can run — the library contradicts
itself. Ecosystem corroboration: such files decode fine elsewhere (the PSP
port's ffmpeg-based `tools/music.py` converted all referenced songs) and are
described as "not properly seekable", not undecodable.

**Fix:** one line — let `loc == ~(uint64)0` through to the existing `-1`
handling: `if (loc != ~(uint64)0 && loc >= ((uint64)1 << 50)) ...`. The `-1`
pages in these files are header pages only; every audio page carries a valid
granulepos (verified by an Ogg page walk over all 23 files), so streaming
decode and sample counting (tools/mksongs.cpp) are unaffected, and this port
never seeks (playback loops by `songs[song].samples`, a30_audio.cpp).

**Application:** the build does NOT modify the vendored file.
`build_in_docker.sh` copies `stb_vorbis.c` to /tmp and applies this patch there
(GNU patch 2.7.6 in the image; verified `patch --dry-run -p1` applies cleanly).
The host build of `tools/mksongs.cpp` must do the same (see the build commands
in that file's header). Evidence: before the patch, mksongs decoded 11/23
songs; after, 23/23 (spike/a30/REPORT.md).

**If the patch is ever dropped:** the 11 affected game songs go silent
(mksongs skips them, a30_audio logs "cannot open ... err 39"). Keep this file.
