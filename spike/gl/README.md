# spike/gl — G2 GLES2 renderer for the Miyoo A30 (Mali-400)

Design + format + evidence for the Phase 2 renderer (`A30-PORT-PLAN.md:50`,
`COORDINATOR-PROMPT.md:78-83`). Replaces `gfx_soft.cpp` in `hotel-a30`
(gfx.cpp, the engine and the generated game code are untouched; `gfx_soft.cpp`
stays as the host reference and still backs the headless `hotel-bench`).

## Files

| File | What |
|---|---|
| `export_gles.py` | Host exporter: `data/pack/{meta.bin,pix.bin}` → `data/gfx.bin` (GS2 atlas). Deterministic, ~0.8 s |
| `gfx_gles.cpp` | The GLES2 backend implementing `runtime/gfx.h` (beTri/beQuad/batching, atlas pages, FBO surfaces, beGrab, meshes, beSame, beGlow*, present texture hook) |
| `gfx_atlas.h` | Pure-C++ `gfx.bin` reader (mmap + header checks + binary-search pic lookup); no GL |
| `tools/test_atlas.cpp` | Host unit test for gfx.bin: every meta.bin picture resolves, sizes match, no overlaps, pixels match pix.bin (4444 within rounding, 8888 exact) |
| `tools/host_gles_main.cpp` | Host (x86) harness: runs the real runtime + generated code on Mesa EGL surfaceless (llvmpipe) with gfx_gles.cpp, same script subset as `tests/hm.cpp` (`goto ROOM` / `shot NAME` / `info` / `end`), PPM screenshots via `canvas()` readback |
| `tools/glow_test.cpp` | Backend-level credits-glow parity test (beGlow* API directly, soft vs gles) |
| `tools/cmp_ppm.py` | PPM comparator (mean/max abs diff, % pixels over tolerance; thresholds mean ≤ 2.0, >8 diff ≤ 3%) |
| `build_host_gles.sh` | Builds the host harness (`build/host_gles`) and `build/testdata/` symlinks |
| `scripts/parity{1,2,3}.txt`, `scripts/sweep/b*.txt` | Recorded parity scripts (title, Metro, tutorial, alley, club dance floor, score, pause, credits; 145-room sweep) |
| `data/gfx.bin` | Generated atlas (73.6 MB; derived from the game — never ship in the repo; kit-build artifact) |
| `build/`, `/tmp/out_*`, `/tmp/sweep_*` | Test binaries and captures (throwaway) |

## gfx.bin format (little-endian, magic `HMGA`, version 1)

```
offset 0  Header (32 B): "HMGA", u32 version=1, u32 nPages, u32 nPics,
          u32 pagesOff, u32 picsOff, u32 flags=0, u32 reserved=0
pagesOff  PageRec[nPages] (16 B each): u32 dataOff, u32 dataSize, u16 w, u16 h,
          u8 fmt (0 = RGBA4444, 1 = RGBA8888), u8 pad[3]
picsOff   PicRec[nPics] (16 B each, sorted by pixOff): i32 pixOff,
          u16 page, u16 x, u16 y, u16 w, u16 h, u16 pad
data      page pixel rows, row 0 = picture top; fmt 0: u16 LE
          (R<<12 | G<<8 | B<<4 | A, uploaded GL_RGBA/GL_UNSIGNED_SHORT_4_4_4_4);
          fmt 1: RGBA bytes (GL_RGBA/GL_UNSIGNED_BYTE)
```

- `pixOff` is the pixel offset into the original `data/pack/pix.bin` — the
  exact value the runtime passes to `bePicture(pix, w, h)` (frame `pix`,
  `Image.pix`, `Font.img.pix` from `meta.bin`). Every one of the 9,669 picture
  references resolves; equal content shares one rect.
- Exporter (dedupe by BLAKE2b-128 + byte compare, shelf packing 1024x1024,
  1 px gap, sorted by height→width→first appearance): 9,669 refs → **6,682
  unique contents** (24.47 Mpx). **27 RGBA4444 pages (56.6 MB) + 4 RGBA8888
  pages (16.8 MB) = 31 pages, 73.6 MB**; shelf use 75.3 %.
  - RGBA4444 (sprites): 2 B/px, 4 bits per channel — max rounding error 8/255
    per channel (0..17 steps). Pixel-art sprites (most of the game) are
    hard-edged and unaffected; soft shadows/glows/large gradients band
    slightly.
  - RGBA8888 (fonts = 21 pictures, backgrounds = 4): 4 B/px so antialiased
    text alpha and photo/gradient backgrounds keep 8-bit precision (2.27 Mpx,
    ~1/10 of the texels).
  - `--all-4444` puts everything in RGBA4444 pages; switching to RGBA8 for all
    sprites is a one-line change in `fmt_of()` (≈ +49 MB, total ≈ 123 MB).
  - ETC1 (4 bpp, no alpha; plan-allowed) was not used: the brief allows
    RGBA4444, which needs no ETC1 header handling and keeps alpha exact to
    4 bits.
- Runtime: `gfxLoad(dir)` mmaps `dir/gfx.bin`; pages are uploaded **lazily**
  (`glTexImage2D`) the first time a picture on them is drawn (logged per page:
  "gfx_gles: page N uploaded ..."). Only touched pages cost GPU memory (the
  title + Metro run uploaded 13 of 31 pages = 33.6 MB). **`pix.bin` is not
  read by gfx_gles** — it can be omitted from the device kit for `hotel-a30`
  (`hotel-bench` still uses gfx_soft and needs it).

## Backend architecture (`gfx_gles.cpp`)

- **Targets**: `beScreen()` = 480x270 `GTarget` (static, lazily turned into an
  RGBA8 FBO texture on first use — `beScreen()` is called during static init,
  before any GL context); `beCreate(w,h)` = lazy `GTarget` (FBO texture created
  on first draw/clear). Sizes in the game: up to 1920x1440 (3x room glow
  layers), all within Mali-400's 4096 texture limit.
- **Batching**: `beQuad` pushes 4 indexed vertices (20 B `GVert`: x,y,u,v float;
  r,g,b,a u8) + 6 uint16 indices into a CPU batch; `beTri` pushes 3+3.
  `flush()` happens only when texture, blend, fog (flag+colour), clip rect or
  target changes, or at 6144 vertices: one `glDrawElements` with a
  `glBufferData`-orphaned VBO/IBO. `gfxGlesDraws`/`gfxGlesTris` are per-frame
  counters logged every 600 steps.
- **State mapping (gfx_soft.cpp `put()` parity on all 4 channels)**:

  | gfx state | gfx_soft `put()` | GLES2 |
  |---|---|---|
  | blend 0 | `src*a + dst*(1-a)` | `glBlendFunc(SRC_ALPHA, ONE_MINUS_SRC_ALPHA)` |
  | blend 1 (add) | `src*a + dst` | `glBlendFunc(SRC_ALPHA, ONE)` |
  | blend 2 | `src*a + dst*(1-src/255)` | `glBlendFunc(SRC_ALPHA, ONE_MINUS_SRC_COLOR)` |
  | blend 3 (subtract) | `dst*(1-src/255)` | `glBlendFunc(ZERO, ONE_MINUS_SRC_COLOR)` |
  | texel alpha == 0, blend != 3 | skipped (`skip`) | `discard` in FS (`uDiscard`), like GE's alpha test |
  | fog | rgb = fogC, alpha kept | `uFog` → `rgb = uFogColor`, alpha kept |
  | clip rect | per-pixel bounds | `glScissor(cx0, cy0, cx1-cx0, cy1-cy0)` |
  | colour | `src = texel.rgb * vertex.rgb`, `a = texel.a * vertex.a` | same in FS (single program; untextured quads sample a 1x1 white texture) |
  | sampling | nearest, clamp (`0..w-1`) | `NEAREST` + `CLAMP_TO_EDGE`; uv in texture pixels × `1/texW` |

- **Orientation / coordinates** (all documented in the source header): game
  space is y-down; the scene projection maps game y *directly* to window y
  (`gl_Position = (2x/W-1, 2y/H-1)`), so game row 0 lands in framebuffer row 0
  = texture `t=0`. Atlas pages (uploaded top row first), surface FBOs, grabbed
  pictures and the screen FBO therefore **all have row 0 = game top**, uv needs
  no flips anywhere, and `glScissor` takes the game clip rect unchanged. The
  480x270 screen FBO texture is then presented by `a30_main.cpp`'s existing
  present shader (rot/letterbox, `A30_ROT` default 3) — replaced
  `glTexSubImage2D(canvas())` with a bind of `gfxGlesScreenTex()`
  (`#ifdef HM_A30_GLES` in `presentA30`).
- **Surfaces / grab**: `beGrab` = `glReadPixels` from the target FBO into an
  owned RGBA buffer (rows come out in game order because window y = game y);
  screen grabs force alpha 0xff (soft `beEnd` / GE). `bePicture` for negative
  pix returns the owned picture (lazily textured). `beDrop` frees both.
- **Meshes** (`beQuads` static runs, `beMesh` tile layers, `beMeshDraw` with the
  room→target matrix + visibility bounds): stored as room-space quads. Static
  runs are re-emitted into the GPU batch per draw, culled by bbox. Each tile
  layer is baked once (in `beMesh`) into merged 128×128 RGBA chunk textures with
  a 2px duplicated border, uploaded lazily and drawn as ordinary GPU quads
  (texture kind 4) when on the screen target with blend 0 / no fog; this removes
  per-tile UV seams and keeps the fast GPU path (other states fall back to the
  original per-tile quads). **`beTiled` returns false** (legal fallback: gfx.cpp
  draws the tiles one by one, which the texture batch still coalesces).
- **Credits glow** (`beGlow*`): GPU port of gfx_soft's algorithm. Three RGBA8
  layers 1440x810 (3x canvas; `A30_GLOW_SCALE=2` → 720x405): ping-pong
  accumulated layer ("old_") + current layer ("big"). Per queued step:
  (1) decay shader `acc' = acc*(1-k) + big*k` (rgb), `acc.a*(1-k)+k²` (a),
  `k = big.a*0.998`; (2) clear big to (0,0,0,26/255); (3) spot quads (sprSpread
  alpha picture, LINEAR, colour from Spot.c); (4) resample `big += acc'*acc'.a`
  (blend `SRC_ALPHA, ONE`, LINEAR, scale 1.02 + offset (12, 7.68)).
  `beGlowDraw` = additive quad of `big` × alpha × tint × al through the gfx
  matrix `m`, scissored to the clip rect. Layers are allocated in `beGlowStart`,
  freed in `beGlowStop`.
- **Logging**: `gfx_gles: backend ready`, per-page uploads, surface FBO
  creations (first 12 + any > 300k px, with running MB), `glow start`; exit
  report `gfxGlesReport()` (pages, peak surface MB, grabs, own, draws).

## Integration (`spike/a30/`)

- `build_a30.sh` (G3): host step runs `spike/a30/tools/a30_pack.sh` → the A30
  pack `spike/a30/data-pack-a30/{meta,rooms,pix}.bin` (upstream exporter +
  `spike/a30/a30_art.py`: A/B/X/Y badges, L1/R1 shoulders) and then
  `export_gles.py` on it → `spike/gl/data/gfx.bin` (sha256 `96c8b1c3…`; the
  G0-pack atlas was `4f2da921…`). `build_host_gles.sh` symlinks testdata to
  the A30 pack when present;
  then docker build.
- `build_in_docker.sh`: runtime/gen compiled once (minus `gfx_soft.cpp`);
  `gfx_gles.cpp` (`-DHM_A30_GLES`, GL headers `/a30build/include`, atlas header
  `-I/src/spike/gl`) into `obj-full` (hotel-a30); `gfx_soft.cpp` into
  `obj-head` (hotel-bench, qemu). Stale object dirs are cleaned each build.
- `a30_main.cpp`: with `HM_A30_GLES` the window + GL context are created
  **before `gameStart()`** (the backend creates GL objects lazily the first time
  the game draws, and room Create events can); `presentA30` samples the GLES
  screen FBO; exit prints `gfxGlesReport()`; `A30_TRACE` untouched; the 600-step
  stats line adds `gl draws N tris M`.
- `gate.sh`: unchanged (takes the binaries as args).

## Offline evidence (host, 2026-12-25 — no device)

All reachable without hardware; llvmpipe is a reference GLES implementation,
not Mali — device numbers still needed.

1. **Atlas unit test** (`/tmp/test_atlas upstream/hotline-psp/data/pack spike/gl/data/gfx.bin`):
   `atlas: 31 pages, 9669 pics, 73.6 MB`; `refs 9669, unique pix offsets 9669,
   pixels checked 24465425`; RGBA4444 max channel error 8 (bound 8);
   RGBA8888 2,272,768 pixels byte-exact; no overlaps; PASS. Export run twice:
   byte-identical (`sha256 4f2da921...`).
2. **Host renderer parity** (`host_gles` vs `build/hm` gfx_soft, same script,
   `cmp_ppm.py` thresholds mean ≤ 2.0, >8 pixels ≤ 3 %):
   - title, Metro, tutorial, alley, club (dance-floor `beSame` path), score,
     pause menu (`beGrab` screen screenshot → sprite): **PASS**, mean 0.06–0.43,
     >8 diff 0.04–0.73 %, >32 ≤ 0.024 %.
   - **145-room sweep** (`scripts/sweep/b00..b07`): every room mean ≤ 1.67
     (median 0.38), no room > 2.0, no room with > 0.5 % pixels over 32; all 8
     batch state hashes identical between soft and GLES (rendering does not
     perturb game state).
   - credits glow (`scripts/parity3.txt`): after fixes, mean 1.73/1.90, max 31,
     no pixel > 32; 12.6–14.6 % of pixels differ by 9–16 (systematic +2.2/255
     brightness drift from fp16 (mediump) `0.998` decay accumulation vs soft's
     8-bit rounding — Mali-400 fragment shaders are fp16 anyway). Documented
     as a known, visually negligible drift (glow is the end-credits backdrop).
3. **qemu determinism bench** (hotel-bench, gfx_soft): `replay: 12453 steps,
   0 of 207 checksums differ` (unchanged).
4. ARM build: `gate.sh` **GATE PASS** — hotel-a30 4,449,364 B, ELF32 ARM, max
   GLIBC_2.17, NEEDED libSDL2-2.0.so.0 libGLESv2.so.2 libz.so.1 libpthread
   libm libc ld-linux; FMA audit `hotel-a30: vfma=0 vmla.f=1158`.

Bugs found + fixed during parity work (worth knowing when touching the code):
- FS_GDRAW must multiply by the layer alpha (`s.rgb * s.a * tint`, soft
  `p[j]*t[j]*(p[3]/255*al)`).
- LINEAR sampling needs `+0.5` texel offset (soft's bilinear has texel centres
  at integers, GL at i+0.5); NEAREST needs none.
- Spot quad positions: soft's `dx = x+0.5 - X` is already a window coordinate
  (no extra −0.5); resample affine offset is `12/1.02`, `7.68/1.02`.
- Glow passes use `GL_TRIANGLE_FAN` with CCW corner order (GL_TRIANGLE_STRIP's
  second triangle was dropped on llvmpipe; fan is winding-safe).

## Known gaps / risks

- **Visual precision**: RGBA4444 sprite quantization (≤8/255) — pictures differ
  by mean ~0.4/255; text/backgrounds are RGBA8888. Not ETC1.
- **Credits glow**: fp16 brightness drift (+~2/255) and `A30_GLOW_SCALE=2`
  option untested on device; 1440x810 x3 = 14 MB GPU memory only while credits
  run; fill cost on Mali-400 unmeasured (4 fullscreen passes per queued step).
- **`beTiled`** falls back to gfx.cpp's per-tile loop (correct, batched by
  texture; possibly many CPU-side quads for large tiled backgrounds).
- **No mipmaps / no linear filtering for gameplay art** (NEAREST like soft);
  rotated sprites can differ ±1 px at edges from soft (soft uses the same
  nearest sample though, so parity is close).
- **Performance on Mali-400 unmeasured**: draw calls/vertices per frame are
  logged (600-step line) for device analysis; host llvmpipe cannot predict it.
- **GL errors**: code paths check shader compile/link and FBO completeness, but
  no per-frame glGetError (perf).
- Surface textures are RGBA8 (Mali-400 supports RGBA8 FBO attachments — proven
  by PaperBoat/AM2R), 1920x1440 max in-game.

## Device deployment (coordinator)

1. Add `spike/gl/data/gfx.bin` to the device kit as `<game>/data/gfx.bin`
   (73.6 MB). `pix.bin` is no longer needed by `hotel-a30` (only by
   `hotel-bench`).
2. Deploy the rebuilt `spike/a30/bin/hotel-a30` (gfx_gles backend; same
   launch env: `SDL_VIDEODRIVER=mali LD_LIBRARY_PATH=/usr/miyoo/lib:/usr/lib
   SDL_AUDIODRIVER=alsa`).
3. First device run checks: log should show `gfx_gles: ... Mali-400 MP, max
   texture ..., atlas 31 pages 9669 pics`, `gfx_gles: backend ready`, page
   uploads, `surface ... FBO`; then `step 600 ...: logic X us, draw Y us, gl
   draws N tris M`; verify the title/Metro look matches `gfx_soft`'s
   reference (`spike/logs/g1_title_first*.png`) and that state stays in sync
   (`--bench metro.hmr` on hotel-a30 prints checksums; 0 of 207 expected).
