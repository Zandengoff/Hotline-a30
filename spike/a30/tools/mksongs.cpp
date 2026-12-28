// mksongs.cpp — prep tool: turn a folder of original .ogg songs into
// data/music/songs.txt for the A30 audio thread.
//
// Format (mixer.cpp:33 reads it with fscanf "%63s %u %u"): one line per song,
// "name samples frames". "frames" is 0 on the A30 — it only served the PSP's
// post-sleep seek-resume (snd_psp.cpp:33-37), which has no spruce equivalent.
// "samples" is the loop end (snd_psp.cpp:51,54-55).
//
// Sample counts come from decoding with stb_vorbis — the SAME decoder the
// playback thread (a30_audio.cpp) uses — so the loop point lines up with what
// actually gets pushed into the music ring (DESIGN.md §5.3, decision D1).
//
// Builds for host (x86, run at prep time) and for ARM (same source, could run
// on-device in a future prep flow). The stb_vorbis IMPLEMENTATION is a separate
// TU (third_party/stb_vorbis.c) — the header alone only declares the API — and
// MUST be the granulepos-patched copy (third_party/README.md: 12 of the 23
// original songs have a legal -1 granulepos header page that unpatched
// stb_vorbis v1.25 rejects with error 39):
//   cp spike/a30/third_party/stb_vorbis.c /tmp/ && (cd /tmp && patch -p1 < spike/a30/third_party/stb_vorbis-granulepos-neg1.patch)
//   gcc    -O2 -I spike/a30/third_party -c /tmp/stb_vorbis.c -o /tmp/stb_vorbis.o
//   g++    -O2 -I spike/a30/third_party spike/a30/tools/mksongs.cpp /tmp/stb_vorbis.o -o spike/a30/bin/mksongs-host -lm
//   usage: mksongs-host DIR [OUT]     (DIR defaults to data/music; OUT defaults to DIR/songs.txt)
// Song names must match what the game asks for: songFind() compares the
// extension-less basename case-insensitively (mixer.cpp:40).
#include "stb_vorbis.h"
#include <dirent.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

int main(int argc, char** argv) {
  const char* dir = argc > 1 ? argv[1] : "data/music";
  std::string out = argc > 2 ? argv[2] : std::string(dir) + "/songs.txt";
  DIR* d = opendir(dir);
  if (!d) { fprintf(stderr, "cannot open %s\n", dir); return 1; }
  std::vector<std::string> names;
  struct dirent* e;
  while ((e = readdir(d)) != nullptr) {
    std::string f = e->d_name;
    if (f.size() > 4 && f.compare(f.size() - 4, 4, ".ogg") == 0) names.push_back(f.substr(0, f.size() - 4));
  }
  closedir(d);
  std::sort(names.begin(), names.end());
  if (names.empty()) { fprintf(stderr, "no .ogg files in %s\n", dir); return 1; }
  FILE* o = fopen(out.c_str(), "w");
  if (!o) { fprintf(stderr, "cannot write %s\n", out.c_str()); return 1; }
  static short buf[8192];   // 8192 shorts per call
  int done = 0;
  for (const std::string& name : names) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s.ogg", dir, name.c_str());
    int err = 0;
    stb_vorbis* v = stb_vorbis_open_filename(p, &err, nullptr);
    if (!v) { fprintf(stderr, "%s: open failed, stb_vorbis err %d — skipped\n", p, err); continue; }
    stb_vorbis_info i = stb_vorbis_get_info(v);
    unsigned long long total = 0;
    int n;
    while ((n = stb_vorbis_get_samples_short_interleaved(v, i.channels, buf, (int)(sizeof buf / sizeof buf[0]))) > 0) total += (unsigned long long)n;
    int derr = stb_vorbis_get_error(v);
    printf("%s: %u Hz %d ch, %llu samples (%.1f s)%s\n", name.c_str(), i.sample_rate, i.channels, total,
           (double)total / (i.sample_rate ? i.sample_rate : 44100), derr ? " — DECODE ERROR (tail may be short)" : "");
    if (total) fprintf(o, "%s %llu 0\n", name.c_str(), total);
    stb_vorbis_close(v);
    done++;
  }
  fclose(o);
  printf("wrote %s: %d of %zu songs\n", out.c_str(), done, names.size());
  return done == (int)names.size() ? 0 : 1;
}
