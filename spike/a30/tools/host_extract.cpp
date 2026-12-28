// host_extract.cpp — host test/CLI for the A30 first-run PSP asset extractor.
// usage: host_extract <game-dir> [psp-zip-or-data-folder]
// If no source is given, a30FindPspAssets(gameDir) locates one.
#include "../a30_extract.h"
#include <cstdio>
#include <string>

struct PrintUi : A30ExtractUi {
  const char* lastStage = nullptr;
  int lastPct = -1;
  void update(const char* stage, int pct, const char* sub) override {
    if ((stage && (!lastStage || std::string(stage) != lastStage)) || pct != lastPct) {
      std::fprintf(stderr, "[%3d%%] %s%s%s\n", pct, stage ? stage : "", sub ? " — " : "", sub ? sub : "");
      lastStage = stage;
      lastPct = pct;
    }
  }
};

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <game-dir> [psp-zip-or-data-folder]\n", argv[0]);
    return 2;
  }
  std::string dir = argv[1];
  std::string src = argc > 2 ? argv[2] : a30FindFirstRunAssets(dir);
  if (src.empty()) {
    std::fprintf(stderr, "no PSP asset source found in %s\n", dir.c_str());
    return 1;
  }
  std::fprintf(stderr, "source: %s\n", src.c_str());
  PrintUi ui;
  A30ExtractResult r = a30RunFirstRunExtract(dir, src, &ui);
  if (!r.ok) {
    std::fprintf(stderr, "FAIL: %s\n", r.error.c_str());
    return 1;
  }
  std::fprintf(stderr, "OK: prepared data in %s/data\n", dir.c_str());
  return 0;
}
