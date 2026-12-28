// a30_main.cpp — Miyoo A30 (spruceOS) platform layer for the Hotline Miami
// PSP-port runtime. Ports the platform services of runtime/psp_main.cpp —
// which is #ifdef __PSP__ throughout (psp_main.cpp:3) and cannot be reused —
// to SDL2 + GLES2, following spike/g1-analysis/DESIGN.md §2.
//
// The game engine itself is reused unchanged from upstream/hotline-psp/runtime
// (read-only): engine.cpp, core.cpp, gfx.cpp, gfx_soft.cpp (the reference
// picture, gfx_soft.cpp:1), mixer.cpp, pack.cpp, layout.cpp, fmath.cpp and
// controls.h, plus G0's generated game code in upstream/hotline-psp/build/gen.
//
// Modes:
//   hotel-a30  [data-dir]                    play: SDL window + GLES2 present + audio + pad
//   hotel-a30  --bench FILE.hmr [data-dir]   replay bench: 60 Hz steps, checksum every 60
//   hotel-bench (built without HM_A30_SDL)   bench only, links no SDL/GLES: runs under
//                                            qemu-arm-static for the pre-device checksum
//                                            smoke test (DESIGN.md §7.4)
//
// Working directory = the game folder on the SD card (the launcher cds there,
// AM2R.sh:13 pattern). Files read/written there:
//   data/            asset pack (meta/rooms/pix/sound + music/) — loadPack, engine.cpp:21
//   save.dat/.new/.bad  atomic progress, pack.cpp:52-59 format, psp_main.cpp:33-53 dance
//   log.txt          this run's log (rotated to log-prev.txt at start, AM2R.sh:36)
//   controls.txt     layout/assist tuning, psp_main.cpp:78-81 (optional)
//   pad.txt / acts.txt  scripted-input test hooks, psp_main.cpp:72-75 (optional)
//
// Present geometry (DESIGN.md §2.4): the 480x270 canvas (engine.h:24) is
// stretched to the full 640x480 logical screen (4:3 panel, not the PSP's
// widescreen) and rotated into the 480x640 panel by the GLES2 present shader.
#include "engine.h"
#include "sound.h"
#include "controls.h"
#include "replay.h"
#include "layout.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <csignal>
#include <ctime>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include <algorithm>
#include <unistd.h>
#ifdef HM_A30_GLES
#include <zlib.h>
#include <cmath>
#include <cerrno>
#include <climits>
#include <sys/stat.h>
#endif

extern bool paintScreen;   // gfx.cpp:9; gates pixel fill only (gfx_soft.cpp:44)

// ---- logging: log.txt is the evidence channel on device (the spruce harness
// tails it, PaperBoat-A30-PORT.md:117); stdout mirrors when no file is open.
// Line-buffered + explicit flush: the log tail is lost on force-quit otherwise
// (device.md:188-193). The PSP needed a background log thread because card
// opens cost ~10 ms (psp_main.cpp:27-28); SD write cost on the A30 is
// unmeasured (DESIGN.md R2/Q6) — if per-line writes ever stall a step, add
// the psp_main.cpp:51-52 quiet-period throttle rather than a thread.
static FILE* logF;
void a30Log(const char* f, ...) {
  char b[400];   // psp_main.cpp:54 uses the same bound
  va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
  size_t n = strlen(b);
  if (logF) { fwrite(b, 1, n, logF); fflush(logF); }
  else { fwrite(b, 1, n, stdout); fflush(stdout); }
}
static void logOpen() {
  if (access("log.txt", F_OK) == 0) rename("log.txt", "log-prev.txt");
  logF = fopen("log.txt", "a");
  if (logF) setvbuf(logF, nullptr, _IOLBF, 0);
}
static void logClose() { if (logF) { fflush(logF); fclose(logF); logF = nullptr; } }

// Monotonic microseconds, 32-bit like the PSP clock (psp_main.cpp:26): wraps
// every ~71.6 min; every use is a short delta (uint32 subtraction is wrap-safe).
static uint32_t nowUs() {
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)((uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000u);
}

static volatile sig_atomic_t quitFlag;
static void onSignal(int) { quitFlag = 1; }   // launcher kill -> clean exit (TMNT.sh:136-139 trap pattern)

// ---- saves: the psp_main.cpp:33-53 dance, POSIX-ified. save.dat is only ever
// replaced by renaming a complete save.new over it, so a power cut leaves one
// good file (FAT has no fsync; the rename is the commit point — DESIGN.md §6.2).
static std::string savePath, saveNewPath;
static std::mutex saveMtx;
static char saveBuf[8192];        // psp_main.cpp:34
static int saveLen;
static bool half;                 // psp_main.cpp:34,39: save.dat gone, save.new not yet renamed
static bool saving = true;

static void saveWrite() {         // port of psp_main.cpp:37-42 minus the semaphores (synchronous writer)
  std::lock_guard<std::mutex> g(saveMtx);
  int n = saveLen; if (!n) return;
  bool ok = false;
  if (half) {                     // psp_main.cpp:39: save.new is the only good file — restore, never overwrite
    remove(savePath.c_str());
    if (rename(saveNewPath.c_str(), savePath.c_str()) != 0) return;   // keep half; retry next round
    half = false;
  }
  FILE* d = fopen(saveNewPath.c_str(), "wb");
  if (d) { ok = fwrite(saveBuf, 1, (size_t)n, d) == (size_t)n; ok = fclose(d) == 0 && ok; }
  if (ok) { bool gone = remove(savePath.c_str()) == 0; ok = rename(saveNewPath.c_str(), savePath.c_str()) == 0; half = gone && !ok; }   // psp_main.cpp:41
  if (ok) saveLen = 0;
}

static bool saveRead(const char* p) {   // port of psp_main.cpp:43-46: retry transient opens ~2 s
  static char b[8192];
  for (int k = 0; k < 10; k++) {
    if (k) usleep(200000);
    FILE* d = fopen(p, "rb");
    if (!d) { if (access(p, F_OK) != 0) return false; continue; }
    int n = (int)fread(b, 1, sizeof b, d); fclose(d);
    if (n >= 0) return n > 0 && saveRestore(std::string(b, n));
  }
  return false;
}

static void saveCheck() {         // port of psp_main.cpp:47-50: hand over what the game wrote, per step
  if (!saving) return;
  static int ver = -1; static std::string last;
  if (filesVer == ver) return;
  ver = filesVer;
  std::string t = saveText();
  if (t == last || t.size() > sizeof saveBuf) {
    if (t != last) a30Log("progress is too big to save: %d\n", (int)t.size());   // psp_main.cpp:49
    return;
  }
  last = t;
  memcpy(saveBuf, t.data(), t.size()); saveLen = (int)t.size();
  saveWrite();
}

static void saveInit() {          // port of psp_main.cpp:176
  savePath = "save.dat"; saveNewPath = "save.new";
  bool ok = saveRead(savePath.c_str());
  bool spare = !ok && saveRead(saveNewPath.c_str());
  if (!ok && access(savePath.c_str(), F_OK) == 0) {
    remove("save.bad"); rename(savePath.c_str(), "save.bad");
    a30Log("save.dat was unreadable: kept as save.bad\n");
  }
  if (spare) { ok = true; if (rename(saveNewPath.c_str(), savePath.c_str()) != 0) half = true; a30Log("progress taken from save.new\n"); }
  a30Log("save file: %s\n", ok ? "loaded" : "none");
}

static void saveFlushExit() {     // port of psp_main.cpp:196-197
  saveCheck();
  for (int k = 0; k < 25 && saveLen; k++) { saveWrite(); if (saveLen) usleep(200000); }
  if (saveLen) a30Log("progress could not be saved\n");
}

// ---- control scheme: port of psp_main.cpp:78-81 (controls.txt + layout.dat)
static void schemeRead(bool start) {
  if (start && !layoutSaved()) { padLayout = MODERN; padAssist = 1; }   // psp_main.cpp:79: first run = MODERN with assist
  FILE* f = fopen("controls.txt", "r");
  std::vector<std::pair<std::string, int>> own;
  if (f) {
    char l[200], k[32], v[32];
    while (fgets(l, sizeof l, f)) {
      if (!schemeSplit(l, k, v)) continue;
      else if (strcmp(k, "layout")) { if (v[0] == '-' || (v[0] >= '0' && v[0] <= '9')) own.push_back({k, atoi(v)}); else a30Log("controls.txt: %s needs a number\n", k); }
      else if (int c = v[0]; start && strchr("mcd", c)) padLayout = c == 'm' ? MODERN : c == 'd' ? DPAD : CLASSIC, padAssist = c != 'c';
    }
    fclose(f);
  }
  scheme = schemeOf(padLayout, padAssist);
  for (auto& q : own) if (!schemeLine(q.first.c_str(), q.second)) a30Log("controls.txt: no setting called %s\n", q.first.c_str());
  a30Log("layout %d, assist %d\n", padLayout, padAssist);
}

// ---- scripted-input test hooks: port of psp_main.cpp:72-75. The PSP's
// -99/-98/-97 sleep-test actions are PSP-only and skipped.
struct Pad { int a, b; unsigned k; int x, y; };
static std::vector<Pad> pad; static int padEnd;
static void readPad() {
  FILE* f = fopen("pad.txt", "r"); if (!f) return;
  Pad p; while (fscanf(f, "%d %d %x %d %d", &p.a, &p.b, &p.k, &p.x, &p.y) == 5) { pad.push_back(p); padEnd = std::max(padEnd, p.b); }
  fclose(f);
  a30Log("pad.txt: %zu ranges, padEnd %d\n", pad.size(), padEnd);
}
static void padActs() {
  static std::vector<std::pair<int, int>> v; static bool read;
  if (!read) { read = true; if (FILE* f = fopen("acts.txt", "r")) { int a, c; while (fscanf(f, "%d %d", &a, &c) == 2) v.push_back({a, c}); fclose(f); } }
  for (auto& q : v) if (q.first == frameNo) replayAct(q.second);
}

#ifdef HM_A30_SDL
#include <SDL2/SDL.h>
#include <GLES2/gl2.h>
#include "a30_input.h"
#include "a30_audio.h"
#include "a30_extract.h"
#include "a30_font.h"

// ---- window + GLES2 present (DESIGN.md §2.4; AM2R a30.c:488-515 pattern)
static const int PANEL_W = 480, PANEL_H = 640;   // the portrait panel (device.md:44-45)
static int a30Rot = 3;   // A30_ROT env override. 3 = the value AM2R verified on-panel
                         // (AM2R-A30-PORT.md:102-103; a30.c:53,458-459). TODO(Q2): confirm
                         // upright for 16:9 content on the first device session.

// The A30 panel is 4:3 (640x480 landscape, scanned 480x640), not the PSP's
// widescreen: the 480x270 canvas fills the whole panel (vertical stretch
// 4/3) instead of being letterboxed to 640x360. Quad corners are (x,y) in
// clip space, top-left..bottom-right in triangle-strip order; uv maps
// (-1,+1) to canvas top-left (0,0) and (+1,-1) to bottom-right (1,1).
static const char* PRESENT_VS =
  "attribute vec2 pos;\n"
  "uniform int rot;\n"
  "varying vec2 uv;\n"
  "void main() {\n"
  "  uv = vec2(pos.x * 0.5 + 0.5, (1.0 - pos.y) * 0.5);\n"
  "  vec2 p = pos;\n"
  "  if (rot == 1) p = vec2(pos.y, -pos.x);\n"
  "  else if (rot == 2) p = vec2(-pos.x, -pos.y);\n"
  "  else if (rot == 3) p = vec2(-pos.y, pos.x);\n"     // rot cases: AM2R a30.c:331-333
  "  gl_Position = vec4(p, 0.0, 1.0);\n"
  "}\n";
static const char* PRESENT_FS =
  "precision mediump float;\n"
  "varying vec2 uv;\n"
  "uniform sampler2D tex;\n"
  "void main() { gl_FragColor = vec4(texture2D(tex, uv).rgb, 1.0); }\n";   // alpha MUST be 1: the A30 LCD layer blends by it (2026-12-25 black-screen fix)

static SDL_Window* window;
static SDL_GLContext glctx;
static GLuint presentProg, presentTex;
static bool gfxInited = false;
static const float presentQuad[] = { -1.f, 1.f,  1.f, 1.f,  -1.f, -1.f,  1.f, -1.f };   // full 640x480 panel, clip space
#ifdef HM_A30_GLES
// spike/gl/gfx_gles.cpp: GLES2 backend (gfx_soft.cpp replaced). The screen
// lives in a 480x270 RGBA8 FBO whose texture has row 0 = game top, exactly the
// convention the present shader below already samples.
extern unsigned gfxGlesScreenTex();
extern void gfxGlesReport();
extern unsigned gfxGlesDraws, gfxGlesTris;
extern bool gfxGlesGrabScreen(std::vector<uint8_t>& rgba, int& w, int& h);
extern bool gfxGlesGrabPicture(int pix, int w, int h, std::vector<uint8_t>& rgba, int& outW, int& outH);
#endif

static GLuint compileShader(GLenum type, const char* src) {   // AM2R a30.c:307-319
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[512]; glGetShaderInfoLog(s, sizeof log, nullptr, log); a30Log("A30: shader compile failed: %s\n", log); }
  return s;
}

static bool gfxA30Init() {
  if (gfxInited) return true;
  // Match the device-proven AM2R init (a30.c:467,484-486): explicit SDL_Init
  // and an ES 2.0 context profile before window creation. Without the profile
  // attributes SDL can select an EGL config/surface that renders but is not
  // what the Mali fbdev window presents (black panel; 2026-12-25).
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_JOYSTICK) != 0) {
    a30Log("A30: SDL_Init failed: %s\n", SDL_GetError()); return false;
  }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 5); SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 6);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 5); SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0); SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);                       // AM2R a30.c:487-493
  window = SDL_CreateWindow("Hotline Miami (A30)", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, PANEL_W, PANEL_H, SDL_WINDOW_OPENGL);
  if (!window) { a30Log("A30: window failed: %s\n", SDL_GetError()); return false; }
  glctx = SDL_GL_CreateContext(window);
  if (!glctx) { a30Log("A30: GL context failed: %s\n", SDL_GetError()); return false; }
  const char* vs = getenv("A30_VSYNC"); int interval = (vs && vs[0] == '0') ? 0 : 1;   // AM2R a30.c:506-509; vsync on by default: the mali driver tears otherwise (AM2R.sh:23-24)
  SDL_GL_SetSwapInterval(interval);
  const char* rotEnv = getenv("A30_ROT"); if (rotEnv) a30Rot = atoi(rotEnv) & 3;
  a30Log("A30: GLES2 %s, panel %dx%d, canvas %dx%d -> full 640x480 (4:3 stretch), rot %d, vsync %d\n",
         (const char*)glGetString(GL_RENDERER), PANEL_W, PANEL_H, CANVAS_W, CANVAS_H, a30Rot, interval);
  presentProg = glCreateProgram();
  glAttachShader(presentProg, compileShader(GL_VERTEX_SHADER, PRESENT_VS));
  glAttachShader(presentProg, compileShader(GL_FRAGMENT_SHADER, PRESENT_FS));
  glBindAttribLocation(presentProg, 0, "pos");                       // AM2R a30.c:341
  glLinkProgram(presentProg);
  GLint ok; glGetProgramiv(presentProg, GL_LINK_STATUS, &ok);
  if (!ok) { char log[512]; glGetProgramInfoLog(presentProg, sizeof log, nullptr, log); a30Log("A30: present program didn't link: %s\n", log); return false; }
  glUseProgram(presentProg);
  glUniform1i(glGetUniformLocation(presentProg, "rot"), a30Rot);
  glUniform1i(glGetUniformLocation(presentProg, "tex"), 0);
#ifndef HM_A30_GLES
  // gfx_soft build: RGBA8 upload texture (Px is R-lowest => little-endian memory
  // is RGBA; COORDINATOR-PROMPT.md:50-52). The GLES build presents straight
  // from the backend's screen FBO texture instead (gfxGlesScreenTex).
  glGenTextures(1, &presentTex);
  glBindTexture(GL_TEXTURE_2D, presentTex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);   // AM2R a30.c:359-363
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, CANVAS_W, CANVAS_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
#endif
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glViewport(0, 0, PANEL_W, PANEL_H);
  glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);                      // AM2R a30.c:387-388
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, presentQuad);    // client array: AM2R a30.c:381-383
  glEnableVertexAttribArray(0);
  SDL_ShowCursor(SDL_DISABLE);                                        // AM2R a30.c:513
  gfxInited = true;
  return true;
}

static void presentA30() {
  glUseProgram(presentProg);
#ifdef HM_A30_GLES
  // Present the backend's 480x270 screen FBO texture to the panel: default
  // framebuffer 0, panel viewport, no blend/scissor, client-side quad (the
  // backend batches through its own VBO, so attribute 0 is re-pointed here and
  // attributes 1/2 are off).
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, PANEL_W, PANEL_H);
  glDisable(GL_BLEND);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_DEPTH_TEST);
  GLuint stex = gfxGlesScreenTex();
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, presentQuad);
  glEnableVertexAttribArray(0);
  glDisableVertexAttribArray(1);
  glDisableVertexAttribArray(2);
  if (stex) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, stex);
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  } else {
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
  }
#else
  glBindTexture(GL_TEXTURE_2D, presentTex);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, CANVAS_W, CANVAS_H, GL_RGBA, GL_UNSIGNED_BYTE, canvas());   // engine.h:31
  glClearColor(0.f, 0.f, 0.f, 1.f);
  glClear(GL_COLOR_BUFFER_BIT);                                       // letterbox bars
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
#endif
  SDL_GL_SwapWindow(window);                                          // vsynced: this is the "wait for the refresh" (DESIGN.md §2.3)
}


// ---- first-run asset extraction UI (PaperBoat A30BootScreen-style) --------
#if defined(HM_A30_GLES)
namespace {
constexpr int BOOT_W = 640, BOOT_H = 480;
struct BootColor { uint8_t r, g, b; };
constexpr BootColor kBootBg{20, 18, 27};
constexpr BootColor kBootCard{34, 31, 45};
constexpr BootColor kBootPink{255, 62, 138};
constexpr BootColor kBootTeal{54, 222, 208};
constexpr BootColor kBootCream{245, 240, 230};
constexpr BootColor kBootYellow{255, 210, 54};
constexpr BootColor kBootOrange{255, 146, 48};
constexpr BootColor kBootDim{150, 146, 164};
constexpr BootColor kBootRed{236, 64, 64};

struct BootCanvas {
  std::vector<uint8_t> px;
  BootCanvas() : px((size_t)BOOT_W * BOOT_H * 4, 0) {}
  void clear(BootColor c) {
    for (size_t i = 0; i < (size_t)BOOT_W * BOOT_H; i++) {
      uint8_t* p = &px[i * 4];
      p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
    }
  }
  void load(const std::vector<uint8_t>& bg) {
    if (bg.size() == (size_t)BOOT_W * BOOT_H * 4) px = bg;
  }
  static void blendPixel(uint8_t* p, uint8_t r, uint8_t g, uint8_t b, int a) {
    if (a <= 0) return;
    if (a > 255) a = 255;
    int ia = 255 - a;
    p[0] = (uint8_t)((r * a + p[0] * ia + 127) / 255);
    p[1] = (uint8_t)((g * a + p[1] * ia + 127) / 255);
    p[2] = (uint8_t)((b * a + p[2] * ia + 127) / 255);
    p[3] = 255;
  }
  void blendRect(int x0, int y0, int x1, int y1, BootColor c, int a) {
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 > BOOT_W) x1 = BOOT_W; if (y1 > BOOT_H) y1 = BOOT_H;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++)
      blendPixel(&px[((size_t)y * BOOT_W + x) * 4], c.r, c.g, c.b, a);
  }
  void rect(int x0, int y0, int x1, int y1, BootColor c) {
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 > BOOT_W) x1 = BOOT_W; if (y1 > BOOT_H) y1 = BOOT_H;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
      uint8_t* p = &px[((size_t)y * BOOT_W + x) * 4];
      p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
    }
  }
  void frame(int x0, int y0, int x1, int y1, BootColor c, int t = 2) {
    rect(x0, y0, x1, y0 + t, c); rect(x0, y1 - t, x1, y1, c);
    rect(x0, y0, x0 + t, y1, c); rect(x1 - t, y0, x1, y1, c);
  }
  void text(int x, int y, int scale, BootColor c, const char* t) {
    textScaled(x, y, scale, scale, c, t);
  }
  void textScaled(int x, int y, int sx, int sy, BootColor c, const char* t) {
    if (!t) return;
    for (; *t; t++) {
      unsigned ch = (unsigned char)*t;
      if (ch < 0x20 || ch > 0x7E) { x += 8 * sx; continue; }
      const uint8_t* g = kA30Font[ch - 0x20];
      for (int gy = 0; gy < 8; gy++) for (int gx = 0; gx < 8; gx++) {
        if (g[gy] & (1u << gx)) rect(x + gx * sx, y + gy * sy, x + (gx + 1) * sx, y + (gy + 1) * sy, c);
      }
      x += 8 * sx;
    }
  }
  int textWidth(const char* t, int scale) { return (int)strlen(t) * 8 * scale; }
  void textCentered(int cx, int y, int scale, BootColor c, const char* t) {
    text(cx - textWidth(t, scale) / 2, y, scale, c, t);
  }
  int wrap(int x, int y, int scale, BootColor c, const std::string& msg, int maxCols, int maxLines) {
    int line = 0;
    size_t i = 0;
    while (i < msg.size() && line < maxLines) {
      while (i < msg.size() && (msg[i] == '\n' || msg[i] == ' ')) i++;
      if (i >= msg.size()) break;
      size_t end = i;
      size_t lastSpace = std::string::npos;
      while (end < msg.size() && msg[end] != '\n') {
        if (msg[end] == ' ') lastSpace = end;
        if ((int)(end - i + 1) > maxCols) break;
        end++;
      }
      size_t cut = end;
      if (end < msg.size() && msg[end] != '\n' && lastSpace != std::string::npos && lastSpace > i) cut = lastSpace;
      if ((int)(cut - i) > maxCols) cut = i + (size_t)maxCols;
      std::string ln = msg.substr(i, cut - i);
      text(x, y + line * (9 * scale + 4), scale, c, ln.c_str());
      line++;
      i = (cut < end) ? cut : end;
      if (i < msg.size() && msg[i] == '\n') i++;
    }
    return line;
  }
};

GLuint bootTex = 0;
std::vector<uint8_t> bootCollageBg;

void bootSetMaskPreviews(const std::vector<A30MaskPreview>& masks) {
  BootCanvas cv;
  const BootColor top{46, 28, 54}, bot{16, 12, 26};
  for (int y = 0; y < BOOT_H; y++) {
    int t = y * 255 / (BOOT_H - 1);
    uint8_t r = (uint8_t)((top.r * (255 - t) + bot.r * t + 127) / 255);
    uint8_t g = (uint8_t)((top.g * (255 - t) + bot.g * t + 127) / 255);
    uint8_t b = (uint8_t)((top.b * (255 - t) + bot.b * t + 127) / 255);
    BootColor rowc{r, g, b};
    for (int x = 0; x < BOOT_W; x++) {
      uint8_t* p = &cv.px[((size_t)y * BOOT_W + x) * 4];
      p[0] = rowc.r; p[1] = rowc.g; p[2] = rowc.b; p[3] = 255;
    }
  }
  if (!masks.empty()) {
    // PaperBoat-style overlapping mask collage, but with scattered positions,
    // varied sizes/alpha and shuffled masks instead of a visible grid.
    uint32_t rng = 0x9E3779B9u;
    auto nextRand = [&]() {
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      return rng;
    };
    std::vector<int> order(masks.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    for (size_t i = order.size(); i > 1; i--) {
      size_t j = (size_t)(nextRand() % (uint32_t)i);
      std::swap(order[i - 1], order[j]);
    }
    const int tiles = 130;
    for (int n = 0; n < tiles; n++) {
      int size = 58 + (int)(nextRand() % 58);                  // 58..115 px
      int x0 = (int)(nextRand() % (uint32_t)(BOOT_W + 80)) - 40;
      int y0 = (int)(nextRand() % (uint32_t)(BOOT_H + 80)) - 40;
      int alpha = 135 + (int)(nextRand() % 80);               // 135..214
      bool flip = (nextRand() & 1) != 0;
      const A30MaskPreview& m = masks[(size_t)order[(size_t)n % order.size()]];
      if (m.w <= 0 || m.h <= 0 || m.rgba.size() < (size_t)m.w * m.h * 4) continue;
      int h = size * m.h / m.w;
      if (h < 1) h = 1;
      for (int py = 0; py < h; py++) {
        int dy = y0 + py;
        if (dy < 0 || dy >= BOOT_H) continue;
        int sy = (int)((long long)py * m.h / h);
        if (sy >= m.h) sy = m.h - 1;
        for (int px = 0; px < size; px++) {
          int dx = x0 + px;
          if (dx < 0 || dx >= BOOT_W) continue;
          int sx = (int)((long long)px * m.w / size);
          if (sx >= m.w) sx = m.w - 1;
          if (flip) sx = m.w - 1 - sx;
          const uint8_t* sp = &m.rgba[((size_t)sy * m.w + sx) * 4];
          int a = (int)sp[3] * alpha / 255;
          if (a) BootCanvas::blendPixel(&cv.px[((size_t)dy * BOOT_W + dx) * 4], sp[0], sp[1], sp[2], a);
        }
      }
    }
  }
  // Semi-transparent status card over the collage (PaperBoat keeps the
  // collage visible in the margins and faintly behind the status text).
  cv.blendRect(186, 8, 634, 432, kBootCard, 168);
  bootCollageBg = cv.px;
}

void bootPresent(const BootCanvas& cv) {
  if (!bootTex) {
    glGenTextures(1, &bootTex);
    glBindTexture(GL_TEXTURE_2D, bootTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, BOOT_W, BOOT_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  }
  glBindTexture(GL_TEXTURE_2D, bootTex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, BOOT_W, BOOT_H, GL_RGBA, GL_UNSIGNED_BYTE, cv.px.data());
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, PANEL_W, PANEL_H);
  glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_DEPTH_TEST);
  glUseProgram(presentProg);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, bootTex);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, presentQuad);
  glEnableVertexAttribArray(0);
  glDisableVertexAttribArray(1); glDisableVertexAttribArray(2);
  glClearColor(0.f, 0.f, 0.f, 1.f);
  glClear(GL_COLOR_BUFFER_BIT);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  SDL_GL_SwapWindow(window);
}

void bootChrome(BootCanvas& cv) {
  cv.rect(0, 0, BOOT_W, 4, kBootPink);
  // left title card
  cv.rect(8, 8, 182, 172, kBootCard);
  cv.frame(8, 8, 182, 172, kBootPink, 2);
  // HOTLINE / MIAMI fill the whole square card (no A30 PORT caption).
  const char* l1 = "HOTLINE";
  const char* l2 = "MIAMI";
  cv.textScaled(95 - (7 * 8 * 3) / 2, 21, 3, 8, kBootTeal, l1);
  cv.textScaled(95 - (5 * 8 * 4) / 2, 95, 4, 8, kBootPink, l2);
}

void bootScreen(const char* stage, int pct, const char* sub) {
  BootCanvas cv;
  if (!bootCollageBg.empty()) cv.load(bootCollageBg);
  else cv.clear(kBootBg);
  bootChrome(cv);
  const int tx = 194;
  cv.text(tx, 24, 3, kBootPink, "FIRST-RUN SETUP");
  cv.text(tx, 62, 2, kBootCream, "GAME DATA EXTRACTION");
  char pb[16];
  snprintf(pb, sizeof pb, "%d%%", pct < 0 ? 0 : pct);
  cv.text(tx, 92, 5, kBootCream, pb);
  // progress bar
  cv.rect(tx, 150, tx + 420, 182, kBootCard);
  cv.frame(tx, 150, tx + 420, 182, kBootPink, 2);
  int inner = 420 - 8;
  int fill = inner * (pct < 0 ? 0 : pct) / 100;
  if (fill > 0) {
    cv.rect(tx + 4, 154, tx + 4 + fill, 178, kBootYellow);
    cv.rect(tx + 4, 154, tx + 4 + fill, 158, kBootCream);
  }
  cv.text(tx, 200, 2, kBootCream, stage ? stage : "");
  if (sub && sub[0]) {
    char sb[40];
    snprintf(sb, sizeof sb, "%.27s", sub);
    cv.text(tx, 230, 2, kBootTeal, sb);
  }
  cv.text(tx, 300, 2, kBootOrange, "THIS HAPPENS ONCE.");
  cv.text(tx, 330, 2, kBootOrange, "EXTRACTION CAN TAKE");
  cv.text(tx, 358, 2, kBootOrange, "SEVERAL MINUTES.");
  cv.text(tx, 398, 2, kBootRed, "DO NOT POWER OFF");
  bootPresent(cv);
}

void bootFailScreen(const std::string& error) {
  BootCanvas cv;
  if (!bootCollageBg.empty()) cv.load(bootCollageBg);
  else cv.clear(kBootBg);
  cv.blendRect(0, 0, BOOT_W, BOOT_H, kBootBg, 140);
  cv.rect(0, 0, BOOT_W, 4, kBootRed);
  cv.text(28, 26, 3, kBootPink, "FIRST-RUN SETUP FAILED");
  cv.rect(28, 62, 612, 64, kBootPink);
  std::string e = error.empty() ? "Could not prepare the game data." : error;
  cv.wrap(28, 84, 2, kBootCream, e, 37, 4);
  cv.wrap(28, 224, 2, kBootDim,
          "Put the PSP release zip or the\nHotlineMiami.gmx source folder\n(HotlineMiami.project.gmx) in\nthe Hotline Miami folder, or\nprepare data on a PC with prep.sh,\nthen launch again.",
          37, 6);
  cv.text(28, 424, 2, kBootYellow, "PRESS ANY BUTTON TO QUIT.");
  bootPresent(cv);
}

void bootWaitButton() {
  for (;;) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      if (ev.type == SDL_QUIT) return;
      if (ev.type == SDL_KEYDOWN || ev.type == SDL_JOYBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONDOWN) return;
    }
    SDL_Delay(16);
  }
}

struct BootExtractUi : A30ExtractUi {
  std::string stage, sub;
  int pct = 0;
  uint32_t lastDraw = 0;
  bool quit = false;

  void pollQuit() {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) if (ev.type == SDL_QUIT) quit = true;
  }
  void update(const char* st, int p, const char* sb) override {
    if (st) stage = st;
    if (sb) sub = sb;
    pct = p;
    uint32_t now = SDL_GetTicks();
    if (now - lastDraw >= 40) {
      lastDraw = now;
      pollQuit();
      bootScreen(stage.c_str(), pct, sub.c_str());
    }
  }
  bool cancelled() override { pollQuit(); return quit; }
};
}  // namespace
#endif  // HM_A30_GLES

// ---- spruceOS menu artwork (JSR/RCR pattern) ------------------------------
// Once the title screen has been drawn, grab it from the screen FBO and write
// ../Imgs/<game folder>.png + .qoi (the A30PORTS menu artwork). Generated from
// the game's own title screen at run time, never shipped in the package.
// Existing valid PNG artwork is left alone (user custom art / already done).
#ifdef HM_A30_GLES
static void iconPutBE32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}
static int iconPngChunk(FILE* f, const char* type, const uint8_t* data, uint32_t len) {
  uint8_t head[8], crc[4];
  iconPutBE32(head, len); memcpy(head + 4, type, 4);
  if (fwrite(head, 1, 8, f) != 8) return -1;
  if (len && fwrite(data, 1, len, f) != len) return -1;
  uLong sum = crc32(0L, (const Bytef*)type, 4);
  if (len) sum = crc32(sum, data, len);
  iconPutBE32(crc, (uint32_t)sum);
  return fwrite(crc, 1, 4, f) == 4 ? 0 : -1;
}
static bool iconWritePng(const char* path, unsigned w, unsigned h, const uint8_t* rgba) {
  size_t stride = (size_t)w * 4, raw_size = (stride + 1) * h;
  uint8_t* raw = (uint8_t*)malloc(raw_size);
  uLongf zlen = compressBound((uLong)raw_size);
  uint8_t* z = (uint8_t*)malloc(zlen);
  if (!raw || !z) { free(raw); free(z); return false; }
  for (unsigned y = 0; y < h; y++) {
    uint8_t* row = raw + (stride + 1) * y;
    row[0] = 0;
    const uint8_t* src = rgba + (size_t)y * stride;
    for (unsigned x = 0; x < w; x++) {
      row[1 + x * 4 + 0] = src[x * 4 + 0]; row[1 + x * 4 + 1] = src[x * 4 + 1];
      row[1 + x * 4 + 2] = src[x * 4 + 2]; row[1 + x * 4 + 3] = src[x * 4 + 3];
    }
  }
  bool ok = compress2(z, &zlen, raw, (uLong)raw_size, 6) == Z_OK;
  free(raw);
  if (ok) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    uint8_t ihdr[13]; iconPutBE32(ihdr, w); iconPutBE32(ihdr + 4, h);
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    FILE* f = fopen(path, "wb");
    ok = f && fwrite(sig, 1, 8, f) == 8 &&
         iconPngChunk(f, "IHDR", ihdr, sizeof ihdr) == 0 &&
         iconPngChunk(f, "IDAT", z, (uint32_t)zlen) == 0 &&
         iconPngChunk(f, "IEND", nullptr, 0) == 0;
    if (f && fclose(f)) ok = false;
  }
  free(z);
  return ok;
}
static bool iconWriteQoi(const char* path, unsigned w, unsigned h, const uint8_t* rgba) {
  FILE* f = fopen(path, "wb");
  if (!f) return false;
  uint8_t header[14] = {'q','o','i','f',0,0,0,0,0,0,0,0,4,0};
  iconPutBE32(header + 4, w); iconPutBE32(header + 8, h);
  bool ok = fwrite(header, 1, sizeof header, f) == sizeof header;
  for (size_t i = 0; ok && i < (size_t)w * h; i++) {
    uint8_t op[5] = {0xff, rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2], rgba[i * 4 + 3]};
    ok = fwrite(op, 1, 5, f) == 5;
  }
  static const uint8_t end[8] = {0,0,0,0,0,0,0,1};
  if (ok && fwrite(end, 1, 8, f) != 8) ok = false;
  if (fclose(f)) ok = false;
  return ok;
}
static bool iconExistingValid(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) return false;
  uint8_t head[24];
  size_t got = fread(head, 1, sizeof head, f);
  fclose(f);
  static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (got < 24 || memcmp(head, sig, 8)) return false;
  // The old generated icons were full-screen capture (304x171), plain white
  // wordmark (304x56) or wordmark without the rooster mask (304x75); regenerate
  // those once. Any other valid PNG (custom artwork) is kept untouched.
  uint32_t w = ((uint32_t)head[16] << 24) | ((uint32_t)head[17] << 16) | ((uint32_t)head[18] << 8) | head[19];
  uint32_t h = ((uint32_t)head[20] << 24) | ((uint32_t)head[21] << 16) | ((uint32_t)head[22] << 8) | head[23];
  if (memcmp(head + 12, "IHDR", 4) != 0) return true;
  if (w == 304 && (h == 171 || h == 56 || h == 75)) return false;
  return true;
}
static void a30IconEnsure() {
  char cwd[PATH_MAX];
  if (!getcwd(cwd, sizeof cwd)) return;
  const char* base = strrchr(cwd, '/');
  base = (base && base[1]) ? base + 1 : cwd;
  char folder[256];
  snprintf(folder, sizeof folder, "%s", base);
  char imgs[PATH_MAX + 16];
  snprintf(imgs, sizeof imgs, "%s/../Imgs", cwd);
  char png[PATH_MAX + 300], qoi[PATH_MAX + 300];
  snprintf(png, sizeof png, "%s/%s.png", imgs, folder);
  snprintf(qoi, sizeof qoi, "%s/%s.qoi", imgs, folder);
  if (iconExistingValid(png)) return;                 // never overwrite existing art
  int sw = 0, sh = 0;
  std::vector<uint8_t> rgba;
  // Isolate the HOTLINE MIAMI title wordmark: the title screen logo is the
  // sprTitle sprite frame 0 (351x65, transparent RGBA) in the loaded atlas.
  int si = -1;
  for (int i = 0; i < N_sprite; i++) if (!strcmp(NAMES_sprite[i], "sprTitle")) { si = i; break; }
  bool grabbed = false;
  if (si >= 0 && !sprites[si].f.empty()) {
    const Frame& fr = sprites[si].f[0];
    if (fr.w > 0 && fr.h > 0) grabbed = gfxGlesGrabPicture(fr.pix, fr.w, fr.h, rgba, sw, sh);
  }
  if (!grabbed && (!gfxGlesGrabScreen(rgba, sw, sh) || sw <= 0 || sh <= 0)) {
    a30Log("icon: could not read the title wordmark\n"); return;
  }
  // Compose the title-screen logo look from the white alpha mask:
  //  - teal/cyan vertical gradient fill (sampled from the title screen)
  //  - magenta drop shadow offset (-2, +2), like the in-game logo
  // A 2 px transparent margin lets the tilt and shadow fit.
  unsigned cw0 = (unsigned)sw + 4, ch0 = (unsigned)sh + 4;
  std::vector<uint8_t> comp((size_t)cw0 * ch0 * 4, 0);
  auto blendAt = [&](unsigned x, unsigned y, unsigned r, unsigned g, unsigned b, unsigned a) {
    if (x >= cw0 || y >= ch0 || !a) return;
    uint8_t* o = &comp[((size_t)y * cw0 + x) * 4];
    if (a == 255 || o[3] == 0) { o[0] = (uint8_t)r; o[1] = (uint8_t)g; o[2] = (uint8_t)b; o[3] = (uint8_t)a; }
  };
  // shadow first (magenta, offset -2,+2 from fill at 2,2)
  for (unsigned y = 0; y < (unsigned)sh; y++) for (unsigned x = 0; x < (unsigned)sw; x++) {
    unsigned a = rgba[((size_t)y * sw + x) * 4 + 3];
    if (a) blendAt(x, y + 4, 190, 10, 115, a);
  }
  // fill gradient: bright teal at top -> slightly deeper teal at bottom
  for (unsigned y = 0; y < (unsigned)sh; y++) {
    double t = sh > 1 ? (double)y / (double)(sh - 1) : 0.0;
    unsigned r = (unsigned)(60 + (24 - 60) * t + 0.5);
    unsigned g = (unsigned)(222 + (178 - 222) * t + 0.5);
    unsigned b = (unsigned)(212 + (170 - 212) * t + 0.5);
    for (unsigned x = 0; x < (unsigned)sw; x++) {
      unsigned a = rgba[((size_t)y * sw + x) * 4 + 3];
      if (a) blendAt(x + 2, y + 2, r, g, b, a);
    }
  }
  // Tilt counter-clockwise ~3.2 deg (as the title screen rotates the wordmark).
  const double ang = 3.2 * 3.14159265358979323846 / 180.0;
  const double cs = cos(ang), sn = sin(ang);
  const double cx0 = cw0 * 0.5, cy0 = ch0 * 0.5;
  double minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;
  const double corner[4][2] = {{0, 0}, {(double)cw0, 0}, {0, (double)ch0}, {(double)cw0, (double)ch0}};
  for (int i = 0; i < 4; i++) {
    double x = corner[i][0] - cx0, y = corner[i][1] - cy0;
    double X = x * cs + y * sn, Y = -x * sn + y * cs;
    if (X < minx) minx = X; if (X > maxx) maxx = X;
    if (Y < miny) miny = Y; if (Y > maxy) maxy = Y;
  }
  unsigned rw = (unsigned)(maxx - minx + 0.999), rh = (unsigned)(maxy - miny + 0.999);
  std::vector<uint8_t> rot((size_t)rw * rh * 4, 0);
  for (unsigned dy = 0; dy < rh; dy++) for (unsigned dx = 0; dx < rw; dx++) {
    double X = (dx + 0.5) + minx, Y = (dy + 0.5) + miny;
    double x = X * cs - Y * sn + cx0, y = X * sn + Y * cs + cy0;
    int sx = (int)floor(x), sy = (int)floor(y);
    if (sx < 0 || sy < 0 || sx >= (int)cw0 || sy >= (int)ch0) continue;
    const uint8_t* p = &comp[((size_t)sy * cw0 + sx) * 4];
    if (!p[3]) continue;
    uint8_t* o = &rot[((size_t)dy * rw + dx) * 4];
    o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
  }
  // Fit the tilted wordmark into a 304 px wide box preserving aspect.
  unsigned cw = rw, ch = rh;
  if (rw > 304 || rh > 304) {
    double s = 304.0 / (double)(rw > rh ? rw : rh);
    cw = (unsigned)(rw * s + 0.5); ch = (unsigned)(rh * s + 0.5);
    if (!cw) cw = 1; if (!ch) ch = 1;
  }
  std::vector<uint8_t> out((size_t)cw * ch * 4, 0);
  for (unsigned y = 0; y < ch; y++) {
    unsigned sy = (unsigned)((uint64_t)y * rh / ch);
    if (sy >= rh) sy = rh - 1;
    for (unsigned x = 0; x < cw; x++) {
      unsigned sx = (unsigned)((uint64_t)x * rw / cw);
      if (sx >= rw) sx = rw - 1;
      const uint8_t* p = &rot[((size_t)sy * rw + sx) * 4];
      uint8_t* o = &out[((size_t)y * cw + x) * 4];
      o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
    }
  }
  // Place the rooster mask (sprMasksBig frame 0, the first selectable mask)
  // centered beneath the HOTLINE MIAMI letters, scaled 2x nearest-neighbour.
  int mi = -1;
  for (int i = 0; i < N_sprite; i++) if (!strcmp(NAMES_sprite[i], "sprMasksBig")) { mi = i; break; }
  std::vector<uint8_t> mask;
  const unsigned mScale = 2, gap = 8;
  unsigned mw2 = 0, mh2 = 0;
  if (mi >= 0 && !sprites[mi].f.empty()) {
    const Frame& mf = sprites[mi].f[0];
    std::vector<uint8_t> mr; int mw = 0, mh = 0;
    if (mf.w > 0 && mf.h > 0 && gfxGlesGrabPicture(mf.pix, mf.w, mf.h, mr, mw, mh)) {
      int x0 = mw, y0 = mh, x1 = -1, y1 = -1;
      for (int y = 0; y < mh; y++) for (int x = 0; x < mw; x++)
        if (mr[((size_t)y * mw + x) * 4 + 3]) {
          if (x < x0) x0 = x; if (x > x1) x1 = x;
          if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
      if (x1 >= x0 && y1 >= y0) {
        unsigned bw = (unsigned)(x1 - x0 + 1), bh = (unsigned)(y1 - y0 + 1);
        mw2 = bw * mScale; mh2 = bh * mScale;
        mask.assign((size_t)mw2 * mh2 * 4, 0);
        for (unsigned y = 0; y < mh2; y++) for (unsigned x = 0; x < mw2; x++) {
          const uint8_t* p = &mr[((size_t)(y / mScale + (unsigned)y0) * mw + (x / mScale + (unsigned)x0)) * 4];
          uint8_t* o = &mask[((size_t)y * mw2 + x) * 4];
          o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
        }
      }
    }
  }
  if (mw2 && mh2) {
    unsigned ww = cw, wh = ch;
    unsigned fw = std::max(ww, mw2), fh = wh + gap + mh2;
    std::vector<uint8_t> fin((size_t)fw * fh * 4, 0);
    unsigned wx = (fw - ww) / 2, mx = (fw - mw2) / 2, my = wh + gap;
    for (unsigned y = 0; y < wh; y++)
      memcpy(&fin[((size_t)y * fw + wx) * 4], &out[(size_t)y * ww * 4], (size_t)ww * 4);
    for (unsigned y = 0; y < mh2; y++)
      memcpy(&fin[((size_t)(my + y) * fw + mx) * 4], &mask[(size_t)y * mw2 * 4], (size_t)mw2 * 4);
    out.swap(fin); cw = fw; ch = fh;
  }
  if (mkdir(imgs, 0777) < 0 && errno != EEXIST) {
    a30Log("icon: cannot create %s: %s\n", imgs, strerror(errno)); return;
  }
  bool pngOk = iconWritePng(png, cw, ch, out.data());
  bool qoiOk = iconWriteQoi(qoi, cw, ch, out.data());
  if (pngOk) a30Log("icon: wrote %s%s (%ux%u)\n", png, qoiOk ? " and .qoi" : "", cw, ch);
  else a30Log("icon: could not write %s\n", png);
}
#endif  // HM_A30_GLES

// Late-step policy: port of the PSP Pace (psp_main.cpp:88-99) — "when a step
// runs late the next picture is left out, so the game never slows down ...
// (never two pictures in a row)". paintScreen=false skips pixel fill only
// (gfx_soft.cpp:44), not draw-list building. The pause menu shows the last
// picture so there has to be one (controls.h:35; psp_main.cpp:191 resets the
// pace around rmPause) — handled by forcing a paint on rmPause enter/exit.
static bool paintPolicy(uint32_t lastStepUs) {
  static bool droppedLast;
  if (lastStepUs > 16700 && !droppedLast) { droppedLast = true; return false; }
  droppedLast = false;
  return true;
}

static void controls(Input& in) {   // port of psp_main.cpp:82-87 minus sceCtrl/scePowerTick
  A30Pad p; a30InputPoll(p);
  if (p.quit) quitFlag = true;
  unsigned k = p.buttons; int x = p.lx, y = p.ly;
  if (padEnd) { k = 0; x = y = 128; for (auto& q : pad) if (frameNo >= q.a && frameNo < q.b) { k |= q.k; x = q.x; y = q.y; } }   // psp_main.cpp:83
  static int was = -1; if (int now = padLayout * 2 + padAssist; was != now || was < 0) { schemeRead(was < 0); was = padLayout * 2 + padAssist; }   // psp_main.cpp:85
  padToInput(k, x, y, in);
  if (getenv("A30_TRACE") && frameNo < 8) a30Log("trace %d: controls done k=%x x=%d y=%d\n", frameNo, k, x, y);
}

static int play(const std::string& data) {
  if (!gfxA30Init()) return 1;
  a30AudioStart(data);
  a30InputInit();
  Input in;
  double next = SDL_GetTicks();
  uint32_t lastStep = 0;
  int lastRoom = -1;
  for (bool run = true; run && !quitFlag;) {
    for (SDL_Event e; SDL_PollEvent(&e);) {
      if (e.type == SDL_QUIT) run = false;
      // Keyboard events are deliberately NOT read into game input: spruce's
      // kernel keymap and the joystickinput virtual pad both report the same
      // physical buttons, and reading two paths double-fires every press
      // (DESIGN.md §3.5; device.md:102-109). Escape is the one exception and
      // only for the quit path: it is spruce's Menu key (device.md:55-56).
      // Device probe 2026-12-25: Menu fires both keyboard Escape and gamepad
      // b8 (a30InputPoll quit), so either path quits; b8 is primary.
      if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) quitFlag = true;
    }
    padActs();                       // psp_main.cpp:191 order: acts, then controls
    controls(in);
    if (quitFlag) break;
    bool paint = paintPolicy(lastStep);
    int room = (int)R.room;
    if (room != lastRoom) {
      if ((room >= 0 && room < N_room && strcmp(NAMES_room[room], "rmPause") == 0) ||
          (lastRoom >= 0 && lastRoom < N_room && strcmp(NAMES_room[lastRoom], "rmPause") == 0)) paint = true;
      if (room >= 0 && room < N_room) a30Log("enter %s\n", NAMES_room[room]);
      lastRoom = room;
    }
    uint32_t t0 = nowUs();
    if (getenv("A30_TRACE") && frameNo < 8) a30Log("trace %d: before gameStep\n", frameNo);
    bool ok = gameStep(in);          // engine.cpp:576; false => END
    lastStep = nowUs() - t0;
    if (getenv("A30_TRACE") && frameNo < 8) a30Log("trace %d: after gameStep ok=%d logic=%u draw=%u paint=%d\n", frameNo, (int)ok, tLogic, tDraw, (int)paint);
    if (paint) presentA30();
#ifdef HM_A30_GLES
    // Title screen menu artwork: once the menu has drawn for ~1.5 s, capture
    // it to ../Imgs/<game folder>.png/.qoi (JSR/RCR pattern; once if missing).
    {
      static int menuFrames; static bool iconDone;
      if (!iconDone && room >= 0 && room < N_room && !strcmp(NAMES_room[room], "rmMenu")) {
        if (++menuFrames >= 90) { iconDone = true; a30IconEnsure(); }
      }
    }
#endif
    if (getenv("A30_TRACE") && frameNo < 8) a30Log("trace %d: after present\n", frameNo);
    saveCheck();
    if (getenv("A30_TRACE") && frameNo < 8) a30Log("trace %d: after saveCheck\n", frameNo);
    if (frameNo % 600 == 0) {
#ifdef HM_A30_GLES
      a30Log("step %d %s: logic %d us, draw %d us, gl draws %u tris %u\n", frameNo, lastRoom >= 0 && lastRoom < N_room ? NAMES_room[lastRoom] : "?", tLogic, tDraw, gfxGlesDraws, gfxGlesTris);
#else
      a30Log("step %d %s: logic %d us, draw %d us\n", frameNo, lastRoom >= 0 && lastRoom < N_room ? NAMES_room[lastRoom] : "?", tLogic, tDraw);
#endif
    }
    next += 1000.0 / 60; double now = SDL_GetTicks();   // fixed 60 Hz step (tests/hm.cpp:77)
    if (next > now) SDL_Delay((unsigned)(next - now));
    else if (now - next > 200) next = now;
    if (!ok) run = false;
  }
  // exit, psp_main.cpp:193-198 order
  a30Log("left the game normally\n");
#ifdef HM_A30_GLES
  gfxGlesReport();
#endif
  saveFlushExit();
  a30AudioStop();
  a30AudioReport();
  a30Log("sound closed\n");
  SDL_GL_DeleteContext(glctx);
  SDL_DestroyWindow(window);
  return 0;
}
#endif  // HM_A30_SDL

// ---- replay bench: port of psp_main.cpp:119-148 (minus pictures/profiling/
// chain, which are test-only extras) with the hm.cpp:141-145 checksum loop.
// The .hmr carries the x86 host's checksums every 60 steps (replay.h:1-2), so
// "0 of N differ" IS the cross-platform determinism evidence (G0 baseline:
// spike/host/logs/replay_metro.log "12453 steps, 0 of 207 checksums differ").
static bool bench(const char* hmrPath, int maxSteps) {
  Replay r;
  if (!r.open(hmrPath)) { a30Log("%s is missing\n", hmrPath); return false; }
  Input in; uint32_t want;
  int bad = 0, checks = 0, firstBad = 0, steps = 0;
  paintScreen = false;   // checksums cover instances + RNG only (engine.cpp:598-601); pixels are irrelevant
  uint32_t begin = nowUs();
  while (r.next(in)) {
    if (quitFlag) break;
    if (maxSteps && r.n > maxSteps) break;
    if (!gameStep(in)) break;
    steps++;
    if (r.check(want)) { checks++; if (want != stateHash() && !bad++) firstBad = r.n; }
    if (r.n % 600 == 0) a30Log("step %d after %.1f s\n", r.n, (nowUs() - begin) / 1e6);
  }
  a30Log("replay: %d steps, %d of %d checksums differ\n", steps, bad, checks);   // hm.cpp:144 format (G0-comparable)
  a30Log("%d steps in %.1f s; %d of %d checksums differ%s\n", steps, (nowUs() - begin) / 1e6, bad, checks,
         bad ? "" : ": same as the recording");
  if (bad) a30Log("first difference at step %d\n", firstBad);
  return bad == 0;
}

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0);          // tests/hm.cpp:179
  signal(SIGINT, onSignal); signal(SIGTERM, onSignal);
  std::string data = "data"; const char* hmr = nullptr; int maxSteps = 0;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--bench" && i + 1 < argc) hmr = argv[++i];
    else if (a == "--max-steps" && i + 1 < argc) maxSteps = atoi(argv[++i]);
    else data = a;
  }
  logOpen();
  a30Log("hotel starting: data=%s bench=%s maxSteps=%d sdl=%s\n", data.c_str(), hmr ? hmr : "-", maxSteps,
#ifdef HM_A30_SDL
         "yes"
#else
         "no"
#endif
  );
#if defined(HM_A30_SDL) && defined(HM_A30_GLES)
  if (!hmr && !a30DataReady(".")) {
    if (!gfxA30Init()) { a30Log("A30: GL/window init failed for first-run setup\n"); logClose(); return 1; }
    std::string src = a30FindFirstRunAssets(".");
    if (src.empty()) {
      bootSetMaskPreviews({});
      std::string msg = "No game assets were found. Put the HotlineMiami.gmx source folder or the PSP release zip (HotlineMiami-PSP-v*.zip) in the Hotline Miami folder, or prepare data/ on a PC with prep.sh.";
      a30Log("first-run setup: %s\n", msg.c_str());
      bootFailScreen(msg);
      bootWaitButton();
      logClose();
      return 1;
    }
    a30Log("first-run setup: source=%s\n", src.c_str());
    std::vector<A30MaskPreview> masks;
    if (!a30LoadMaskPreviews(src, NAMES_sprite, N_sprite, masks)) masks.clear();
    a30Log("first-run collage: %d mask sprites\n", (int)masks.size());
    bootSetMaskPreviews(masks);
    BootExtractUi ui;
    ui.update("Looking for game assets", 2, src.c_str());
    A30ExtractResult er = a30RunFirstRunExtract(".", src, &ui);
    if (!er.ok) {
      a30Log("first-run setup failed: %s\n", er.error.c_str());
      bootFailScreen(er.error);
      bootWaitButton();
      logClose();
      return 1;
    }
    a30Log("first-run setup complete: %s\n", er.sourceName.c_str());
    if (!a30DataReady(".")) {
      std::string msg = "Prepared data did not validate after extraction.";
      a30Log("first-run setup: %s\n", msg.c_str());
      bootFailScreen(msg);
      bootWaitButton();
      logClose();
      return 1;
    }
    // Let the 100% screen show briefly before the title loads.
    bootScreen("Prepared data installed", 100, er.sourceName.c_str());
    SDL_Delay(200);
  }
#endif
  rt_clock = nowUs;                            // engine.h:25; feeds tLogic/tDraw (engine.cpp:575,596)
  rt_log = [](const char* w) { a30Log("[warn] step %d: %s\n", frameNo, w); };   // psp_main.cpp:169
  uint32_t t = nowUs();
  if (!loadPack(data.c_str())) {               // engine.cpp:21; the PSP's failure message is at psp_main.cpp:171
    a30Log("cannot load %s\n", data.c_str());
    a30Log("A file is missing, cut short or from another version.\n");
    logClose();
    return 1;
  }
  a30Log("loaded in %.1f s\n", (nowUs() - t) / 1e6);
#ifdef HM_A30_SDL
#ifdef HM_A30_GLES
  // The GLES2 backend creates its GL objects lazily (screen FBO, shaders,
  // atlas pages) the first time the game draws; gameStart() below runs room
  // Create events, so the window + GL context must exist BEFORE it. (The
  // gfx_soft build has no such need: it draws into a CPU buffer.)
  if (!hmr && !gfxA30Init()) { a30Log("A30: GL/window init failed\n"); logClose(); return 1; }
#endif
#endif
  smallMemory = false;   // 512 MB device (device.md:43); the PSP-1000 unpack-on-play path is not taken (engine.cpp:10, mixer.cpp:31)
  saving = (hmr == nullptr);
  if (saving) saveInit();
  files["steamoff"] = ""; files["skip"] = "";  // psp_main.cpp:180 (same in tests/hm.cpp:184)
  readPad();                                   // psp_main.cpp:178: before gameStart
  if (padEnd && access("unlock", F_OK) == 0)
    unlockAll(padEnd > 0 || access("letters", F_OK) == 0);   // psp_main.cpp:179 (scripted tests only)
  gameStart();                                 // engine.cpp:528
  if (hmr) { bool ok = bench(hmr, maxSteps); logClose(); return ok ? 0 : 1; }
#ifdef HM_A30_SDL
  return play(data);
#else
  a30Log("built without SDL (no HM_A30_SDL): play mode unavailable; use --bench\n");
  logClose();
  return 1;
#endif
}
