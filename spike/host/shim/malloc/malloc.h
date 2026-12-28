// Linux stand-in for the macOS <malloc/malloc.h>, used only by the spike/host
// baseline build (spike/host/build_host.sh adds this directory with -I).
//
// Why: upstream tests/hm.cpp does `#include <malloc/malloc.h>` and calls
// malloc_zone_statistics(nullptr, &m) for the "monkey" and "info" diagnostics.
// That header and the zone API are macOS-only. glibc has no allocation zones,
// so the call is backed by mallinfo2() (glibc >= 2.33) with a mallinfo()
// fallback. Upstream files are never edited.
//
// Accuracy notes (diagnostics only — these numbers never feed replay
// checksums or any G0 pass/fail line):
//   size_in_use   = bytes held by allocated chunks: arena-used (uordblks) plus
//                   mmap'd blocks (hblkhd). Close in meaning to the macOS
//                   field, but not guaranteed identical.
//   blocks_in_use = glibc exposes no cheap count of allocated blocks through
//                   mallinfo; we report the number of mmap'd chunks (hblks),
//                   a lower bound that is usually near zero. Do NOT compare
//                   this field against macOS output.
#pragma once
#include <cstddef>
#include <malloc.h>

struct malloc_statistics_t {
  size_t size_in_use;      // bytes in use by the program
  unsigned blocks_in_use;  // allocated blocks (lower bound on glibc, see above)
};

static inline void malloc_zone_statistics(void* zone, malloc_statistics_t* out) {
  (void)zone;  // macOS: nullptr selects the default zone. glibc: no zones, ignored.
#if defined(__GLIBC__) && defined(__GLIBC_PREREQ) && __GLIBC_PREREQ(2, 33)
  struct mallinfo2 mi = mallinfo2();
  out->size_in_use = (size_t)mi.uordblks + (size_t)mi.hblkhd;
  out->blocks_in_use = (unsigned)mi.hblks;
#else
  struct mallinfo mi = mallinfo();
  out->size_in_use = (size_t)mi.uordblks + (size_t)mi.hblkhd;
  out->blocks_in_use = (unsigned)mi.hblks;
#endif
}
