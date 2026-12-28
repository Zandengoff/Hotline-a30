// glow_test.cpp — backend-level credits-glow parity test (gfx.h beGlow* API).
// Runs a deterministic glow sequence like rmCredits does (sprSpread 96x96
// spots, 24 of them, one glow_step + one glow_draw per frame, tint, al 0.4)
// against either gfx_soft.cpp (host reference) or spike/gl/gfx_gles.cpp
// (Mesa EGL surfaceless, llvmpipe) and writes the 480x270 screen as PPM.
//
//   soft: g++ -O2 -std=c++17 -I<runtime> -I<gen> glow_test.cpp gfx_soft.cpp -o glow_soft
//   gles: g++ -O2 -std=c++17 -DHM_GLES_NO_SDL -I<runtime> -I<gen> -Ispike/gl -I<a30build>/include \
//             glow_test.cpp gfx_gles.cpp -o glow_gles -l:libEGL.so.1 -l:libGLESv2.so.2
//   run:  glow_<backend> <data-dir-with-pix.bin-or-gfx.bin> <out.ppm> [frames]
#include "gfx.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cstdarg>
#ifdef GLOW_GLES
#include <EGL/egl.h>
#include <GLES2/gl2.h>
extern bool gfxGlesCtxReady;      // defined in gfx_gles.cpp (HM_GLES_NO_SDL)
void a30Log(const char* f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); }
#endif
std::vector<Image> images;        // gfx_gles.cpp beMesh() references the engine's image table (unused here)

Target* tgt; int cx0, cy0, cx1 = CANVAS_W, cy1 = CANVAS_H, blend; bool fog; Px fogC; bool paintScreen = true;

int main(int argc, char** argv) {
  if (argc < 3) { fprintf(stderr, "usage: glow_test <datadir> <out.ppm> [frames]\n"); return 2; }
  int NFRAMES = argc > 3 ? atoi(argv[3]) : 90;
  int single = getenv("GLOW_SINGLE") ? 1 : 0;   // one unrotated spot at (240,135), frame 0, white
#ifdef GLOW_GLES
  EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  EGLint maj, min; if (!eglInitialize(dpy, &maj, &min)) { fprintf(stderr, "egl init failed\n"); return 1; }
  EGLint ca[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
  EGLConfig cfg; EGLint n = 0; eglChooseConfig(dpy, ca, &cfg, 1, &n);
  EGLint xa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
  EGLContext ctx = eglCreateContext(dpy, n ? cfg : nullptr, EGL_NO_CONTEXT, xa);
  if (!ctx || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) { fprintf(stderr, "egl ctx failed\n"); return 1; }
  gfxGlesCtxReady = true;
#endif
  if (!gfxLoad(argv[1])) { fprintf(stderr, "gfxLoad failed\n"); return 1; }
  Target* scr = beScreen();
  beBegin(); beAim(scr); tgt = scr; cx0 = 0; cy0 = 0; cx1 = CANVAS_W; cy1 = CANVAS_H; blend = 0; fog = false; paintScreen = true;
  beClear(0xff000000u);
  beGlowStart(nullptr);
  // deterministic pseudo-random spots (xorshift), like objSpread instances in rmCredits (480x270)
  unsigned rs = 0x12345678u;
  auto rnd = [&]() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; };
  struct Sp { float x, y, sx, sy, ang, scale; int frame; };
  Sp sp[24];
  for (int i = 0; i < 24; i++) {
    sp[i].x = (float)(rnd() % 48000) / 100.0f; sp[i].y = (float)(rnd() % 27000) / 100.0f;
    sp[i].sx = ((float)(rnd() % 1000) / 1000.0f - 0.5f) * 1.2f; sp[i].sy = ((float)(rnd() % 1000) / 1000.0f - 0.5f) * 1.2f;
    sp[i].ang = (float)(rnd() % 360); sp[i].scale = 1.0f + (float)(rnd() % 100) / 200.0f; sp[i].frame = rnd() % 29;
  }
  const int PIX0 = 17739619, FRAME = 96 * 96;      // sprSpread frame 0 (from meta.bin)
  for (int f = 0; f < NFRAMES; f++) {
    beGlowStep();
    if (single) {
      float ang = getenv("GLOW_ANG") ? (float)atof(getenv("GLOW_ANG")) : 0.f;
      float sc = getenv("GLOW_SCALE") ? (float)atof(getenv("GLOW_SCALE")) : 1.f;
      int fr = getenv("GLOW_FRAME") ? atoi(getenv("GLOW_FRAME")) : 0;
      beGlowSpot({ PIX0 + fr * FRAME, 96, 96, 48.f, 48.f, 240.f, 135.f, sc, ang, 0xffffff });
    } else
    for (int i = 0; i < 24; i++) {
      Sp& s = sp[i];
      s.x += s.sx; s.y += s.sy;
      if (s.x < 0 || s.x > 480) s.sx = -s.sx; if (s.y < 0 || s.y > 270) s.sy = -s.sy;
      s.frame = (s.frame + 1) % 29;
      Px col = (Px)(0xff0000 | (rnd() & 0xffff));
      beGlowSpot({ PIX0 + s.frame * FRAME, 96, 96, 48.f, 48.f, s.x, s.y, s.scale, s.ang, col });
    }
    unsigned v = rnd();
    Px tint = single ? (Px)0xffffff : (Px)(0xffffff ^ (v & 0x3f3f3f));
    const char* et = getenv("GLOW_TINT"); if (et && atoi(et) == 1) tint = 0xffffff;
    float al = 0.4f; const char* ea = getenv("GLOW_AL"); if (ea) al = (float)atof(ea);
    float m[6] = { 1, 0, 0, 0, 1, 0 };
    blend = 1; beGlowDraw(m, tint, al); blend = 0;   // game: draw_set_blend_mode(1); glow_draw(...); draw_set_blend_mode(0)
  }
  beEnd();
  beGlowStop();
  FILE* h = fopen(argv[2], "wb");
  if (!h) { perror(argv[2]); return 1; }
  fprintf(h, "P6\n%d %d\n255\n", CANVAS_W, CANVAS_H);
  const uint32_t* p = canvas();
  if (!p) { fprintf(stderr, "canvas null\n"); return 1; }
  for (int i = 0; i < CANVAS_W * CANVAS_H; i++) fwrite(p + i, 1, 3, h);
  fclose(h);
  printf("glow_test: %d frames -> %s\n", NFRAMES, argv[2]);
  return 0;
}
