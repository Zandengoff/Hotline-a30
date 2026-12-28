// probe_visual.c — VISUAL input probe for the Miyoo A30 mapping session (v2).
//
// v1 SEGFAULTED on device right after startup (2026-12-25 device session): the
// log proved SDL_Init, TTF font OPEN, window creation, GLES2 context, shader
// compile/link and texture creation all succeeded (the enumeration lines come
// after gfxInit), so the crash was in the first main-loop iteration — either
// the first TTF_RenderText_Blended or the first GL present. This v2:
//   1. STAGE LOGS every lifecycle step to the log file AND stderr, flushed,
//      so the next device run pinpoints the crash even if it still happens;
//   2. adds a lower-risk SDL 2D SOFTWARE present path (window surface + CPU
//      pixel blit, no GLES at all), DEFAULT (HM_PROBE_UI=soft), with the GLES
//      path kept as opt-in/fallback (HM_PROBE_UI=gles);
//   3. mirrors the device-verified AM2R software present exactly in the GLES
//      path (RGB565 texture + UNPACK_ALIGNMENT 2, a30.c:385,606-616) instead
//      of v1's unproven-on-device RGBA8 upload;
//   4. never exits on display failure: with no display the probe keeps
//      running headless — the raw event log (its core mission) still flows.
//
// Prototype verification (task requirement: do NOT guess signatures): the
// hand-declared SDL_ttf prototypes below were checked line-by-line against the
// real SDL_ttf header at tag release-2.0.13 — the exact version the device
// ships (opkg libsdl2-ttf 2.0.13-13, soname libSDL2_ttf-2.0.so.0.10.3, read
// from the image's /workspace/miyooa30/usr/lib/opkg/info/libsdl2-ttf.control):
// https://raw.githubusercontent.com/libsdl-org/SDL_ttf/release-2.0.13/SDL_ttf.h
// The device lib exports every symbol used (nm -D on the rootfs copy).
//
// Display: the UI is a 640x480 landscape CPU pixel buffer.
//   soft path: blitted into the SDL window surface with a precomputed
//              rotation index table (rot into the 480x640 portrait panel).
//   gles path: uploaded as an RGB565 texture and rotated by the present
//              shader — the AM2R a30.c:321-392/606-616 pattern.
//   rot default 3 = the value AM2R verified on-panel (AM2R-A30-PORT.md:102-103);
//   override with argv[2] or A30_ROT (DESIGN.md Q2 still open).
//
// Raw event stream: IDENTICAL formats to the headless probe_input.c, written
// to argv[1] (default /tmp/hotline-a30/probe_visual.log, append + start
// banner; mkdir fallback; stdout fallback + on-screen warning) so the
// coordinator can collect the mapping headlessly. 2 s state dumps go to
// file/stdout only (kept off the screen ring).
// SDL_JoystickEventState(SDL_IGNORE) single-path rule kept; keys never feed
// input (quit path + Q3 evidence only). Standalone: SDL2 + SDL_ttf (+ GLES2
// for the optional gles path), no game code.
//
// Usage on device (coordinator deploys):
//   SDL_VIDEODRIVER=mali LD_LIBRARY_PATH=/usr/miyoo/lib:/usr/lib \
//     HM_PROBE_UI=soft ./probe_visual /tmp/hotline-a30/probe_visual.log [rot]
// Quit: SDL_QUIT, SIGINT or SIGTERM. Restores nothing (harness owns the menu).
#include <SDL2/SDL.h>
#include <GLES2/gl2.h>
#include <dirent.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

// ---- minimal SDL_ttf declarations. VERIFIED against the real SDL_ttf
// release-2.0.13 header (see file header): signatures match exactly; the
// device lib (opkg libsdl2-ttf 2.0.13-13) exports all of them.
typedef struct _TTF_Font TTF_Font;
int TTF_Init(void);
void TTF_Quit(void);
TTF_Font* TTF_OpenFont(const char*, int);
void TTF_CloseFont(TTF_Font*);
SDL_Surface* TTF_RenderText_Blended(TTF_Font*, const char*, SDL_Color);
SDL_Surface* TTF_RenderText_Shaded(TTF_Font*, const char*, SDL_Color, SDL_Color);
int TTF_SizeUTF8(TTF_Font*, const char*, int*, int*);

#define UIW 640                    // landscape logical UI, rotated into the panel
#define UIH 480
#define PANEL_W 480
#define PANEL_H 640
#define MAXB 64
#define MAXA 16
#define NBUTTONS 11                // grid shows indices 0..10
#define NAXES 6
#define NLOG 6                     // on-screen event log depth

// ---- stage logging: the deliverable that localizes the next crash.
// Every line goes to the log file, stderr AND stdout, flushed immediately.
static FILE* logF;
static int logFd = -1;
static int g_stage;
static char g_lastStage[384];
static int g_lastStageLen;
#define STAGE(fmt, ...) do { \
    char _sb[384]; \
    int _n = snprintf(_sb, sizeof _sb, "[stage %02d] " fmt "\n", ++g_stage, ##__VA_ARGS__); \
    if (_n < 0) _n = 0; if (_n > 383) _n = 383; \
    memcpy(g_lastStage, _sb, (size_t)_n + 1); g_lastStageLen = _n; \
    if (logF) { fputs(_sb, logF); fflush(logF); } \
    fputs(_sb, stderr); fflush(stderr); \
    fputs(_sb, stdout); fflush(stdout); \
  } while (0)

// ---- async-signal-safe crash report (v3): if the next device run still dies,
// the log/stderr get the signal number, the faulting address and the last
// stage line instead of just "Segmentation fault". write(2) only, manual
// number formatting — no stdio, no malloc in the handler.
static void crashHandler(int sig, siginfo_t* si, void*) {
  char b[512];
  int n = 0;
  static const char hexd[] = "0123456789abcdef";
  const char* pre = "CRASH: sig=";
  for (const char* p = pre; *p && n < 500; ) b[n++] = *p++;
  if (sig >= 10) b[n++] = hexd[sig / 10];
  b[n++] = hexd[sig % 10];
  b[n++] = ' ';
  for (const char* p = "addr=0x"; *p && n < 500; ) b[n++] = *p++;
  unsigned long a = (unsigned long)(si ? (void*)si->si_addr : 0);
  char tmp[17]; int ti = 0;
  if (!a) tmp[ti++] = '0';
  while (a && ti < 16) { tmp[ti++] = hexd[a & 15]; a >>= 4; }
  for (int k = ti - 1; k >= 0 && n < 500; k--) b[n++] = tmp[k];
  b[n++] = '\n';
  for (const char* p = "last: "; *p && n < 500; ) b[n++] = *p++;
  int cp = g_lastStageLen < 300 ? g_lastStageLen : 300;
  for (int k = 0; k < cp && n < 500; k++) b[n++] = g_lastStage[k];
  if (n && b[n - 1] != '\n' && n < 500) b[n++] = '\n';
  write(2, b, (size_t)n);
  if (logFd >= 0) write(logFd, b, (size_t)n);
  _exit(128 + sig);
}
static void installCrashHandler() {
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = crashHandler;
  sa.sa_flags = SA_SIGINFO;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGSEGV, &sa, NULL);
  sigaction(SIGBUS, &sa, NULL);
  sigaction(SIGILL, &sa, NULL);
  sigaction(SIGFPE, &sa, NULL);
}

// ---- UI pixel buffer. Px = R lowest byte, A highest (same as the game's Px,
// gfx.h:4) so little-endian memory is R,G,B,A.
static uint32_t ui[UIW * UIH];
static uint32_t col(int r, int g, int b, int a) {
  return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}
static void fillrect(int x, int y, int w, int h, uint32_t c) {
  if (x < 0) { w += x; x = 0; } if (y < 0) { h += y; y = 0; }
  if (x + w > UIW) w = UIW - x; if (y + h > UIH) h = UIH - y;
  if (w <= 0 || h <= 0) return;
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) ui[(y + j) * UIW + (x + i)] = c;
}
static void border(int x, int y, int w, int h, uint32_t c) {
  fillrect(x, y, w, 1, c); fillrect(x, y + h - 1, w, 1, c);
  fillrect(x, y, 1, h, c); fillrect(x + w - 1, y, 1, h, c);
}
static void blendpx(int x, int y, uint32_t c) {
  if ((unsigned)x >= UIW || (unsigned)y >= UIH) return;
  uint32_t d = ui[y * UIW + x];
  unsigned a = c >> 24;
  if (a == 255) { ui[y * UIW + x] = c; return; }
  if (!a) return;
  unsigned dr = d & 255, dg = d >> 8 & 255, db = d >> 16 & 255;
  unsigned sr = c & 255, sg = c >> 8 & 255, sb = c >> 16 & 255;
  ui[y * UIW + x] = col((sr * a + dr * (255 - a)) / 255, (sg * a + dg * (255 - a)) / 255, (sb * a + db * (255 - a)) / 255, 255);
}

// ---- text: SDL_ttf surfaces, small (color,string)-keyed cache, alpha blit.
// NULL-check discipline (task step 2): textSurf returns NULL when
// TTF_RenderText_Blended fails and text() returns without blitting; a NULL
// t->pixels is also guarded (staged, first 3) instead of being dereferenced.
// SDL_ttf 2.0.13 itself writes textbuf->pixels un-locked (verified in its
// source at the device's exact tag), so pixels should be valid — the guard +
// first-blit staging prove it on device.
static TTF_Font* font;
static int ttfBlitN;
static int ttfRenderN;
struct TEnt { char key[128]; SDL_Surface* s; int w, h; };
static struct TEnt tcache[192];
static int tcacheN, tcachePut;
static SDL_Surface* textSurf(const char* s, uint32_t rgb) {
  if (!font) return NULL;
  char key[128];
  snprintf(key, sizeof key, "%06x|%s", rgb, s);
  for (int i = 0; i < tcacheN; i++) if (!strcmp(tcache[i].key, key)) return tcache[i].s;
  SDL_Color w = { (unsigned)(rgb & 255), (unsigned)(rgb >> 8 & 255), (unsigned)(rgb >> 16 & 255), 255 };
  if (ttfRenderN < 5) { ttfRenderN++; STAGE("ttf render #%d before: '%.50s'", ttfRenderN, s); }
  SDL_Surface* t = TTF_RenderText_Blended(font, s, w);
  if (ttfRenderN <= 5) STAGE("ttf render done -> %p err=%s", (void*)t, SDL_GetError());
  if (!t) return NULL;
  int ev = tcacheN < 192 ? tcacheN++ : (tcachePut = (tcachePut + 1) % 192, tcachePut);
  if (tcache[ev].s) SDL_FreeSurface(tcache[ev].s);
  tcache[ev].w = t->w; tcache[ev].h = t->h;
  memcpy(tcache[ev].key, key, strlen(key) + 1);
  tcache[ev].s = t;
  return t;
}
static void text(int x, int y, const char* s, uint32_t rgb) {
  SDL_Surface* t = textSurf(s, rgb);
  if (!t) return;                                    // render failed: boxes only, never crash
  ttfBlitN++;
  if (!t->pixels) {
    if (ttfBlitN <= 3) STAGE("text: surface %p (w=%d h=%d) has NULL pixels — blit skipped, str='%.40s'", (void*)t, t->w, t->h, s);
    return;
  }
  if (ttfBlitN == 1) STAGE("text blit #1: surf=%p pixels=%p w=%d h=%d pitch=%d bpp=%d str='%.40s'",
                           (void*)t, (void*)t->pixels, t->w, t->h, t->pitch, t->format ? t->format->BitsPerPixel : -1, s);
  int bpp = t->format->BitsPerPixel;
  if (bpp != 32 && bpp != 16 && bpp != 8) return;    // unexpected surface: skip, never crash
  bool fine = (ttfBlitN <= 3);           // per-row staging for the first blits (bisect aid)
  for (int j = 0; j < t->h; j++) {
    if (fine && j == 0) STAGE("blit #%d row 0 before (pixels=%p pitch=%d)", ttfBlitN, (void*)t->pixels, t->pitch);
    const unsigned char* row = (const unsigned char*)t->pixels + (size_t)j * t->pitch;
    for (int i = 0; i < t->w; i++) {
      Uint32 pv;
      if (bpp == 32) pv = ((const Uint32*)row)[i];
      else if (bpp == 16) pv = ((const Uint16*)row)[i];
      else pv = row[i];
      Uint8 r, g, b, a;
      SDL_GetRGBA(pv, t->format, &r, &g, &b, &a);
      if (a) blendpx(x + i, y + j, col(r, g, b, a));
    }
    if (fine && j == t->h - 1) STAGE("blit #%d last row done", ttfBlitN);
  }
  if (fine) STAGE("blit #%d complete", ttfBlitN);
}

// ---- on-screen event ring (newest last) + file/stdout logging
static char ring[NLOG][160];
static int ringN, ringPut;
static void emit(const char* s, int toScreen) {       // s has no trailing newline
  if (logF) { fputs(s, logF); fputc('\n', logF); fflush(logF); }
  fputs(s, stdout); fputc('\n', stdout); fflush(stdout);
  if (toScreen) {
    memcpy(ring[ringPut], s, strlen(s) < 159 ? strlen(s) : 159);
    ring[ringPut][159] = 0;
    ringPut = (ringPut + 1) % NLOG;
    if (ringN < NLOG) ringN++;
  }
}

// ---- display modes
enum { DISP_NONE, DISP_SOFT, DISP_GLES };
static int dispMode = DISP_NONE;
static int uiModeGles;                                // HM_PROBE_UI=gles requested
static int a30Rot = 3;                                // rotation: argv[2] / A30_ROT, default = AM2R-verified 3

// ---- soft path: window surface + precomputed rotation index table
static SDL_Window* window;
static SDL_Surface* wsurf;
static int* rotTable;                                 // surfW*surfH -> ui index
static int surfW, surfH, surfPitch, surfBpp;
static bool softInit() {
  STAGE("soft: SDL_GetWindowSurface before");
  wsurf = SDL_GetWindowSurface(window);
  STAGE("soft: SDL_GetWindowSurface after -> %p err=%s", (void*)wsurf, SDL_GetError());
  if (!wsurf) return false;
  surfW = wsurf->w; surfH = wsurf->h; surfPitch = wsurf->pitch;
  surfBpp = wsurf->format ? wsurf->format->BitsPerPixel : 0;
  STAGE("soft: surface %dx%d pitch=%d bpp=%d", surfW, surfH, surfPitch, surfBpp);
  if (surfBpp != 32 && surfBpp != 16) { STAGE("soft: unsupported surface bpp %d", surfBpp); return false; }
  rotTable = (int*)malloc((size_t)surfW * surfH * sizeof(int));
  if (!rotTable) { STAGE("soft: rot table alloc failed"); return false; }
  // Inverse of the AM2R shader rotation (a30.c:331-333) mapped through the
  // viewport: panel pixel (a,b) -> NDC -> inverse-rotate -> UI pixel, nearest.
  for (int b = 0; b < surfH; b++) {
    for (int a = 0; a < surfW; a++) {
      double pxn = (a + 0.5) / surfW * 2.0 - 1.0;
      double pyn = 1.0 - (b + 0.5) / surfH * 2.0;
      double nx, ny;
      switch (a30Rot) {
        case 1: nx = -pyn; ny = pxn; break;   // inverse of p=( pos.y,-pos.x)
        case 2: nx = -pxn; ny = -pyn; break;
        case 3: nx = pyn;  ny = -pxn; break;  // inverse of p=(-pos.y, pos.x)
        default: nx = pxn; ny = pyn;
      }
      int ux = (int)((nx + 1.0) / 2.0 * UIW); if (ux < 0) ux = 0; if (ux >= UIW) ux = UIW - 1;
      int uy = (int)((1.0 - ny) / 2.0 * UIH); if (uy < 0) uy = 0; if (uy >= UIH) uy = UIH - 1;
      rotTable[b * surfW + a] = uy * UIW + ux;
    }
  }
  STAGE("soft: rot table built (%d entries, rot=%d)", surfW * surfH, a30Rot);
  // sanity: rot=3 on a 480x640 surface must map panel(0,0) <- ui(639,0)
  if (surfW == PANEL_W && surfH == PANEL_H && a30Rot == 3 && rotTable[0] != 639)
    STAGE("soft: WARNING rot table sanity check FAILED: table[0]=%d expected 639", rotTable[0]);
  return true;
}
static void softPresent(int first) {
  // Unconditional lock/unlock: safe for software surfaces (SDL_LockSurface
  // returns 0), and avoids the vendor SDL's macro naming — this tree has the
  // SDL1-style SDL_MUSTLOCK (SDL_surface.h:62) and NO SDL2-style SDL_MustLock
  // (verified in /workspace/SDL2-2.26.1/include/: SDL_MustLock exists nowhere,
  // which is what broke the v1-era link attempt with an undefined reference).
  if (first) STAGE("soft-present1: SDL_LockSurface before");
  if (SDL_LockSurface(wsurf) < 0) { STAGE("soft: SDL_LockSurface failed: %s", SDL_GetError()); return; }
  if (first) STAGE("soft-present1: locked; blit src=ui 640x480 -> dst surface %dx%d pitch=%d bpp=%d rot=%d", surfW, surfH, surfPitch, surfBpp, a30Rot);
  unsigned char* base = (unsigned char*)wsurf->pixels;
  for (int b = 0; b < surfH; b++) {
    unsigned char* row = base + (size_t)b * surfPitch;
    const int* trow = rotTable + (size_t)b * surfW;
    for (int a = 0; a < surfW; a++) {
      uint32_t c = ui[trow[a]];
      Uint32 px = SDL_MapRGB(wsurf->format, c & 255, (c >> 8) & 255, (c >> 16) & 255);
      if (surfBpp == 32) ((Uint32*)row)[a] = px;
      else ((Uint16*)row)[a] = (Uint16)px;
    }
  }
  SDL_UnlockSurface(wsurf);
  if (first) STAGE("soft-present1: blit done + unlocked; SDL_UpdateWindowSurface before");
  SDL_UpdateWindowSurface(window);
  if (first) STAGE("soft-present1: SDL_UpdateWindowSurface after");
}

// ---- gles path: mirrors the device-verified AM2R software present
// (RGB565 texture + UNPACK_ALIGNMENT 2, a30.c:384-385,606-616) — v1's RGBA8
// upload was never proven on this driver.
static SDL_GLContext glctx;
static GLuint prog, tex;
static uint16_t* ui565;
static const char* VS =
  "attribute vec2 pos;\n"
  "uniform int rot;\n"
  "varying vec2 uv;\n"
  "void main() {\n"
  "  uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5);\n"   // UI rows upload top-first; clip y=+1 is top
  "  vec2 p = pos;\n"
  "  if (rot == 1) p = vec2(pos.y, -pos.x);\n"
  "  else if (rot == 2) p = vec2(-pos.x, -pos.y);\n"
  "  else if (rot == 3) p = vec2(-pos.y, pos.x);\n"        // rot cases: AM2R a30.c:331-333
  "  gl_Position = vec4(p, 0.0, 1.0);\n"
  "}\n";
static const char* FS =
  "precision mediump float;\n"
  "varying vec2 uv;\n"
  "uniform sampler2D tex;\n"
  "void main() { gl_FragColor = texture2D(tex, uv); }\n";  // AM2R a30.c:336-340

static GLuint compileShader(GLenum type, const char* src, const char* what) {
  STAGE("gles: compiling %s shader", what);
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, NULL);
  glCompileShader(s);
  GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char lg[512]; glGetShaderInfoLog(s, sizeof lg, NULL, lg); STAGE("gles: %s shader COMPILE FAILED: %s", what, lg); }
  else STAGE("gles: %s shader compiled ok", what);
  return s;
}
static bool glesInit() {
  STAGE("gles: GL attributes + SDL_GL_CreateContext before");
  SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 5); SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 6);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 5); SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0); SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);                     // AM2R a30.c:487-493
  glctx = SDL_GL_CreateContext(window);
  STAGE("gles: SDL_GL_CreateContext after -> %p err=%s", (void*)glctx, SDL_GetError());
  if (!glctx) return false;
  STAGE("gles: GL_VERSION=%s GL_RENDERER=%s", (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER));
  const char* vs = getenv("A30_VSYNC");
  SDL_GL_SetSwapInterval(vs && vs[0] == '0' ? 0 : 1);              // vsync on by default (AM2R.sh:23-24)
  prog = glCreateProgram();
  glAttachShader(prog, compileShader(GL_VERTEX_SHADER, VS, "vertex"));
  glAttachShader(prog, compileShader(GL_FRAGMENT_SHADER, FS, "fragment"));
  glBindAttribLocation(prog, 0, "pos");
  glLinkProgram(prog);
  GLint ok; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) { char lg[512]; glGetProgramInfoLog(prog, sizeof lg, NULL, lg); STAGE("gles: program LINK FAILED: %s", lg); return false; }
  STAGE("gles: program linked ok");
  glUseProgram(prog);
  glUniform1i(glGetUniformLocation(prog, "rot"), a30Rot);
  glUniform1i(glGetUniformLocation(prog, "tex"), 0);
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);  // AM2R a30.c:359-363
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, UIW, UIH, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, NULL);   // AM2R a30.c:385
  glPixelStorei(GL_UNPACK_ALIGNMENT, 2);                            // AM2R a30.c:384
  glViewport(0, 0, PANEL_W, PANEL_H);
  glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);                    // AM2R a30.c:387-388
  static const float quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);        // client array: AM2R a30.c:381-383
  glEnableVertexAttribArray(0);
  STAGE("gles: texture+state setup done, glGetError=0x%x", (unsigned)glGetError());
  ui565 = (uint16_t*)malloc((size_t)UIW * UIH * sizeof(uint16_t));
  if (!ui565) { STAGE("gles: ui565 alloc failed"); return false; }
  SDL_ShowCursor(SDL_DISABLE);
  return true;
}
static void glesPresent(int firstFrame) {
  for (size_t i = 0; i < (size_t)UIW * UIH; i++) {                 // 0xAABBGGRR -> RGB565
    uint32_t c = ui[i];                                            // (conversion shape: AM2R a30.c:610-613,
    ui565[i] = (uint16_t)((((c & 0xff) >> 3) << 11) | ((((c >> 8) & 0xff) >> 2) << 5) | (((c >> 16) & 0xff) >> 3));
  }
  if (firstFrame) STAGE("gles-present1: ui->RGB565 conversion done (%d px); glTexSubImage2D before", UIW * UIH);
  glUseProgram(prog);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, UIW, UIH, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, ui565);   // AM2R a30.c:614
  if (firstFrame) STAGE("gles-present1: texSubImage done, glGetError=0x%x", (unsigned)glGetError());
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  if (firstFrame) STAGE("gles-present1: clear done, glGetError=0x%x", (unsigned)glGetError());
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);                           // AM2R a30.c:615
  if (firstFrame) {
    STAGE("gles-present1: draw done, glGetError=0x%x", (unsigned)glGetError());
    STAGE("gles-present1: SDL_GL_SwapWindow before");
  }
  SDL_GL_SwapWindow(window);
  if (firstFrame) STAGE("gles-present1: swap done");
}

// ---- minimal present test (v3, task step 1b): runs BEFORE any UI draw, so a
// crash here proves the present call itself (mali driver / window flags) and a
// pass followed by a later crash proves the UI draw. soft: solid-color fill of
// the window surface through the same lock/row-write path softPresent uses.
// gles: clear + one full-screen quad + swap, each staged with glGetError.
static void minimalPresentTest() {
  if (dispMode == DISP_SOFT) {
    STAGE("minimal-present(soft): SDL_LockSurface before");
    if (SDL_LockSurface(wsurf) < 0) { STAGE("minimal-present(soft): lock FAILED: %s", SDL_GetError()); return; }
    STAGE("minimal-present(soft): locked; filling %dx%d pitch=%d bpp=%d solid", surfW, surfH, surfPitch, surfBpp);
    Uint32 px = SDL_MapRGB(wsurf->format, 20, 40, 120);
    unsigned char* base = (unsigned char*)wsurf->pixels;
    for (int b = 0; b < surfH; b++) {
      unsigned char* row = base + (size_t)b * surfPitch;
      for (int a = 0; a < surfW; a++) {
        if (surfBpp == 32) ((Uint32*)row)[a] = px;
        else ((Uint16*)row)[a] = (Uint16)px;
      }
    }
    SDL_UnlockSurface(wsurf);
    STAGE("minimal-present(soft): filled + unlocked; SDL_UpdateWindowSurface before");
    int ur = SDL_UpdateWindowSurface(window);
    STAGE("minimal-present(soft): SDL_UpdateWindowSurface after -> %d err=%s", ur, SDL_GetError());
  } else if (dispMode == DISP_GLES) {
    STAGE("minimal-present(gles): glClearColor+glClear before");
    glClearColor(0.08f, 0.16f, 0.47f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    STAGE("minimal-present(gles): clear done, glGetError=0x%x", (unsigned)glGetError());
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    STAGE("minimal-present(gles): quad drawn, glGetError=0x%x", (unsigned)glGetError());
    SDL_GL_SwapWindow(window);
    STAGE("minimal-present(gles): swap done");
  }
}

static void present(int frame) {
  int first = (frame <= 3);
  if (dispMode == DISP_SOFT) softPresent(frame == 1);
  else if (dispMode == DISP_GLES) glesPresent(first);
  if (first) STAGE("frame %d presented (%s)", frame, dispMode == DISP_SOFT ? "soft" : dispMode == DISP_GLES ? "gles" : "headless");
  else if (frame % 600 == 0) STAGE("frame %d still running", frame);
}

// ---- font fallback chain (task-verified device fonts). HM_PROBE_FONTDIR
// overrides the search directory (used for the qemu repro with the image's
// rootfs fonts; harmless on device).
static TTF_Font* loadFont() {
  const char* fdir = getenv("HM_PROBE_FONTDIR");
  char dirs[3][256];
  int ndirs = 0;
  if (fdir && fdir[0]) snprintf(dirs[ndirs++], 256, "%s", fdir);
  snprintf(dirs[ndirs++], 256, "/usr/miyoo/res");
  for (int di = 0; di < ndirs; di++) {
    static const char* names[] = { "HENB.TTF", "Helvetica-Neue-2.ttf" };
    for (int i = 0; i < 2; i++) {
      char p[300];
      snprintf(p, sizeof p, "%s/%s", dirs[di], names[i]);
      STAGE("ttf: trying %s", p);
      TTF_Font* f = TTF_OpenFont(p, 15);
      if (f) { STAGE("ttf: opened %s (size 15) -> %p", p, (void*)f); return f; }
      STAGE("ttf: %s failed: %s", p, SDL_GetError());
    }
    DIR* d = opendir(dirs[di]);
    if (d) {
      struct dirent* e;
      while ((e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n > 4 && !strcasecmp(e->d_name + n - 4, ".ttf")) {
          char p[300]; snprintf(p, sizeof p, "%s/%s", dirs[di], e->d_name);
          STAGE("ttf: trying scanned %s", p);
          TTF_Font* f = TTF_OpenFont(p, 15);
          closedir(d);
          if (f) { STAGE("ttf: opened %s (size 15) -> %p", p, (void*)f); return f; }
          STAGE("ttf: %s failed: %s", p, SDL_GetError());
          return NULL;
        }
      }
      closedir(d);
    }
  }
  STAGE("ttf: no font found");
  return NULL;
}

static volatile sig_atomic_t quitFlag;
static void onSignal(int) { quitFlag = 1; }

int main(int argc, char** argv) {
  const char* logPath = argc > 1 ? argv[1] : "/tmp/hotline-a30/probe_visual.log";
  const char* env = getenv("A30_ROT");
  if (argc > 2) a30Rot = atoi(argv[2]) & 3;
  else if (env && env[0]) a30Rot = atoi(env) & 3;
  signal(SIGINT, onSignal); signal(SIGTERM, onSignal);
  setvbuf(stdout, NULL, _IOLBF, 0);

  logF = fopen(logPath, "a");
  if (!logF && !strcmp(logPath, "/tmp/hotline-a30/probe_visual.log")) {
    mkdir("/tmp/hotline-a30", 0777);
    logF = fopen(logPath, "a");
  }
  if (logF) logFd = fileno(logF);
  installCrashHandler();
  STAGE("probe_visual v3 start: log=%s rot=%d HM_PROBE_UI=%s HM_PROBE_NOGLWIN=%s HM_PROBE_FONTDIR=%s A30_ROT=%s A30_VSYNC=%s SDL_VIDEODRIVER=%s",
        logPath, a30Rot, getenv("HM_PROBE_UI") ? getenv("HM_PROBE_UI") : "(unset->soft)",
        getenv("HM_PROBE_NOGLWIN") ? getenv("HM_PROBE_NOGLWIN") : "(unset)",
        getenv("HM_PROBE_FONTDIR") ? getenv("HM_PROBE_FONTDIR") : "(unset)",
        env ? env : "(unset)", getenv("A30_VSYNC") ? getenv("A30_VSYNC") : "(unset->1)",
        getenv("SDL_VIDEODRIVER") ? getenv("SDL_VIDEODRIVER") : "(unset)");
  if (!logF) STAGE("WARNING: cannot open %s — logging to stdout/stderr only", logPath);
  uiModeGles = getenv("HM_PROBE_UI") && !strcmp(getenv("HM_PROBE_UI"), "gles");

  STAGE("SDL_Init(SDL_INIT_VIDEO|SDL_INIT_JOYSTICK|SDL_INIT_TIMER) before");
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_TIMER) != 0) {
    STAGE("SDL_Init FAILED: %s", SDL_GetError());
    return 1;
  }
  STAGE("SDL_Init ok; SDL_GetError='%s'", SDL_GetError());
  SDL_JoystickEventState(SDL_IGNORE);                     // single-path rule: poll only (a30.c:472)

  STAGE("TTF_Init before");
  int tir = TTF_Init();
  STAGE("TTF_Init after -> %d err=%s", tir, SDL_GetError());
  font = (tir == 0) ? loadFont() : NULL;
  if (!font) STAGE("ttf: running WITHOUT font — text disabled, boxes/bars only");

  // window (both display modes need it). HM_PROBE_NOGLWIN=1 creates the soft
  // path's window WITHOUT SDL_WINDOW_OPENGL (task step 3 hedge: if the minimal
  // present test shows SDL_UpdateWindowSurface is the crasher on a GL-flagged
  // mali window, this flag isolates it without a rebuild); the gles fallback
  // recreates the window with the flag when needed.
  int noGlWin = getenv("HM_PROBE_NOGLWIN") && atoi(getenv("HM_PROBE_NOGLWIN"));
  Uint32 wflags = (noGlWin && !uiModeGles) ? 0 : SDL_WINDOW_OPENGL;
  STAGE("SDL_CreateWindow(%dx%d, flags=0x%x) before", PANEL_W, PANEL_H, wflags);
  window = SDL_CreateWindow("Hotline A30 input probe", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, PANEL_W, PANEL_H, wflags);
  STAGE("SDL_CreateWindow after -> %p err=%s", (void*)window, SDL_GetError());
  if (window) {
    if (!uiModeGles) {
      if (softInit()) { dispMode = DISP_SOFT; STAGE("display: SOFT path (window surface)"); }
      else {
        STAGE("display: soft path unavailable — falling back to gles");
        if (noGlWin) {
          STAGE("display: recreating window WITH SDL_WINDOW_OPENGL for the gles fallback");
          SDL_DestroyWindow(window);
          window = SDL_CreateWindow("Hotline A30 input probe", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, PANEL_W, PANEL_H, SDL_WINDOW_OPENGL);
          STAGE("display: window recreated -> %p err=%s", (void*)window, SDL_GetError());
        }
      }
    }
    if (dispMode == DISP_NONE && window && glesInit()) { dispMode = DISP_GLES; STAGE("display: GLES path"); }
  }
  if (dispMode == DISP_NONE) STAGE("display: NONE — running headless (events still logged)");
  if (dispMode != DISP_NONE) minimalPresentTest();

  // enumeration header (screen AND file)
  int n = SDL_NumJoysticks();
  STAGE("joysticks=%d", n);
  char hdr[256];
  int jIdx = -1;
  SDL_Joystick* j = NULL;
  for (int i = 0; i < n; i++) {
    SDL_Joystick* jj = SDL_JoystickOpen(i);
    if (!jj) { STAGE("joy %d: open failed: %s", i, SDL_GetError()); continue; }
    char guid[64];
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(jj), guid, sizeof guid);
    snprintf(hdr, sizeof hdr, "joy %d: name='%s' guid=%s buttons=%d axes=%d hats=%d", i,
             SDL_JoystickNameForIndex(i), guid,
             SDL_JoystickNumButtons(jj), SDL_JoystickNumAxes(jj), SDL_JoystickNumHats(jj));
    emit(hdr, 1);
    STAGE("%s", hdr);
    SDL_JoystickClose(jj);
    if (jIdx < 0) jIdx = i;
  }
  if (jIdx >= 0) j = SDL_JoystickOpen(jIdx);
  if (!j) emit("no joystick to poll — buttons/axes/hats stay neutral", 1);

  // first TTF render test BEFORE the loop: isolates the render suspect from
  // the present suspects. A NULL/bad result disables text instead of crashing.
  if (font) {
    STAGE("first TTF_RenderText_Blended test before");
    SDL_Surface* t = textSurf("probe", col(255, 255, 255, 255));
    STAGE("first TTF render after -> %p w=%d h=%d bpp=%d", (void*)t, t ? t->w : -1, t ? t->h : -1, t && t->format ? t->format->BitsPerPixel : -1);
    if (!t) { STAGE("ttf: render FAILED — disabling text (SDL_GetError=%s)", SDL_GetError()); font = NULL; }
  }

  static Uint8 prevB[MAXB];
  static Sint16 prevA[MAXA];
  static Uint8 prevH = 255;
  Uint32 lastDump = SDL_GetTicks();
  static Uint32 flashUntil[NBUTTONS];
  char ev[160];
  int frame = 0;

  while (!quitFlag) {
    Uint32 frameStart = SDL_GetTicks();
    // events: SDL_QUIT + key/controller events (quit path and Q3 evidence only —
    // keys NEVER feed game input; this probe has no game input at all)
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) quitFlag = 1;
      else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)
        snprintf(ev, sizeof ev, "%s KEY scancode=%d sym=%d", e.type == SDL_KEYDOWN ? "DOWN" : "UP", (int)e.key.keysym.scancode, (int)e.key.keysym.sym), emit(ev, 1);
      else if (e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP)
        snprintf(ev, sizeof ev, "%s CONTROLLER-BTN button=%d (mapping layer)", e.type == SDL_CONTROLLERBUTTONDOWN ? "DOWN" : "UP", (int)e.cbutton.button), emit(ev, 1);
      else if (e.type == SDL_CONTROLLERAXISMOTION)
        snprintf(ev, sizeof ev, "CONTROLLER-AXIS axis=%d value=%d", (int)e.caxis.axis, (int)e.caxis.value), emit(ev, 1);
    }
    if (j) {
      SDL_JoystickUpdate();
      int nb = SDL_JoystickNumButtons(j); if (nb > MAXB) nb = MAXB;
      int na = SDL_JoystickNumAxes(j); if (na > MAXA) na = MAXA;
      for (int i = 0; i < nb; i++) {
        Uint8 v = SDL_JoystickGetButton(j, i);
        if (v != prevB[i]) {
          snprintf(ev, sizeof ev, "BTN %2d %s", i, v ? "DOWN" : "UP");
          emit(ev, 1);
          if (v && i < NBUTTONS) flashUntil[i] = SDL_GetTicks() + 150;   // press flash
          prevB[i] = v;
        }
      }
      for (int i = 0; i < na; i++) {
        Sint16 v = SDL_JoystickGetAxis(j, i);
        if (v != prevA[i]) { snprintf(ev, sizeof ev, "AXIS %2d %6d", i, (int)v); emit(ev, 1); prevA[i] = v; }
      }
      if (SDL_JoystickNumHats(j) > 0) {
        Uint8 h = SDL_JoystickGetHat(j, 0);            // Uint8: the vendor SDL2 headers have no SDL_Hat typedef
        if (h != prevH) { snprintf(ev, sizeof ev, "HAT 0 %u (bit1=U 2=R 4=D 8=L)", (unsigned)h); emit(ev, 1); prevH = h; }
      }
      if (SDL_GetTicks() - lastDump >= 2000) {         // full-state dump (stick centring): file+stdout only
        lastDump = SDL_GetTicks();
        char line[256];
        snprintf(line, sizeof line, "-- state:");
        int nb2 = SDL_JoystickNumButtons(j);
        for (int i = 0; i < nb2 && i < MAXB; i++) if (SDL_JoystickGetButton(j, i)) { char t2[16]; snprintf(t2, sizeof t2, " b%d", i); strncat(line, t2, sizeof line - strlen(line) - 1); }
        int na2 = SDL_JoystickNumAxes(j);
        for (int i = 0; i < na2 && i < MAXA; i++) { char t2[32]; snprintf(t2, sizeof t2, " a%d=%d", i, (int)SDL_JoystickGetAxis(j, i)); strncat(line, t2, sizeof line - strlen(line) - 1); }
        if (SDL_JoystickNumHats(j) > 0) { char t2[24]; snprintf(t2, sizeof t2, " hat=%u", (unsigned)SDL_JoystickGetHat(j, 0)); strncat(line, t2, sizeof line - strlen(line) - 1); }
        emit(line, 0);
      }
    }

    // ---- draw the UI (640x480 landscape). Frame 1 is staged per element
    // (v3, task step 1c): the last "draw1: X before" line without its "done"
    // names the crashing element exactly.
    frame++;
    bool d1 = (frame == 1);
    fillrect(0, 0, UIW, UIH, col(16, 16, 22, 255));
    if (d1) STAGE("draw1: background fill done; header text before");
    char l1[160];
    if (j) {
      const char* nm = SDL_JoystickNameForIndex(jIdx);
      char shortName[64];
      snprintf(shortName, sizeof shortName, "%.44s", nm ? nm : "?");
      snprintf(l1, sizeof l1, "joy%d '%s'  buttons=%d axes=%d hats=%d", jIdx, shortName,
               SDL_JoystickNumButtons(j), SDL_JoystickNumAxes(j), SDL_JoystickNumHats(j));
    } else snprintf(l1, sizeof l1, "joysticks=%d (none open)", n);
    text(8, 4, l1, col(230, 230, 235, 255));
    char l2[200];
    snprintf(l2, sizeof l2, "rot=%d  ui=%s  log=%s  ~30fps  quit: SDL_QUIT/Ctrl-C", a30Rot,
             dispMode == DISP_SOFT ? "soft" : dispMode == DISP_GLES ? "gles" : "headless", logPath);
    text(8, 24, l2, col(150, 150, 160, 255));
    if (d1) STAGE("draw1: header text done; button grid before");
    // buttons: 4x3 grid of cells for indices 0..10
    text(8, 48, "BUTTONS (held = filled, press = flash)", col(120, 200, 255, 255));
    int nbActual = j ? SDL_JoystickNumButtons(j) : 0;
    Uint32 now = SDL_GetTicks();
    for (int i = 0; i < NBUTTONS; i++) {
      int cx = 8 + (i % 4) * 82, cy = 68 + (i / 4) * 78;
      bool held = j && i < nbActual && SDL_JoystickGetButton(j, i);
      bool flash = held && now < flashUntil[i];
      bool reachable = i < nbActual;
      fillrect(cx, cy, 76, 72, flash ? col(200, 255, 120, 255) : held ? col(30, 170, 70, 255) : reachable ? col(44, 44, 54, 255) : col(26, 26, 32, 255));
      border(cx, cy, 76, 72, reachable ? col(90, 90, 105, 255) : col(50, 50, 58, 255));
      char cell[16];
      snprintf(cell, sizeof cell, "%d", i);
      text(cx + 6, cy + 4, cell, held ? col(255, 255, 255, 255) : col(160, 160, 170, 255));
      if (!reachable) text(cx + 20, cy + 30, "n/a", col(90, 90, 100, 255));
    }
    if (d1) STAGE("draw1: button grid done; axis bars before");
    // axes: 6 bipolar bars
    text(348, 48, "AXES (center = 0)", col(120, 200, 255, 255));
    int naActual = j ? SDL_JoystickNumAxes(j) : 0;
    for (int i = 0; i < NAXES; i++) {
      int y = 70 + i * 42;
      bool reachable = i < naActual;
      Sint16 v = (j && reachable) ? SDL_JoystickGetAxis(j, i) : 0;
      char row[48];
      snprintf(row, sizeof row, "A%d = %6d", i, reachable ? (int)v : 0);
      text(348, y, row, reachable ? col(230, 230, 235, 255) : col(90, 90, 100, 255));
      int tx = 348, tw = 276, ty = y + 18, th = 12, cxm = tx + tw / 2;
      fillrect(tx, ty, tw, th, col(36, 36, 46, 255));
      int hw = reachable ? (abs((int)v) * (tw / 2 - 2)) / 32768 : 0;
      if (hw > 0) fillrect(v >= 0 ? cxm : cxm - hw, ty, hw, th, v >= 0 ? col(240, 200, 60, 255) : col(60, 200, 240, 255));
      fillrect(cxm, ty, 1, th, col(200, 200, 210, 255));
      border(tx, ty, tw, th, col(80, 80, 95, 255));
    }
    if (d1) STAGE("draw1: axis bars done; hat indicator before");
    // hat indicator (text left, diamond right — no overlap with the log box)
    int hy = 70 + NAXES * 42 + 8;
    Uint8 hat = (j && SDL_JoystickNumHats(j) > 0) ? SDL_JoystickGetHat(j, 0) : 0;
    char htxt[48];
    snprintf(htxt, sizeof htxt, "HAT %u%s", (unsigned)hat, (j && SDL_JoystickNumHats(j) > 0) ? "" : " (no hat!)");
    text(348, hy, htxt, col(230, 230, 235, 255));
    int hx = 560, hcy = hy + 22;
    struct { int dx, dy; unsigned bit; } hd[4] = { {0, -26, SDL_HAT_UP}, {0, 14, SDL_HAT_DOWN}, {-26, 0, SDL_HAT_LEFT}, {14, 0, SDL_HAT_RIGHT} };
    for (int i = 0; i < 4; i++) {
      bool lit = (hat & hd[i].bit) != 0;
      fillrect(hx + hd[i].dx, hcy + hd[i].dy, 12, 12, lit ? col(60, 240, 120, 255) : col(44, 44, 54, 255));
      border(hx + hd[i].dx, hcy + hd[i].dy, 12, 12, col(90, 90, 105, 255));
    }
    if (d1) STAGE("draw1: hat done; event log before");
    // event log (newest last)
    fillrect(8, hy + 52, UIW - 16, UIH - (hy + 52) - 4, col(10, 10, 14, 255));
    border(8, hy + 52, UIW - 16, UIH - (hy + 52) - 4, col(70, 70, 85, 255));
    int ly = hy + 56;
    for (int i = 0; i < ringN; i++) {
      int idx = (ringPut - ringN + i + NLOG * 2) % NLOG;
      text(14, ly, ring[idx], col(180, 230, 180, 255));
      ly += 14;
    }
    if (!font) text(14, hy + 56, "(no font — raw events go to the log file only)", col(240, 160, 160, 255));
    if (d1) STAGE("draw1: all elements done");

    if (dispMode != DISP_NONE) present(frame);
    Uint32 elapsed = SDL_GetTicks() - frameStart;
    if (elapsed < 33) SDL_Delay(33 - elapsed);            // ~30 fps cap
  }

  STAGE("quit requested — cleaning up");
  if (logF) fclose(logF);
  if (dispMode == DISP_GLES && glctx) SDL_GL_DeleteContext(glctx);
  if (window) SDL_DestroyWindow(window);
  if (rotTable) free(rotTable);
  if (ui565) free(ui565);
  if (font) TTF_CloseFont(font);
  TTF_Quit();
  SDL_Quit();
  STAGE("clean exit");
  return 0;
}
