// gfx_atlas.h — reader for the GS2 GLES2 texture atlas (spike/gl/export_gles.py).
//
// Pure C++ (no GL, no SDL): included by spike/gl/gfx_gles.cpp and by the host
// unit test spike/gl/tools/test_atlas.cpp. Format (little-endian):
//
//   offset 0   Header (32 bytes)
//                char  magic[4]  = "HMGA"
//                u32   version    = 1
//                u32   nPages
//                u32   nPics
//                u32   pagesOff   byte offset of the page table
//                u32   picsOff    byte offset of the picture table
//                u32   flags      (0)
//                u32   reserved   (0)
//   pagesOff   PageRec[nPages], 16 bytes each:
//                u32 dataOff, u32 dataSize, u16 w, u16 h, u8 fmt (0=RGBA4444, 1=RGBA8888), u8 pad[3]
//              pixel data starts at dataOff (dataSize bytes, 4-byte padded):
//                fmt 0: w*h u16 little-endian, each = (R<<12)|(G<<8)|(B<<4)|A (GL_UNSIGNED_SHORT_4_4_4_4)
//                fmt 1: w*h RGBA bytes (GL_RGBA / GL_UNSIGNED_BYTE)
//              row 0 = the picture's top row (the engine's y-down convention).
//   picsOff    PicRec[nPics], 16 bytes each, sorted by pixOff (binary search):
//                i32 pixOff  the original data/pack/pix.bin pixel offset
//                u16 page, u16 x, u16 y, u16 w, u16 h, u16 pad
//
// A picture (pixOff, w, h) is the rect (page, x, y, w, h) — exactly one rect per
// original pix offset (each offset appears once in meta.bin, dedupe shares the
// rect between equal contents).
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

namespace gfxatlas {

constexpr uint32_t HEADER_SIZE = 32;
constexpr uint32_t PAGE_REC_SIZE = 16;
constexpr uint32_t PIC_REC_SIZE = 16;

struct PageRec {
  uint32_t dataOff, dataSize;   // byte offset/size of pixel data in the file
  uint16_t w, h;
  uint8_t fmt;                  // 0 = RGBA4444 (GL_UNSIGNED_SHORT_4_4_4_4), 1 = RGBA8888 (GL_UNSIGNED_BYTE)
  uint8_t pad[3];
};
struct PicRec {
  int32_t pixOff;               // pixel offset in the original pix.bin
  uint16_t page, x, y, w, h;
  uint16_t pad;
};
static_assert(sizeof(PageRec) == PAGE_REC_SIZE, "PageRec layout");
static_assert(sizeof(PicRec) == PIC_REC_SIZE, "PicRec layout");

class Atlas {
 public:
  int fd = -1;
  const uint8_t* base = nullptr;
  size_t size = 0;
  uint32_t nPages = 0, nPics = 0;
  const PageRec* pages = nullptr;
  const PicRec* pics = nullptr;

  bool loaded() const { return base != nullptr; }

  // memory-maps path and validates the header + table bounds. No GL involved.
  bool load(const char* path) {
    close();
    fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)HEADER_SIZE) return fail();
    size = (size_t)st.st_size;
    void* p = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) return fail();
    base = (const uint8_t*)p;
    if (memcmp(base, "HMGA", 4) != 0) return fail();
    uint32_t h[7];                       // 7 u32 after magic: version, nPages, nPics, pagesOff, picsOff, flags, reserved
    memcpy(h, base + 4, sizeof h);
    uint32_t version = h[0], pagesOff = h[3], picsOff = h[4];
    if (version != 1) return fail();
    nPages = h[1]; nPics = h[2];
    if (pagesOff < HEADER_SIZE || picsOff < HEADER_SIZE) return fail();
    if ((size_t)pagesOff + (size_t)nPages * PAGE_REC_SIZE > size) return fail();
    if ((size_t)picsOff + (size_t)nPics * PIC_REC_SIZE > size) return fail();
    if (pagesOff % 4 || picsOff % 4) return fail();
    pages = (const PageRec*)(base + pagesOff);
    pics = (const PicRec*)(base + picsOff);
    for (uint32_t i = 0; i < nPages; i++) {
      const PageRec& g = pages[i];
      if (g.w == 0 || g.h == 0) return fail();
      if ((size_t)g.dataOff + g.dataSize > size) return fail();
      if (g.dataSize < (size_t)g.w * g.h * (g.fmt == 0 ? 2 : 4)) return fail();
    }
    return true;
  }
  void close() {
    if (base) { munmap((void*)base, size); base = nullptr; }
    if (fd >= 0) { ::close(fd); fd = -1; }
    pages = nullptr; pics = nullptr; nPages = nPics = 0; size = 0;
  }
  // binary search by original pix offset; nullptr if the offset is not in the atlas
  const PicRec* find(int32_t pixOff) const {
    uint32_t lo = 0, hi = nPics;
    while (lo < hi) {
      uint32_t mid = lo + (hi - lo) / 2;
      int32_t k = pics[mid].pixOff;
      if (k == pixOff) return &pics[mid];
      if (k < pixOff) lo = mid + 1; else hi = mid;
    }
    return nullptr;
  }
  const uint8_t* pageData(uint32_t page) const { return base + pages[page].dataOff; }

 private:
  bool fail() { close(); return false; }
};

}  // namespace gfxatlas
