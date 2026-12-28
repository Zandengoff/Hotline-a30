// host_gles_main.cpp — HOST (x86) test harness for the GLES2 backend
// (spike/gl/gfx_gles.cpp). Runs the real game runtime + generated code on
// Mesa EGL surfaceless (llvmpipe software GLES2), executing the same script
// subset tests/hm.cpp accepts (lines "<step> <cmd> [arg]": goto ROOM |
// shot NAME | info | end) and writing 480x270 PPMs from the GLES screen FBO
// (gfx_gles.cpp canvas() readback). The same script runs on the gfx_soft
// reference (upstream build/hm) so the two pictures can be compared
// (spike/gl/tools/cmp_ppm.py).
//
//   usage: host_gles <data-dir> <out-dir> <script>
//   (data-dir: meta.bin + rooms.bin + gfx.bin; pix.bin not needed)
//   run with EGL_PLATFORM=surfaceless (Mesa)
#include "engine.h"
#include "gfx.h"
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

extern bool gfxGlesCtxReady;      // HM_GLES_NO_SDL: set once an EGL context is current

void a30Log(const char* f, ...) {
  va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a);
}

static void shot(const std::string& path) {
  FILE* h = fopen(path.c_str(), "wb");
  if (!h) { perror(path.c_str()); return; }
  fprintf(h, "P6\n%d %d\n255\n", CANVAS_W, CANVAS_H);
  const uint32_t* p = canvas();
  if (!p) { fprintf(stderr, "canvas() returned null\n"); fclose(h); return; }
  for (int i = 0; i < CANVAS_W * CANVAS_H; i++) fwrite(p + i, 1, 3, h);
  fclose(h);
}

int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "usage: host_gles <data-dir> <out-dir> <script>\n"); return 2; }
  EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  EGLint maj, min;
  if (!eglInitialize(dpy, &maj, &min)) { fprintf(stderr, "eglInitialize failed\n"); return 1; }
  EGLint cfgAttribs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                          EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
  EGLConfig cfg; EGLint n = 0;
  eglChooseConfig(dpy, cfgAttribs, &cfg, 1, &n);
  EGLint ctxAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
  EGLContext ctx = eglCreateContext(dpy, n ? cfg : nullptr, EGL_NO_CONTEXT, ctxAttribs);
  if (!ctx || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
    fprintf(stderr, "EGL context failed: 0x%x\n", (unsigned)eglGetError());
    return 1;
  }
  gfxGlesCtxReady = true;
  const char* datadir = argv[1]; std::string outdir = argv[2]; const char* script = argv[3];
  if (!loadPack(datadir)) { fprintf(stderr, "loadPack(%s) failed\n", datadir); return 1; }
  smallMemory = false;
  files["steamoff"] = ""; files["skip"] = "";
  gameStart();
  std::ifstream f(script);
  std::string line; Input in; int jump = -1;
  while (std::getline(f, line)) {
    std::istringstream s(line); int at; std::string cmd, a;
    if (!(s >> at >> cmd)) continue;
    while (frameNo < at) {
      paintScreen = true;
      if (jump >= 0) { gotoRoom(jump); jump = -1; }
      if (!gameStep(in)) { printf("game ended at %d\n", frameNo); goto done; }
    }
    if (cmd == "goto") {
      s >> a; for (int i = 0; i < N_room; i++) if (a == NAMES_room[i]) jump = i;
    } else if (cmd == "shot") {
      s >> a; shot(outdir + "/" + a + ".ppm");
      printf("shot %s at step %d hash %08x room %s\n", a.c_str(), frameNo, stateHash(), NAMES_room[(int)R.room]);
    } else if (cmd == "info") {
      printf("step %d room %s hash %08x\n", frameNo, NAMES_room[(int)R.room], stateHash());
    } else if (cmd == "end") break;
  }
 done:
  printf("done step %d\n", frameNo);
  return 0;
}
