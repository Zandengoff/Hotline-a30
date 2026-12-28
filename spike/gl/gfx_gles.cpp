// gfx_gles.cpp — Mali-400 GLES2 backend for the Hotline Miami PSP-port runtime
// (upstream/hotline-psp/runtime/gfx.h). Replaces gfx_soft.cpp in hotel-a30;
// gfx.cpp (the GameMaker drawing API), the engine and the generated game code
// are reused unchanged. spike/gl/README.md documents the design.
//
// Conventions (important — see README "Orientation & coordinates"):
//   * Game space is y-down (0..H from the top). FBO rendering maps game y
//     directly to window y: NDC y = 2*y/H - 1, so game row 0 lands in
//     framebuffer row 0 = texture t=0. Every texture in this backend (atlas
//     pages uploaded top-row-first, surface FBOs, grabbed pictures) therefore
//     has row 0 = game top, and all sampling is plain uv (no flips anywhere).
//   * glScissor is in window coords, so the gfx clip rect (cx0,cy0,cx1,cy1)
//     is passed straight through: glScissor(cx0, cy0, cx1-cx0, cy1-cy0).
//   * Blend modes match gfx_soft.cpp put() exactly on all four channels with
//     one glBlendFunc each (see kBlend below); fog replaces rgb; texels with
//     alpha==0 are discarded for blend!=3 (soft's `skip`, GE's alpha test).
//
// Batching: beQuad/beTri append indexed vertices (4 verts + 6 indices per
// quad) to a CPU batch; a flush happens only when the texture, blend, fog,
// clip rect or target changes (or the buffer fills) — one glDrawElements per
// batch. Textures are the 1024x1024 atlas pages from spike/gl/export_gles.py
// (uploaded lazily on first use) + RGBA8 FBO textures for surfaces/screen.
#include "gfx.h"
#include <GLES2/gl2.h>
#include "gfx_atlas.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <string>
#include <vector>

void a30Log(const char* f, ...);          // a30_main.cpp (or the host harness)
#ifdef HM_GLES_NO_SDL
// host test harness (spike/gl/tools/host_gles_main.cpp): EGL context made
// current by the harness; it sets this flag before any drawing.
bool gfxGlesCtxReady = false;
static bool haveGLContext() { return gfxGlesCtxReady; }
#else
#include <SDL2/SDL.h>
static bool haveGLContext() { return SDL_GL_GetCurrentContext() != nullptr; }
#endif

// ---- exported to a30_main.cpp (present path + stats)
unsigned gfxGlesScreenTex();              // GL texture of the 480x270 screen FBO (row 0 = game top)
void gfxGlesReport();                     // one summary log line (counters)
unsigned gfxGlesDraws = 0, gfxGlesTris = 0;   // per-frame counters (reset in beBegin)

// ============================================================================
// GL objects
// ============================================================================
struct GTarget : Target { GLuint tex, fbo; unsigned char created; };
struct Page { GLuint tex; };
struct Own { int w, h; GLuint tex; std::vector<uint32_t> px; };
// Baked tile-layer chunks (Tex kind 4): a small padded RGBA texture holding
// merged tiles.  UVs 0..cw / 0..ch map to the inner rect; TILE_PAD texels on
// every side carry the neighbouring layer pixels (edge-clamped at the layer
// boundary), giving seamless bilinear filtering across chunk edges and
// absorbing Mali-400's fp24 interpolation overshoot.
static const int TILE_CHUNK = 128;       // inner chunk size in room pixels
static const int TILE_PAD = 2;           // replicated border texels
struct BakedChunk {
  int cx, cy, cw, ch;                    // inner rect relative to Mesh::bx/by
  GLuint tex = 0; std::vector<uint8_t> px;
};

static gfxatlas::Atlas atlas;
static std::vector<Page> pages;
static std::vector<Own*> own;             // own[-2 - pix]: pictures made by beGrab
static GTarget screenT;                   // beScreen() target; zero-init, filled lazily (static init order!)
static bool screenTInit = false;
static GTarget* curTarget = nullptr;

static bool glTried = false, glReady = false;
static GLuint progMain = 0, progDecay = 0, progSpot = 0, progGlowDraw = 0;
static GLint mPosScale, mUVScale, mTex, mFog, mFogColor, mDiscard;
static GLint dAcc, dBig, dPosScale2, dUVScale2;
static GLint sPosScale, sUVScale, sTex;
static GLint gPosScale, gUVScale, gTex, gTint;
static GLuint whiteTex = 0;
static GLuint vbo = 0, ibo = 0;
static const char* glRenderer = "";

struct Stats { unsigned pagesUp, pageBytes, surfaces, surfBytes, surfPeak, ownPics, grabs, glows, flushes; };
static Stats st;

// ============================================================================
// Batch state
// ============================================================================
struct GVert { float x, y, u, v; unsigned char r, g, b, a; };
struct BState {
  GLuint tex; float texW, texH; int ox, oy;
  int blend; bool fog; Px fogC; int cx0, cy0, cx1, cy1; bool discard;
  bool operator==(const BState& o) const {
    return tex == o.tex && texW == o.texW && texH == o.texH && ox == o.ox && oy == o.oy && blend == o.blend &&
           fog == o.fog && fogC == o.fogC && cx0 == o.cx0 && cy0 == o.cy0 && cx1 == o.cx1 && cy1 == o.cy1 && discard == o.discard;
  }
  bool operator!=(const BState& o) const { return !(*this == o); }
};
static const int MAXV = 6144;             // vertices per batch (1024 quads + triangles)
static std::vector<GVert> vb;
static std::vector<uint16_t> ib;
static BState cur;                        // state of the vertices currently in vb/ib
static bool curValid = false;

// ============================================================================
// Shaders
// ============================================================================
static const char* VS_MAIN =
  "attribute vec2 aPos;\n"
  "attribute vec2 aUV;\n"
  "attribute vec4 aColor;\n"
  "uniform vec2 uPosScale;\n"
  "uniform vec2 uUVScale;\n"
  "varying vec2 vUV;\n"
  "varying vec4 vColor;\n"
  "void main() {\n"
  "  vUV = aUV * uUVScale;\n"
  "  vColor = aColor;\n"
  "  gl_Position = vec4(aPos * uPosScale - 1.0, 0.0, 1.0);\n"
  "}\n";
static const char* FS_MAIN =
  "precision mediump float;\n"
  "varying vec2 vUV;\n"
  "varying vec4 vColor;\n"
  "uniform sampler2D uTex;\n"
  "uniform vec3 uFogColor;\n"
  "uniform float uFog;\n"
  "uniform float uDiscard;\n"
  "void main() {\n"
  "  vec4 t = texture2D(uTex, vUV);\n"
  "  if (uDiscard > 0.5 && t.a == 0.0) discard;\n"        // soft: texel alpha 0 skipped for blend != 3
  "  vec3 rgb;\n"
  "  if (uFog > 0.5) rgb = uFogColor;\n"
  "  else rgb = t.rgb * vColor.rgb;\n"
  "  gl_FragColor = vec4(rgb, t.a * vColor.a);\n"
  "}\n";

// full-screen pass shaders (positions in NDC, uv 0..1)
static const char* VS_FULL =
  "attribute vec2 aPos;\n"
  "varying vec2 vUV;\n"
  "void main() { vUV = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
static const char* FS_DECAY =
  "precision mediump float;\n"
  "varying vec2 vUV;\n"
  "uniform sampler2D uAcc;\n"
  "uniform sampler2D uBig;\n"
  "void main() {\n"
  "  vec4 a = texture2D(uAcc, vUV);\n"
  "  vec4 b = texture2D(uBig, vUV);\n"
  "  float k = b.a * 0.998;\n"
  "  gl_FragColor = vec4(a.rgb * (1.0 - k) + b.rgb * k, a.a * (1.0 - k) + k * k);\n"   // soft glowStep decay
  "}\n";

// glow spots: alpha of the spot picture, colour from the vertex
static const char* VS_SPOT =
  "attribute vec2 aPos;\n"
  "attribute vec2 aUV;\n"
  "attribute vec4 aColor;\n"
  "uniform vec2 uPosScale;\n"
  "uniform vec2 uUVScale;\n"
  "varying vec2 vUV;\n"
  "varying vec4 vColor;\n"
  "void main() {\n"
  "  vUV = aUV * uUVScale;\n"
  "  vColor = aColor;\n"
  "  gl_Position = vec4(aPos * uPosScale - 1.0, 0.0, 1.0);\n"
  "}\n";
static const char* FS_SPOT =
  "precision mediump float;\n"
  "varying vec2 vUV;\n"
  "varying vec4 vColor;\n"
  "uniform sampler2D uTex;\n"
  "void main() { gl_FragColor = vec4(vColor.rgb, texture2D(uTex, vUV).a); }\n";

// glow draw: additive rgb of the accumulated layer * tint, alpha untouched
static const char* VS_GDRAW =
  "attribute vec2 aPos;\n"
  "attribute vec2 aUV;\n"
  "uniform vec2 uPosScale;\n"
  "uniform vec2 uUVScale;\n"
  "varying vec2 vUV;\n"
  "void main() {\n"
  "  vUV = aUV * uUVScale;\n"
  "  gl_Position = vec4(aPos * uPosScale - 1.0, 0.0, 1.0);\n"
  "}\n";
static const char* FS_GDRAW =
  "precision mediump float;\n"
  "varying vec2 vUV;\n"
  "uniform sampler2D uTex;\n"
  "uniform vec3 uTint;\n"
  "void main() {\n"
  "  vec4 s = texture2D(uTex, vUV);\n"
  "  vec3 c = s.rgb * s.a * uTint;\n"                  // soft: p[j] * t[j] * (p[3]/255 * al)
  "  gl_FragColor = vec4(c, 0.0);\n"                   // alpha 0 + blend (ONE,ONE) leaves dst alpha unchanged
  "}\n";

static GLuint compileOne(GLenum type, const char* src, const char* what) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char lg[512]; glGetShaderInfoLog(s, sizeof lg, nullptr, lg); a30Log("gfx_gles: %s shader compile FAILED: %s\n", what, lg); }
  return s;
}
static GLuint makeProg(const char* vs, const char* fs, const char* name, bool attrs3) {
  GLuint p = glCreateProgram();
  glAttachShader(p, compileOne(GL_VERTEX_SHADER, vs, name));
  glAttachShader(p, compileOne(GL_FRAGMENT_SHADER, fs, name));
  if (attrs3) {
    glBindAttribLocation(p, 0, "aPos"); glBindAttribLocation(p, 1, "aUV"); glBindAttribLocation(p, 2, "aColor");
  } else {
    glBindAttribLocation(p, 0, "aPos"); glBindAttribLocation(p, 1, "aUV");
  }
  glLinkProgram(p);
  GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { char lg[512]; glGetProgramInfoLog(p, sizeof lg, nullptr, lg); a30Log("gfx_gles: %s program link FAILED: %s\n", name, lg); return 0; }
  return p;
}

// ============================================================================
// GL init (lazy: the first call after a GL context exists)
// ============================================================================
static bool ensureGL() {
  if (glReady) return true;
  if (glTried) return false;
  if (!haveGLContext()) {                     // no context yet: headless/bench mode -> drawing is a no-op
    static bool warned;
    if (!warned) { warned = true; a30Log("gfx_gles: no GL context yet (drawing deferred)\n"); }
    return false;
  }
  glTried = true;
  if (!atlas.loaded()) { a30Log("gfx_gles: atlas not loaded\n"); return false; }
  glRenderer = (const char*)glGetString(GL_RENDERER);
  GLint maxTex = 0; glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
  a30Log("gfx_gles: %s / %s, max texture %d, atlas %u pages %u pics\n",
         (const char*)glGetString(GL_VERSION), glRenderer ? glRenderer : "?", (int)maxTex, atlas.nPages, atlas.nPics);
  progMain = makeProg(VS_MAIN, FS_MAIN, "main", true);
  progDecay = makeProg(VS_FULL, FS_DECAY, "decay", false);
  progSpot = makeProg(VS_SPOT, FS_SPOT, "spot", true);
  progGlowDraw = makeProg(VS_GDRAW, FS_GDRAW, "glowdraw", false);
  if (!progMain || !progDecay || !progSpot || !progGlowDraw) { a30Log("gfx_gles: shader setup failed\n"); return false; }
  mPosScale = glGetUniformLocation(progMain, "uPosScale"); mUVScale = glGetUniformLocation(progMain, "uUVScale");
  mTex = glGetUniformLocation(progMain, "uTex"); mFog = glGetUniformLocation(progMain, "uFog");
  mFogColor = glGetUniformLocation(progMain, "uFogColor"); mDiscard = glGetUniformLocation(progMain, "uDiscard");
  dAcc = glGetUniformLocation(progDecay, "uAcc"); dBig = glGetUniformLocation(progDecay, "uBig");
  dPosScale2 = glGetUniformLocation(progDecay, "uPosScale"); dUVScale2 = glGetUniformLocation(progDecay, "uUVScale");
  sPosScale = glGetUniformLocation(progSpot, "uPosScale"); sUVScale = glGetUniformLocation(progSpot, "uUVScale"); sTex = glGetUniformLocation(progSpot, "uTex");
  gPosScale = glGetUniformLocation(progGlowDraw, "uPosScale"); gUVScale = glGetUniformLocation(progGlowDraw, "uUVScale");
  gTex = glGetUniformLocation(progGlowDraw, "uTex"); gTint = glGetUniformLocation(progGlowDraw, "uTint");
  // 1x1 white texture: untextured quads sample it (same shader for both)
  static const unsigned char wpx[4] = { 255, 255, 255, 255 };
  glGenTextures(1, &whiteTex); glBindTexture(GL_TEXTURE_2D, whiteTex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, wpx);
  glGenBuffers(1, &vbo); glGenBuffers(1, &ibo);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_DITHER);
  glEnable(GL_SCISSOR_TEST);
  vb.reserve(MAXV); ib.reserve(MAXV * 2);
  glReady = true;
  a30Log("gfx_gles: backend ready\n");
  return true;
}

static void bindMainAttribs() {
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (const void*)offsetof(GVert, x));
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (const void*)offsetof(GVert, u));
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GVert), (const void*)offsetof(GVert, r));
}

// ============================================================================
// Targets (screen FBO + surfaces)
// ============================================================================
static bool ensureTarget(GTarget* g) {
  if (!g) return false;
  if (g->created) return true;
  if (!ensureGL()) return false;
  g->created = 1;
  glGenTextures(1, &g->tex);
  glBindTexture(GL_TEXTURE_2D, g->tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, g->w, g->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glGenFramebuffers(1, &g->fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->tex, 0);
  GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  if (status != GL_FRAMEBUFFER_COMPLETE) {
    a30Log("gfx_gles: FBO %dx%d INCOMPLETE (0x%x)\n", g->w, g->h, (unsigned)status);
    return false;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (g != &screenT) {
    st.surfaces++; st.surfBytes += (unsigned)g->w * (unsigned)g->h * 4;
    if (st.surfBytes > st.surfPeak) st.surfPeak = st.surfBytes;
    if (st.surfaces <= 12 || (unsigned)g->w * (unsigned)g->h > 300000)
      a30Log("gfx_gles: surface %dx%d FBO (total %u surfaces, %.1f MB)\n", g->w, g->h, st.surfaces, st.surfBytes / 1e6);
  }
  return true;
}
static void bindTarget(GTarget* g) {
  glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
  glViewport(0, 0, g->w, g->h);
}

// ============================================================================
// Atlas page upload (lazy) + texture resolution
// ============================================================================
static bool ensurePage(uint32_t p) {
  if (p >= pages.size()) return false;
  if (pages[p].tex) return true;
  if (!ensureGL()) return false;
  const gfxatlas::PageRec& r = atlas.pages[p];
  GLuint t = 0;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  if (r.fmt == 0)
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, atlas.pageData(p));
  else
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, atlas.pageData(p));
  pages[p].tex = t;
  st.pagesUp++; st.pageBytes += r.dataSize;
  a30Log("gfx_gles: page %u uploaded (%ux%u fmt %d, %u KB) -> %u pages, %.1f MB so far\n",
         p, r.w, r.h, (int)r.fmt, r.dataSize / 1024, st.pagesUp, st.pageBytes / 1e6);
  return true;
}
static bool ensureOwn(Own* o) {
  if (o->tex) return true;
  if (!ensureGL()) return false;
  glGenTextures(1, &o->tex);
  glBindTexture(GL_TEXTURE_2D, o->tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, o->w, o->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, o->px.data());
  st.ownPics++;
  return true;
}

struct TBind { GLuint tex; float tw, th; int ox, oy; bool ok; };
static TBind resolveTex(const Tex& t) {
  TBind b = { whiteTex, 1.f, 1.f, 0, 0, true };
  if (!t.p) return b;                                   // untextured: white 1x1
  if (t.kind == 1) {                                    // atlas picture
    const gfxatlas::PicRec* r = (const gfxatlas::PicRec*)t.p;
    if (!ensurePage(r->page)) { b.ok = false; return b; }
    const gfxatlas::PageRec& g = atlas.pages[r->page];
    b.tex = pages[r->page].tex; b.tw = (float)g.w; b.th = (float)g.h; b.ox = r->x; b.oy = r->y;
    return b;
  }
  if (t.kind == 2) {                                    // surface target
    GTarget* g = (GTarget*)t.p;
    if (!ensureTarget(g)) { b.ok = false; return b; }
    b.tex = g->tex; b.tw = (float)g->w; b.th = (float)g->h;
    return b;
  }
  if (t.kind == 3) {                                    // grabbed picture
    Own* o = (Own*)t.p;
    if (!ensureOwn(o)) { b.ok = false; return b; }
    b.tex = o->tex; b.tw = (float)o->w; b.th = (float)o->h;
    return b;
  }
  if (t.kind == 4) {                                    // baked tile chunk
    const BakedChunk* c = (const BakedChunk*)t.p;
    if (!c || !c->tex) { b.ok = false; return b; }
    b.tex = c->tex; b.tw = (float)(c->cw + 2 * TILE_PAD); b.th = (float)(c->ch + 2 * TILE_PAD);
    b.ox = TILE_PAD; b.oy = TILE_PAD;
    return b;
  }
  b.ok = false;
  return b;
}

// ============================================================================
// Batching
// ============================================================================
static void flush() {
  if (ib.empty()) return;
  GTarget* g = curTarget;
  if (!glReady || !g || !curValid) { vb.clear(); ib.clear(); return; }
  if (!g->created && !ensureTarget(g)) { vb.clear(); ib.clear(); return; }
  bindTarget(g);
  glUseProgram(progMain);
  glUniform2f(mPosScale, 2.0f / (float)g->w, 2.0f / (float)g->h);
  glUniform2f(mUVScale, 1.0f / cur.texW, 1.0f / cur.texH);
  glUniform1i(mTex, 0);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, cur.tex);
  glUniform1f(mFog, cur.fog ? 1.f : 0.f);
  glUniform3f(mFogColor, (float)(cur.fogC & 255) * (1.f / 255.f), (float)((cur.fogC >> 8) & 255) * (1.f / 255.f), (float)((cur.fogC >> 16) & 255) * (1.f / 255.f));
  glUniform1f(mDiscard, cur.discard ? 1.f : 0.f);
  switch (cur.blend) {
    case 1: glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
    case 2: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_COLOR); break;
    case 3: glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR); break;
    default: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
  }
  glEnable(GL_BLEND);
  int sw = cur.cx1 - cur.cx0, sh = cur.cy1 - cur.cy0;
  glScissor(cur.cx0, cur.cy0, sw > 0 ? sw : 0, sh > 0 ? sh : 0);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(vb.size() * sizeof(GVert)), vb.data(), GL_DYNAMIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ib.size() * sizeof(uint16_t)), ib.data(), GL_DYNAMIC_DRAW);
  bindMainAttribs();
  glDrawElements(GL_TRIANGLES, (GLsizei)ib.size(), GL_UNSIGNED_SHORT, (const void*)0);
  gfxGlesDraws++; gfxGlesTris += (unsigned)(ib.size() / 3); st.flushes++;
  vb.clear(); ib.clear();
}

static inline unsigned char q8(float v) { return (unsigned char)(v <= 0 ? 0 : v >= 255 ? 255 : (int)(v + 0.5f)); }
static inline unsigned char qA(float a) { return (unsigned char)(a <= 0 ? 0 : a >= 1 ? 255 : (int)(a * 255.f + 0.5f)); }
// Emit 4 vertices (already in target space, uv in texture pixels relative to
// the Tex) with the texture t, under the current gfx state globals.
static void emitQuad(const V* v, const Tex& t) {
  if (!paintScreen && curTarget == &screenT) return;
  if (!curTarget) return;
  if (!glReady && !ensureGL()) return;
  TBind b = resolveTex(t);
  if (!b.ok) return;
  BState want;
  want.tex = b.tex; want.texW = b.tw; want.texH = b.th; want.ox = b.ox; want.oy = b.oy;
  want.blend = blend; want.fog = fog; want.fogC = fogC;
  want.cx0 = cx0; want.cy0 = cy0; want.cx1 = cx1; want.cy1 = cy1;
  want.discard = (t.p != nullptr) && (blend != 3);
  if (!curValid || want != cur) { flush(); cur = want; curValid = true; }
  if ((int)vb.size() + 4 > MAXV) { flush(); cur = want; curValid = true; }
  unsigned base = (unsigned)vb.size();
  for (int i = 0; i < 4; i++) {
    GVert o;
    o.x = v[i].x; o.y = v[i].y;
    o.u = (float)b.ox + v[i].u;
    o.v = (float)b.oy + v[i].v;
    o.r = q8(v[i].r); o.g = q8(v[i].g); o.b = q8(v[i].b); o.a = qA(v[i].a);
    vb.push_back(o);
  }
  ib.push_back((uint16_t)base); ib.push_back((uint16_t)(base + 1)); ib.push_back((uint16_t)(base + 2));
  ib.push_back((uint16_t)base); ib.push_back((uint16_t)(base + 2)); ib.push_back((uint16_t)(base + 3));
}
static void emitTri(const V& a, const V& b, const V& c, const Tex& t) {
  if (!paintScreen && curTarget == &screenT) return;
  if (!curTarget) return;
  if (!glReady && !ensureGL()) return;
  TBind tb = resolveTex(t);
  if (!tb.ok) return;
  BState want;
  want.tex = tb.tex; want.texW = tb.tw; want.texH = tb.th; want.ox = tb.ox; want.oy = tb.oy;
  want.blend = blend; want.fog = fog; want.fogC = fogC;
  want.cx0 = cx0; want.cy0 = cy0; want.cx1 = cx1; want.cy1 = cy1;
  want.discard = (t.p != nullptr) && (blend != 3);
  if (!curValid || want != cur) { flush(); cur = want; curValid = true; }
  if ((int)vb.size() + 3 > MAXV) { flush(); cur = want; curValid = true; }
  unsigned base = (unsigned)vb.size();
  const V* v[3] = { &a, &b, &c };
  for (int i = 0; i < 3; i++) {
    GVert o;
    o.x = v[i]->x; o.y = v[i]->y;
    o.u = (float)tb.ox + v[i]->u;
    o.v = (float)tb.oy + v[i]->v;
    o.r = q8(v[i]->r); o.g = q8(v[i]->g); o.b = q8(v[i]->b); o.a = qA(v[i]->a);
    vb.push_back(o);
  }
  ib.push_back((uint16_t)base); ib.push_back((uint16_t)(base + 1)); ib.push_back((uint16_t)(base + 2));
}

// ============================================================================
// gfx.h backend API
// ============================================================================
bool gfxLoad(const std::string& dir) {
  std::string p = dir + "/gfx.bin";
  if (!atlas.load(p.c_str())) { a30Log("gfx_gles: cannot read %s (run spike/gl/export_gles.py)\n", p.c_str()); return false; }
  pages.assign(atlas.nPages, Page{ 0 });
  a30Log("gfx_gles: atlas %s: %u pages, %u pics, %.1f MB\n", p.c_str(), atlas.nPages, atlas.nPics, atlas.size / 1e6);
  return true;
}
// Debug/test readback of the 480x270 screen FBO (row 0 = game top, opaque
// alpha): used by the host harness screenshots. Not on the per-frame path.
const uint32_t* canvas() {
  static std::vector<uint32_t> fb;
  if (!ensureGL()) return nullptr;
  flush();
  if (!ensureTarget(&screenT)) return nullptr;
  fb.resize((size_t)CANVAS_W * CANVAS_H);
  glBindFramebuffer(GL_FRAMEBUFFER, screenT.fbo);
  glReadPixels(0, 0, CANVAS_W, CANVAS_H, GL_RGBA, GL_UNSIGNED_BYTE, fb.data());
  for (auto& p : fb) p |= 0xff000000u;
  curValid = false;
  return fb.data();
}
int gfxGiveBack() { return 0; }

Target* beScreen() {
  if (!screenTInit) { screenT.w = CANVAS_W; screenT.h = CANVAS_H; screenT.tex = 0; screenT.fbo = 0; screenT.created = 0; screenTInit = true; }
  return &screenT;
}
Target* beCreate(int w, int h) {
  if (w < 1) w = 1; if (h < 1) h = 1;
  GTarget* g = new GTarget();
  g->w = w; g->h = h; g->tex = 0; g->fbo = 0; g->created = 0;
  return g;
}
void beFree(Target* t) {
  if (!t) return;
  GTarget* g = (GTarget*)t;
  if (g == curTarget) { flush(); curTarget = nullptr; curValid = false; }
  if (g->created) {
    flush();                                       // a pending batch may still sample g->tex
    if (g->tex) glDeleteTextures(1, &g->tex);
    if (g->fbo) glDeleteFramebuffers(1, &g->fbo);
    if (g != &screenT) { st.surfaces--; st.surfBytes -= (unsigned)g->w * (unsigned)g->h * 4; }
  }
  delete g;
}
void beAim(Target* t) {
  if (!t) return;
  GTarget* g = (GTarget*)t;
  if (g == curTarget) return;
  flush();
  curTarget = g;
  curValid = false;
}
void beClear(Px c) {
  GTarget* g = curTarget;
  if (!g) return;
  if (g == &screenT && !paintScreen) return;      // skipped picture: keep the previous frame
  if (!ensureGL()) return;
  flush();
  if (!ensureTarget(g)) return;
  bindTarget(g);
  glScissor(0, 0, g->w, g->h);
  glClearColor(((c) & 255) * (1.f / 255.f), ((c >> 8) & 255) * (1.f / 255.f), ((c >> 16) & 255) * (1.f / 255.f), ((c >> 24) & 255) * (1.f / 255.f));
  glClear(GL_COLOR_BUFFER_BIT);
}
Tex bePicture(int pix, int w, int h) {
  Tex t; t.w = w; t.h = h; t.p = nullptr; t.kind = 0;
  if (pix >= 0) {
    const gfxatlas::PicRec* r = atlas.find(pix);
    if (r) { t.p = r; t.kind = 1; }
    else { static int warned; if (warned++ < 5) a30Log("gfx_gles: pix %d not in atlas\n", pix); }
    return t;
  }
  if (pix < -1) {
    int idx = -2 - pix;
    if (idx >= 0 && idx < (int)own.size() && own[idx]) { t.p = own[idx]; t.kind = 3; }
  }
  return t;
}
Tex beSurface(Target* s) {
  Tex t; t.w = s ? s->w : 0; t.h = s ? s->h : 0; t.p = s; t.kind = s ? 2 : 0;
  return t;
}
void beTri(const V& a, const V& b, const V& c, const Tex& t) { emitTri(a, b, c, t); }
void beQuad(const V& a, const V& b, const V& c, const V& d, const Tex& t) {
  V v[4] = { a, b, c, d };
  emitQuad(v, t);
}
void beSame(const Tex& t, const float* xy, const Px* c, int n) {
  for (; n--; xy += 8, c++) {
    V v[4];
    for (int i = 0; i < 4; i++)
      v[i] = { xy[i * 2], xy[i * 2 + 1], (i == 1 || i == 2) ? (float)t.w : 0.f, i > 1 ? (float)t.h : 0.f,
               (float)(*c & 255), (float)((*c >> 8) & 255), (float)((*c >> 16) & 255), 1.f };
    emitQuad(v, t);
  }
}
void beBegin() {
  gfxGlesDraws = 0; gfxGlesTris = 0;
  ensureGL();
  vb.clear(); ib.clear(); curValid = false;
}
void beEnd() { flush(); }

int beGrab(Target* s, int x, int y, int w, int h) {
  if (!ensureGL() || !s || w <= 0 || h <= 0) return -1;
  GTarget* g = (GTarget*)s;
  flush();
  if (!ensureTarget(g)) return -1;
  Own* o = new Own();
  o->w = w; o->h = h; o->tex = 0;
  o->px.resize((size_t)w * h);
  glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
  glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, o->px.data());
  if (g == &screenT) for (auto& p : o->px) p |= 0xff000000u;   // screen grabs are opaque (soft beEnd / ge:565)
  own.push_back(o);
  st.grabs++;
  return -1 - (int)own.size();                    // first picture is -2 (same numbering as gfx_soft)
}
void beDrop(int pix) {
  if (pix > -2) return;
  int idx = -2 - pix;
  if (idx < 0 || idx >= (int)own.size()) return;
  Own* o = own[idx];
  if (!o) return;
  if (o->tex) glDeleteTextures(1, &o->tex);
  delete o; own[idx] = nullptr;
}

// ---- meshes: beQuads (static runs of walls/furniture) and beMesh (tile layers)
struct MQuad { float x[4], y[4], u[4], v[4]; float r, g, b, a; float minx, miny, maxx, maxy; Tex t; };
struct Mesh { std::vector<MQuad> q; bool tiles = false; int bx = 0, by = 0; std::vector<BakedChunk> chunks; };

Mesh* beQuads(const std::vector<Quad>& in) {
  if (in.empty()) return nullptr;
  Mesh* m = new Mesh();
  m->q.resize(in.size());
  for (size_t i = 0; i < in.size(); i++) {
    const Quad& s = in[i];
    MQuad& d = m->q[i];
    d.minx = d.miny = 1e30f; d.maxx = d.maxy = -1e30f;
    for (int k = 0; k < 4; k++) {
      d.x[k] = s.v[k].x; d.y[k] = s.v[k].y; d.u[k] = s.v[k].u; d.v[k] = s.v[k].v;
      if (s.v[k].x < d.minx) d.minx = s.v[k].x; if (s.v[k].x > d.maxx) d.maxx = s.v[k].x;
      if (s.v[k].y < d.miny) d.miny = s.v[k].y; if (s.v[k].y > d.maxy) d.maxy = s.v[k].y;
    }
    d.r = s.v[0].r; d.g = s.v[0].g; d.b = s.v[0].b; d.a = s.v[0].a;
    d.t = s.t;
  }
  return m;
}

// ---- baked tile layers ------------------------------------------------------
// Tile layers are merged once into small padded chunk textures (room-space
// pixels, edge-duplicated border) so adjacent tiles share continuous texels
// instead of per-tile UV subrects.  Drawing the chunks stays a plain GPU
// textured-quad batch (no CPU rasterization per frame).
static inline bool atlasTexelRGBA(const Tex& t, int u, int v, uint8_t out[4]) {
  const gfxatlas::PicRec* r = (const gfxatlas::PicRec*)t.p;
  if (!r) return false;
  const gfxatlas::PageRec& pg = atlas.pages[r->page];
  if (u < 0) u = 0; if (u >= r->w) u = r->w - 1;
  if (v < 0) v = 0; if (v >= r->h) v = r->h - 1;
  const uint8_t* base = atlas.pageData(r->page);
  if (pg.fmt == 1) {
    const uint8_t* p = base + ((size_t)(r->y + v) * pg.w + (r->x + u)) * 4;
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
  } else {
    const uint8_t* p = base + ((size_t)(r->y + v) * pg.w + (r->x + u)) * 2;
    uint16_t wv = (uint16_t)(p[0] | (p[1] << 8));
    out[0] = (uint8_t)(((wv >> 12) & 15) * 17);
    out[1] = (uint8_t)(((wv >> 8) & 15) * 17);
    out[2] = (uint8_t)(((wv >> 4) & 15) * 17);
    out[3] = (uint8_t)((wv & 15) * 17);
  }
  return true;
}
static void bakeTileMesh(Mesh* m) {
  if (!m || m->q.empty()) return;
  int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
  for (const MQuad& q : m->q) {
    if (q.t.kind != 1 || !q.t.p) return;
    const gfxatlas::PicRec* r = (const gfxatlas::PicRec*)q.t.p;
    if (r->page >= atlas.nPages) return;
    float qx0 = q.x[0], qx1 = q.x[0], qy0 = q.y[0], qy1 = q.y[0];
    for (int i = 1; i < 4; i++) {
      if (q.x[i] < qx0) qx0 = q.x[i]; if (q.x[i] > qx1) qx1 = q.x[i];
      if (q.y[i] < qy0) qy0 = q.y[i]; if (q.y[i] > qy1) qy1 = q.y[i];
    }
    int x0 = (int)std::floor(qx0 + 0.5f), x1 = (int)std::floor(qx1 + 0.5f);
    int y0 = (int)std::floor(qy0 + 0.5f), y1 = (int)std::floor(qy1 + 0.5f);
    if (x1 <= x0 || y1 <= y0) continue;
    if (x0 < minX) minX = x0; if (x1 > maxX) maxX = x1;
    if (y0 < minY) minY = y0; if (y1 > maxY) maxY = y1;
  }
  if (maxX <= minX || maxY <= minY) return;
  int W = maxX - minX, H = maxY - minY;
  if ((int64_t)W * H > 8LL * 1024 * 1024) return;       // sanity cap (8 Mpx)
  std::vector<uint8_t> buf((size_t)W * H * 4, 0);
  for (const MQuad& q : m->q) {
    float qx0 = q.x[0], qx1 = q.x[0], qy0 = q.y[0], qy1 = q.y[0];
    for (int i = 1; i < 4; i++) {
      if (q.x[i] < qx0) qx0 = q.x[i]; if (q.x[i] > qx1) qx1 = q.x[i];
      if (q.y[i] < qy0) qy0 = q.y[i]; if (q.y[i] > qy1) qy1 = q.y[i];
    }
    int x0 = (int)std::floor(qx0 + 0.5f), x1 = (int)std::floor(qx1 + 0.5f);
    int y0 = (int)std::floor(qy0 + 0.5f), y1 = (int)std::floor(qy1 + 0.5f);
    int dstW = x1 - x0, dstH = y1 - y0;
    if (dstW <= 0 || dstH <= 0) continue;
    float qu0 = q.u[0], qu1 = q.u[0], qv0 = q.v[0], qv1 = q.v[0];
    for (int i = 1; i < 4; i++) {
      if (q.u[i] < qu0) qu0 = q.u[i]; if (q.u[i] > qu1) qu1 = q.u[i];
      if (q.v[i] < qv0) qv0 = q.v[i]; if (q.v[i] > qv1) qv1 = q.v[i];
    }
    int u0 = (int)std::floor(qu0 + 0.5f), v0 = (int)std::floor(qv0 + 0.5f);
    int srcW = (int)std::floor(qu1 + 0.5f) - u0, srcH = (int)std::floor(qv1 + 0.5f) - v0;
    if (srcW <= 0 || srcH <= 0) continue;
    for (int dy = 0; dy < dstH; dy++) {
      int sy = (int)std::floor(((double)dy + 0.5) * srcH / dstH);
      if (sy < 0) sy = 0; else if (sy >= srcH) sy = srcH - 1;
      int py = y0 + dy - minY;
      for (int dx = 0; dx < dstW; dx++) {
        int sx = (int)std::floor(((double)dx + 0.5) * srcW / dstW);
        if (sx < 0) sx = 0; else if (sx >= srcW) sx = srcW - 1;
        uint8_t tp[4];
        if (!atlasTexelRGBA(q.t, u0 + sx, v0 + sy, tp) || tp[3] == 0) continue;
        uint8_t* d = &buf[((size_t)py * W + (x0 + dx - minX)) * 4];
        if (tp[3] == 255) {
          d[0] = tp[0]; d[1] = tp[1]; d[2] = tp[2]; d[3] = 255;
        } else {
          float sa = tp[3] * (1.f / 255.f), da = d[3] * (1.f / 255.f);
          float oa = sa + da * (1.f - sa);
          if (oa <= 0.f) continue;
          float k = sa / oa;
          float r = tp[0] * k + d[0] * (1.f - k) + 0.5f;
          float g = tp[1] * k + d[1] * (1.f - k) + 0.5f;
          float b = tp[2] * k + d[2] * (1.f - k) + 0.5f;
          d[0] = (uint8_t)(r > 255.f ? 255 : r);
          d[1] = (uint8_t)(g > 255.f ? 255 : g);
          d[2] = (uint8_t)(b > 255.f ? 255 : b);
          d[3] = (uint8_t)(oa * 255.f + 0.5f);
        }
      }
    }
  }
  m->bx = minX; m->by = minY;
  int cols = (W + TILE_CHUNK - 1) / TILE_CHUNK, rows = (H + TILE_CHUNK - 1) / TILE_CHUNK;
  m->chunks.reserve((size_t)cols * rows);
  for (int cyy = 0; cyy < H; cyy += TILE_CHUNK) {
    for (int cxx = 0; cxx < W; cxx += TILE_CHUNK) {
      int cw = std::min(TILE_CHUNK, W - cxx), ch = std::min(TILE_CHUNK, H - cyy);
      int pw = cw + 2 * TILE_PAD, ph = ch + 2 * TILE_PAD;
      BakedChunk c; c.cx = cxx; c.cy = cyy; c.cw = cw; c.ch = ch;
      c.px.assign((size_t)pw * ph * 4, 0);
      for (int py = 0; py < ph; py++) {
        int sy = cyy - TILE_PAD + py;
        if (sy < 0) sy = 0; else if (sy >= H) sy = H - 1;
        uint8_t* dstRow = &c.px[(size_t)py * pw * 4];
        for (int px = 0; px < pw; px++) {
          int sx = cxx - TILE_PAD + px;
          if (sx < 0) sx = 0; else if (sx >= W) sx = W - 1;
          memcpy(&dstRow[px * 4], &buf[((size_t)sy * W + sx) * 4], 4);
        }
      }
      m->chunks.push_back(std::move(c));
    }
  }
}
static bool uploadChunk(BakedChunk& c) {
  if (c.tex) return true;
  if (!ensureGL()) return false;
  int pw = c.cw + 2 * TILE_PAD, ph = c.ch + 2 * TILE_PAD;
  GLuint t = 0; glGenTextures(1, &t);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, t);
  // Bilinear filtering on the merged chunks removes the 1-texel boundary
  // shimmer; at 1:1/unrotated sampling UVs land on texel centres, so the
  // pixel art stays sharp there.  Neighbour-filled padding keeps chunk edges
  // continuous.
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, c.px.data());
  c.tex = t; std::vector<uint8_t>().swap(c.px);
  return true;
}

Mesh* beMesh(const std::vector<const Tile*>& in) {
  if (in.empty()) return nullptr;
  Mesh* m = new Mesh();
  m->tiles = true;
  m->q.reserve(in.size());
  for (const Tile* t : in) {
    if (!t || t->w <= 0 || t->h <= 0) continue;
    if (t->bg < 0 || t->bg >= (int)images.size()) continue;
    const Image& b = images[t->bg];
    MQuad d;
    float x0 = (float)t->x, y0 = (float)t->y, x1 = x0 + t->w, y1 = y0 + t->h;
    float u0 = (float)t->u, v0 = (float)t->v, u1 = u0 + t->w, v1 = v0 + t->h;
    d.x[0] = x0; d.y[0] = y0; d.u[0] = u0; d.v[0] = v0;
    d.x[1] = x1; d.y[1] = y0; d.u[1] = u1; d.v[1] = v0;
    d.x[2] = x1; d.y[2] = y1; d.u[2] = u1; d.v[2] = v1;
    d.x[3] = x0; d.y[3] = y1; d.u[3] = u0; d.v[3] = v1;
    d.minx = x0; d.maxx = x1; d.miny = y0; d.maxy = y1;
    d.r = d.g = d.b = 255.f; d.a = 1.f;
    d.t = bePicture(b.pix, b.w, b.h);
    m->q.push_back(d);
  }
  bakeTileMesh(m);
  return m;
}
void beMeshFree(Mesh* m) {
  if (!m) return;
  if (glReady && haveGLContext())
    for (auto& c : m->chunks) if (c.tex) glDeleteTextures(1, &c.tex);
  delete m;
}
void beMeshDraw(Mesh* m, const float* k, float lx, float ly, float hx, float hy) {
  if (!m || !curTarget) return;
  if (!paintScreen && curTarget == &screenT) return;
  const float a = k[0], b = k[1], tx = k[2], c = k[3], d = k[4], ty = k[5];
  if (m->tiles && !m->chunks.empty() && curTarget == &screenT && blend == 0 && !fog) {
    bool ready = true;
    for (BakedChunk& c : m->chunks) if (!uploadChunk(c)) { ready = false; break; }
    if (ready) {
      for (const BakedChunk& chk : m->chunks) {
        int ix0 = m->bx + chk.cx, iy0 = m->by + chk.cy;
        float fx0 = (float)ix0, fy0 = (float)iy0;
        float fx1 = (float)(ix0 + chk.cw), fy1 = (float)(iy0 + chk.ch);
        if (fx1 < lx || fx0 > hx || fy1 < ly || fy0 > hy) continue;
        Tex ct; ct.w = chk.cw; ct.h = chk.ch; ct.p = &chk; ct.kind = 4;
        V v[4];
        float rx[4] = { fx0, fx1, fx1, fx0 }, ry[4] = { fy0, fy0, fy1, fy1 };
        float uu[4] = { 0.f, (float)chk.cw, (float)chk.cw, 0.f };
        float vv[4] = { 0.f, 0.f, (float)chk.ch, (float)chk.ch };
        for (int i = 0; i < 4; i++) {
          v[i].x = a * rx[i] + b * ry[i] + tx;
          v[i].y = c * rx[i] + d * ry[i] + ty;
          v[i].u = uu[i]; v[i].v = vv[i];
          v[i].r = v[i].g = v[i].b = 255.f; v[i].a = 1.f;
        }
        emitQuad(v, ct);
      }
      return;
    }
  }
  for (const MQuad& q : m->q) {
    if (q.maxx < lx || q.minx > hx || q.maxy < ly || q.miny > hy) continue;
    V v[4];
    for (int i = 0; i < 4; i++) {
      v[i].x = a * q.x[i] + b * q.y[i] + tx;
      v[i].y = c * q.x[i] + d * q.y[i] + ty;
      v[i].u = q.u[i]; v[i].v = q.v[i];
      v[i].r = q.r; v[i].g = q.g; v[i].b = q.b; v[i].a = q.a;
    }
    emitQuad(v, q.t);
  }
}
bool beTiled(const Tex&, int, int, int, int, int, int, float, const float*) {
  return false;   // not prepared here: gfx.cpp draws the tiles one by one (batched by texture by this backend)
}

// ============================================================================
// Credits glow (gfx.cpp glow_start/step/spot/draw; gfx_soft.cpp beGlow* parity)
// GPU version of the soft algorithm: two RGBA8 layers (acc = "old_", big =
// "big") of GW x GH = 3x canvas (1440x810; A30_GLOW_SCALE=2 halves to 720x405),
// three passes per queued step:
//   decay : acc' = acc*(1-k) + big*k (rgb), acc.a*(1-k) + k*k (a), k = big.a*.998
//           (ping-pong into the other acc texture), big = (0,0,0,26/255)
//   spots : alpha-picture quads of each queued Spot, blended (SRC_ALPHA, 1-SRC_ALPHA), LINEAR
//   resample: big += acc' * acc'.a  (blend SRC_ALPHA, ONE), LINEAR, 1.02x +offset
// beGlowDraw: additive tinted quad of big through the gfx matrix m.
// ============================================================================
static bool glowOn = false;
static int GW = 0, GH = 0;
static float glowK = 3.0f;                // glow-space (480x270) -> layer pixels
static GLuint gBig = 0, gBigFbo = 0, gAcc[2] = { 0, 0 }, gAccFbo[2] = { 0, 0 };
static int gCur = 0;                      // acc index holding "old_"
static int glowSlow = 0;                  // steps processed so far (for throttled logging)
static std::vector<std::vector<Spot>> glow;
static GLuint glowVbo = 0;

static bool glowTarg(GLuint tex, GLuint fbo, int w, int h, bool linear) {
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}
static void glowCreate() {
  if (gBig) return;
  int div = 1; const char* e = getenv("A30_GLOW_SCALE"); if (e && atoi(e) >= 2) div = 2;
  glowK = 3.0f / div;
  GW = (int)(CANVAS_W * glowK + 0.5f); GH = (int)(CANVAS_H * glowK + 0.5f);
  glGenTextures(1, &gBig); glGenFramebuffers(1, &gBigFbo);
  glGenTextures(2, gAcc); glGenFramebuffers(2, gAccFbo);
  if (!glowTarg(gBig, gBigFbo, GW, GH, false)) { a30Log("gfx_gles: glow FBO big incomplete\n"); }
  if (!glowTarg(gAcc[0], gAccFbo[0], GW, GH, true)) { a30Log("gfx_gles: glow FBO acc0 incomplete\n"); }
  if (!glowTarg(gAcc[1], gAccFbo[1], GW, GH, true)) { a30Log("gfx_gles: glow FBO acc1 incomplete\n"); }
  // both layers start black/transparent (soft: big = old_ = 0)
  glDisable(GL_SCISSOR_TEST);
  glClearColor(0, 0, 0, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, gBigFbo); glViewport(0, 0, GW, GH); glClear(GL_COLOR_BUFFER_BIT);
  glBindFramebuffer(GL_FRAMEBUFFER, gAccFbo[0]); glClear(GL_COLOR_BUFFER_BIT);
  glBindFramebuffer(GL_FRAMEBUFFER, gAccFbo[1]); glClear(GL_COLOR_BUFFER_BIT);
  glEnable(GL_SCISSOR_TEST);
  gCur = 0;
  if (!glowVbo) glGenBuffers(1, &glowVbo);
  a30Log("gfx_gles: glow layers %dx%d (%.1f MB x3), glow-space->layer scale %.1f\n", GW, GH, (double)GW * GH * 4 / 1e6, glowK);
}
static void glowDestroy() {
  if (!gBig) return;
  flush();
  glDeleteTextures(1, &gBig); glDeleteFramebuffers(1, &gBigFbo);
  glDeleteTextures(2, gAcc); glDeleteFramebuffers(2, gAccFbo);
  gBig = 0; gBigFbo = 0; gAcc[0] = gAcc[1] = 0; gAccFbo[0] = gAccFbo[1] = 0;
}
void beGlowStart(Target*) {
  if (!ensureGL()) return;
  flush();
  glowOn = true; glow.clear(); glowSlow = 0;
  glowCreate();
  // reset layers to 0 (soft: big.assign(0); old_ = big)
  glDisable(GL_SCISSOR_TEST);
  glClearColor(0, 0, 0, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, gBigFbo); glViewport(0, 0, GW, GH); glClear(GL_COLOR_BUFFER_BIT);
  glBindFramebuffer(GL_FRAMEBUFFER, gAccFbo[0]); glClear(GL_COLOR_BUFFER_BIT);
  glBindFramebuffer(GL_FRAMEBUFFER, gAccFbo[1]); glClear(GL_COLOR_BUFFER_BIT);
  glEnable(GL_SCISSOR_TEST);
  gCur = 0; curValid = false;
  st.glows++;
  a30Log("gfx_gles: glow start (%dx%d)\n", GW, GH);
}
void beGlowStop() {
  if (!glowOn) return;
  glowOn = false; glow.clear();
  glowDestroy();
}
void beGlowStep() {
  if (!glowOn) return;
  if (glow.size() >= 300) glow.erase(glow.begin());
  glow.emplace_back();
}
void beGlowSpot(const Spot& s) { if (!glowOn || glow.empty()) return; glow.back().push_back(s); }

static void glowStepPass(const std::vector<Spot>& l) {
  // 1) decay: acc' = f(acc, big) -> other acc texture
  int src = gCur, dst = gCur ^ 1;
  glBindFramebuffer(GL_FRAMEBUFFER, gAccFbo[dst]);
  glViewport(0, 0, GW, GH);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_BLEND);
  glUseProgram(progDecay);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gAcc[src]);
  glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, gBig);
  glUniform1i(dAcc, 0); glUniform1i(dBig, 1);
  static const float full[] = { -1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, 1.f };   // fan order: BL, BR, TR, TL
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glEnableVertexAttribArray(0);
  glDisableVertexAttribArray(1);                 // the decay program only reads aPos
  glDisableVertexAttribArray(2);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, full);
  glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
  glActiveTexture(GL_TEXTURE0);
  gCur = dst;
  // 2) big = (0, 0, 0, 26/255)
  glBindFramebuffer(GL_FRAMEBUFFER, gBigFbo);
  glViewport(0, 0, GW, GH);
  glScissor(0, 0, GW, GH);
  glClearColor(0.f, 0.f, 0.f, 26.f / 255.f);
  glClear(GL_COLOR_BUFFER_BIT);
  // 3) spots into big
  if (!l.empty()) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(progSpot);
    glUniform2f(sPosScale, 2.f / (float)GW, 2.f / (float)GH);
    glUniform1i(sTex, 0);
    glBindBuffer(GL_ARRAY_BUFFER, glowVbo);
    for (const Spot& s : l) {
      Tex t = bePicture(s.pix, s.w, s.h);
      if (!t.p) continue;
      TBind b = resolveTex(t);
      if (!b.ok) continue;
      float cs = cosf(s.angle * 0.017453293f), sn = sinf(s.angle * 0.017453293f);
      float z = s.scale * glowK, X = s.x * glowK, Y = s.y * glowK;
      // invert soft's mapping (window coords = layer coords, pixel x has centre x+0.5):
      //   u = (dx*cs - dy*sn)/z + ox - .5, v = (dx*sn + dy*cs)/z + oy - .5  with dx = wx - X, dy = wy - Y
      // => wx = X + ((u - ox + .5)*cs + (v - oy + .5)*sn)*z, wy = Y + (-(u - ox + .5)*sn + (v - oy + .5)*cs)*z
      float c[4][2] = { {0.f, 0.f}, {(float)s.w, 0.f}, {(float)s.w, (float)s.h}, {0.f, (float)s.h} };
      GVert gv[4];
      for (int i = 0; i < 4; i++) {
        float pu = c[i][0] - s.ox + 0.5f, pv = c[i][1] - s.oy + 0.5f;
        gv[i].x = X + (pu * cs + pv * sn) * z;
        gv[i].y = Y + (-pu * sn + pv * cs) * z;
        // GL LINEAR interpolates between texel centres at i+0.5, soft's bilinear at i -> +0.5 texel
        gv[i].u = (float)b.ox + c[i][0] + 0.5f; gv[i].v = (float)b.oy + c[i][1] + 0.5f;
        gv[i].r = (unsigned char)(s.c & 255); gv[i].g = (unsigned char)((s.c >> 8) & 255); gv[i].b = (unsigned char)((s.c >> 16) & 255); gv[i].a = 255;
      }
      // linear sampling for the spot picture (soft samples its alpha bilinearly)
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, b.tex);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glUniform2f(sUVScale, 1.f / b.tw, 1.f / b.th);
      glBufferData(GL_ARRAY_BUFFER, sizeof gv, gv, GL_DYNAMIC_DRAW);
      glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (const void*)offsetof(GVert, x));
      glEnableVertexAttribArray(1); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (const void*)offsetof(GVert, u));
      glEnableVertexAttribArray(2); glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GVert), (const void*)offsetof(GVert, r));
      glDrawArrays(GL_TRIANGLE_FAN, 0, 4);          // corners in order (0,0),(w,0),(w,h),(0,h)
      glBindTexture(GL_TEXTURE_2D, b.tex);         // restore NEAREST for normal drawing
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
  }
  // 4) resample: big += acc' * acc'.a, LINEAR, 1.02x + (12, 7.68) offset (soft glowStep:87-89)
  {
    glUseProgram(progMain);
    glUniform2f(mPosScale, 2.f / (float)GW, 2.f / (float)GH);
    glUniform2f(mUVScale, 1.f / (float)GW, 1.f / (float)GH);
    glUniform1i(mTex, 0); glUniform1f(mFog, 0.f); glUniform1f(mDiscard, 0.f);
    glUniform3f(mFogColor, 0.f, 0.f, 0.f);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gAcc[gCur]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, gBigFbo);
    glViewport(0, 0, GW, GH);
    glScissor(0, 0, GW, GH);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    // soft glowStep:87-89: u(x) = (x + .5 + 12)/1.02 - .5 (texel centres at integer u, pixel x centre at
    // window x+.5). GL LINEAR samples at q = aUV - .5 for aUV in texel units, and the quad interpolates
    // aUV at window coordinate P as A + P/1.02 -> A + (x+.5)/1.02 - .5 = u(x) => A = 12/1.02 (7.68/1.02).
    const float u0 = 12.f / 1.02f, v0 = 7.68f / 1.02f;
    const float u1 = u0 + GW / 1.02f, v1 = v0 + GH / 1.02f;
    GVert gv[4] = {                               // fan order: TL, TR, BR, BL
      { 0.f, 0.f, u0, v0, 255, 255, 255, 255 },
      { (float)GW, 0.f, u1, v0, 255, 255, 255, 255 },
      { (float)GW, (float)GH, u1, v1, 255, 255, 255, 255 },
      { 0.f, (float)GH, u0, v1, 255, 255, 255, 255 },
    };
    glBindBuffer(GL_ARRAY_BUFFER, glowVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof gv, gv, GL_DYNAMIC_DRAW);
    bindMainAttribs();
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  }
  curValid = false;
  glowSlow++;
}
void beGlowDraw(const float* m, Px tint, float al) {
  if (!glowOn || !glReady) return;
  if (!paintScreen) return;                 // soft: skipped frame, steps stay queued
  flush();
  for (auto& l : glow) glowStepPass(l);
  glow.clear();
  GTarget* g = curTarget;
  if (!g || !g->created) return;
  // additive tinted quad of "big" through matrix m, clip rect as scissor (soft beGlowDraw)
  bindTarget(g);
  glEnable(GL_SCISSOR_TEST);
  int sw = cx1 - cx0, sh = cy1 - cy0;
  glScissor(cx0, cy0, sw > 0 ? sw : 0, sh > 0 ? sh : 0);
  glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE);
  glUseProgram(progGlowDraw);
  glUniform2f(gPosScale, 2.f / (float)g->w, 2.f / (float)g->h);
  glUniform2f(gUVScale, 1.f / (float)GW, 1.f / (float)GH);
  glUniform1i(gTex, 0);
  glUniform3f(gTint, (float)(tint & 255) * (1.f / 255.f) * al, (float)((tint >> 8) & 255) * (1.f / 255.f) * al, (float)((tint >> 16) & 255) * (1.f / 255.f) * al);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gBig);
  float sx[4] = { 0.f, (float)CANVAS_W, (float)CANVAS_W, 0.f }, sy[4] = { 0.f, 0.f, (float)CANVAS_H, (float)CANVAS_H };
  GVert gv[4];
  for (int i = 0; i < 4; i++) {
    gv[i].x = m[0] * sx[i] + m[1] * sy[i] + m[2];
    gv[i].y = m[3] * sx[i] + m[4] * sy[i] + m[5];
    gv[i].u = sx[i] * glowK; gv[i].v = sy[i] * glowK;
    gv[i].r = gv[i].g = gv[i].b = gv[i].a = 255;
  }
  glBindBuffer(GL_ARRAY_BUFFER, glowVbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof gv, gv, GL_DYNAMIC_DRAW);
  glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (const void*)offsetof(GVert, x));
  glEnableVertexAttribArray(1); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GVert), (const void*)offsetof(GVert, u));
  glDisableVertexAttribArray(2);
  glDrawArrays(GL_TRIANGLE_FAN, 0, 4);            // (0,0),(480,0),(480,270),(0,270)
  curValid = false;
}

// ============================================================================
// Present hook + report
// ============================================================================
unsigned gfxGlesScreenTex() {
  if (!ensureGL()) return 0;
  if (!ensureTarget(&screenT)) return 0;
  return screenT.tex;
}
// Extract one atlas picture (sprite frame) as RGBA8, preserving its alpha.
// Used by a30IconEnsure to isolate the title wordmark (sprTitle) without the
// background/menu. RGBA4444 pages are expanded 4-bit -> 8-bit (v*17).
bool gfxGlesGrabPicture(int pix, int w, int h, std::vector<uint8_t>& rgba, int& outW, int& outH) {
  (void)w; (void)h;
  const gfxatlas::PicRec* r = atlas.find(pix);
  if (!r) return false;
  const gfxatlas::PageRec& g = atlas.pages[r->page];
  const uint8_t* base = atlas.pageData(r->page);
  outW = r->w; outH = r->h;
  rgba.resize((size_t)outW * (size_t)outH * 4);
  for (int y = 0; y < outH; y++) {
    for (int x = 0; x < outW; x++) {
      uint8_t* o = &rgba[((size_t)y * outW + x) * 4];
      size_t px = ((size_t)(r->y + y) * g.w + (r->x + x));
      if (g.fmt == 1) {
        const uint8_t* p = base + px * 4;
        o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
      } else {
        uint16_t v = (uint16_t)(base[px * 2] | (base[px * 2 + 1] << 8));
        o[0] = (uint8_t)(((v >> 12) & 15) * 17);
        o[1] = (uint8_t)(((v >> 8) & 15) * 17);
        o[2] = (uint8_t)(((v >> 4) & 15) * 17);
        o[3] = (uint8_t)((v & 15) * 17);
      }
    }
  }
  return true;
}
// Read the current 480x270 screen FBO into top-down RGBA8 pixels. Used by the
// spruceOS menu-art extractor in a30_main.cpp (a30IconEnsure); glReadPixels
// row 0 is the game's top row because gfx y=0 maps to NDC -1 in this backend.
bool gfxGlesGrabScreen(std::vector<uint8_t>& rgba, int& w, int& h) {
  if (!ensureGL()) return false;
  if (!ensureTarget(&screenT)) return false;
  flush();
  bindTarget(&screenT);
  w = screenT.w; h = screenT.h;
  rgba.resize((size_t)w * (size_t)h * 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return true;
}
void gfxGlesReport() {
  a30Log("gfx_gles: %u atlas pages uploaded (%.1f MB), %u surface FBOs (peak %.1f MB), %u grabs, %u own, %u glow layers, %u draws total\n",
         st.pagesUp, st.pageBytes / 1e6, st.surfaces, st.surfPeak / 1e6, st.grabs, st.ownPics, st.glows, st.flushes);
}
