// test_atlas.cpp — host unit test for gfx.bin + gfx_atlas.h (no GL needed).
//
//   g++ -O2 -std=c++17 -I spike/gl spike/gl/tools/test_atlas.cpp -o /tmp/test_atlas
//   /tmp/test_atlas <data/pack> <gfx.bin>
//
// Checks, for every picture meta.bin references:
//   1. the pix offset resolves through Atlas::find (binary search over the pic table)
//   2. rect size == the meta w,h and lies inside the page
//   3. no two pictures overlap on a page (1 Mbit coverage map per page)
//   4. pixel contents: RGBA8888 rects are byte-exact to pix.bin; RGBA4444 rects
//      are within the 4-bit rounding bound (|v' - v| <= 8 per channel)
//   5. every pic-table entry is referenced by meta.bin (no junk entries)
#include "gfx_atlas.h"
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include <sys/mman.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

struct Pic { int pix, w, h; };

static int parseMeta(const uint8_t* m, size_t n, std::vector<Pic>& out) {
  size_t at = 0;
  auto I = [&](int k = 1) {
    int v = 0;
    if (at + 4 * k > n) { fprintf(stderr, "meta.bin truncated\n"); exit(2); }
    memcpy(&v, m + at, 4); at += 4 * k;
    return v;
  };
  int magic = I(); if (magic != 0x32504d48) { fprintf(stderr, "bad meta magic\n"); exit(2); }
  int ns = I();
  for (int s = 0; s < ns; s++) {
    int w, h, ox, oy, nf, prec, l, t, r, b;
    w = I(); h = I(); ox = I(); oy = I(); nf = I(); prec = I(); l = I(); t = I(); r = I(); b = I();
    (void)w; (void)h; (void)ox; (void)oy; (void)prec; (void)l; (void)t; (void)r; (void)b;
    for (int f = 0; f < nf; f++) {
      int x = I(), y = I(), fw = I(), fh = I(), pix = I(), mask = I();
      (void)x; (void)y; (void)mask;
      if (fw && fh && pix >= 0) out.push_back({pix, fw, fh});
    }
  }
  int ni = I();
  for (int i = 0; i < ni; i++) { int w = I(), h = I(), pix = I(); if (pix >= 0) out.push_back({pix, w, h}); }
  int nfont = I();
  for (int f = 0; f < nfont; f++) {
    int w = I(), h = I(), pix = I(), ng = I(), height = I(); (void)height;
    if (pix >= 0) out.push_back({pix, w, h});
    for (int g = 0; g < ng; g++) { for (int k = 0; k < 7; k++) (void)I(); }
  }
  return (int)out.size();
}

int main(int argc, char** argv) {
  if (argc < 3) { fprintf(stderr, "usage: test_atlas <pack-dir> <gfx.bin>\n"); return 2; }
  std::string D = argv[1];
  // read meta + mmap pix
  int fd = open((D + "/meta.bin").c_str(), O_RDONLY);
  struct stat st; if (fd < 0 || fstat(fd, &st)) { perror("meta.bin"); return 2; }
  std::vector<uint8_t> meta((size_t)st.st_size);
  if (read(fd, meta.data(), meta.size()) != (ssize_t)meta.size()) return 2;
  close(fd);
  std::vector<Pic> pics;
  int nrefs = parseMeta(meta.data(), meta.size(), pics);
  int pfd = open((D + "/pix.bin").c_str(), O_RDONLY);
  if (pfd < 0 || fstat(pfd, &st)) { perror("pix.bin"); return 2; }
  const uint32_t* px = (const uint32_t*)mmap(nullptr, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, pfd, 0);
  if (px == MAP_FAILED) { perror("mmap pix.bin"); return 2; }
  size_t npix = (size_t)st.st_size / 4;

  gfxatlas::Atlas A;
  if (!A.load(argv[2])) { fprintf(stderr, "atlas load failed: %s\n", argv[2]); return 1; }
  printf("atlas: %u pages, %u pics, %.1f MB\n", A.nPages, A.nPics, A.size / 1e6);

  // coverage maps per page (1 bit per texel)
  std::vector<std::vector<uint8_t>> cov(A.nPages);
  for (uint32_t p = 0; p < A.nPages; p++) cov[p].assign(((size_t)A.pages[p].w * A.pages[p].h + 7) / 8, 0);
  int errors = 0;
  auto err = [&](const char* fmt, int a = 0, int b = 0, int c = 0) { if (errors++ < 20) { fprintf(stderr, fmt, a, b, c); fputc('\n', stderr); } };

  size_t maxerr = 0, checked = 0, checked8888 = 0;
  long long exact4444 = 0, approx4444 = 0;
  std::vector<uint64_t> rectKeys;      // page|x|y|w|h — exact-duplicate rects = deduped content, allowed
  for (const Pic& P : pics) {
    const gfxatlas::PicRec* r = A.find(P.pix);
    if (!r) { err("pic pix=%d not found", P.pix); continue; }
    if (r->w != P.w || r->h != P.h) { err("pic pix=%d size mismatch", P.pix); continue; }
    const gfxatlas::PageRec& g = A.pages[r->page];
    if (r->page >= A.nPages || (int)r->x + r->w > g.w || (int)r->y + r->h > g.h) { err("pic pix=%d rect out of page", P.pix); continue; }
    if ((size_t)P.pix + (size_t)P.w * P.h > npix) { err("pic pix=%d beyond pix.bin", P.pix); continue; }
    uint64_t key = ((uint64_t)r->page << 48) | ((uint64_t)r->x << 36) | ((uint64_t)r->y << 24) | ((uint64_t)r->w << 12) | (uint64_t)r->h;
    bool dupRect = false;
    for (uint64_t k : rectKeys) if (k == key) { dupRect = true; break; }
    if (dupRect) continue;              // same rect as an earlier picture: shared content, already checked
    rectKeys.push_back(key);
    // overlap
    for (int y = r->y; y < r->y + r->h; y++) for (int x = r->x; x < r->x + r->w; x++) {
      size_t k = (size_t)y * g.w + x;
      if (cov[r->page][k >> 3] & (1u << (k & 7))) err("overlap at page %d (%d,%d)", r->page, x, y);
      cov[r->page][k >> 3] |= (uint8_t)(1u << (k & 7));
    }
    // pixels
    const uint8_t* pd = A.pageData(r->page);
    for (int y = 0; y < P.h; y++) {
      for (int x = 0; x < P.w; x++) {
        uint32_t s = px[P.pix + (size_t)y * P.w + x];
        int sr = s & 255, sg = (s >> 8) & 255, sb = (s >> 16) & 255, sa = (s >> 24) & 255;
        int tr, tg, tb, ta;
        if (g.fmt == 0) {
          size_t k = ((size_t)(r->y + y) * g.w + (r->x + x)) * 2;
          uint16_t v = (uint16_t)(pd[k] | (pd[k + 1] << 8));
          int r4 = (v >> 12) & 15, g4 = (v >> 8) & 15, b4 = (v >> 4) & 15, a4 = v & 15;
          tr = r4 * 17; tg = g4 * 17; tb = b4 * 17; ta = a4 * 17;
          int d = abs(tr - sr); if (abs(tg - sg) > d) d = abs(tg - sg); if (abs(tb - sb) > d) d = abs(tb - sb); if (abs(ta - sa) > d) d = abs(ta - sa);
          if ((size_t)d > maxerr) maxerr = (size_t)d;
          if (d > 8) err("4444 pixel mismatch pic pix=%d at (%d,%d)", P.pix, x, y);
          if (d == 0) exact4444++; else approx4444++;
        } else {
          size_t k = ((size_t)(r->y + y) * g.w + (r->x + x)) * 4;
          tr = pd[k]; tg = pd[k + 1]; tb = pd[k + 2]; ta = pd[k + 3];
          if (tr != sr || tg != sg || tb != sb || ta != sa) err("8888 pixel mismatch pic pix=%d at (%d,%d)", P.pix, x, y);
          checked8888++;
        }
        checked++;
      }
    }
  }
  // junk entries in pic table: every entry must equal some meta pic
  std::vector<int> sorted;
  sorted.reserve(pics.size());
  for (const Pic& P : pics) sorted.push_back(P.pix);
  std::sort(sorted.begin(), sorted.end());
  sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
  for (uint32_t i = 0; i < A.nPics; i++) {
    if (!std::binary_search(sorted.begin(), sorted.end(), (int)A.pics[i].pixOff)) err("unreferenced pic-table entry pix=%d", A.pics[i].pixOff);
  }
  // sorted-order check
  for (uint32_t i = 1; i < A.nPics; i++) if (A.pics[i - 1].pixOff >= A.pics[i].pixOff) err("pic table not strictly sorted at %d", (int)i);
  printf("refs %d, unique pix offsets %zu, pixels checked %zu\n", nrefs, sorted.size(), checked);
  printf("RGBA4444 pixels: exact %lld, rounded %lld, max channel error %zu (bound 8)\n", exact4444, approx4444, maxerr);
  printf("RGBA8888 pixels: %zu byte-exact\n", checked8888);
  if (errors) { printf("FAIL: %d errors\n", errors); return 1; }
  printf("PASS\n");
  return 0;
}
