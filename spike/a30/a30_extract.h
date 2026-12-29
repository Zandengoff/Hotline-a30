// a30_extract.h — first-run extraction of Hotline Miami assets on the A30.
//
// Turns a Hotline Miami GMX project (or, as an internal fallback, a PSP data
// archive/folder) into the private data/ directory used by hotel-a30. Pure
// C++/zlib, no SDL or GL: shared by the device binary (with a progress UI)
// and the host test tool.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct A30ExtractUi {
  virtual ~A30ExtractUi() = default;
  // Called whenever the stage text or percentage changes. `pct` is 0..100.
  virtual void update(const char* stage, int pct, const char* sub) = 0;
  // Polled during long steps; true aborts the extraction (temp output removed).
  virtual bool cancelled() { return false; }
};

struct A30ExtractResult {
  bool ok = false;
  std::string error;       // human-readable failure reason when !ok
  std::string sourceName;  // zip/folder that was used
};

// True when data/meta.bin, rooms.bin, gfx.bin, sound.z and music/songs.txt exist.
bool a30DataReady(const std::string& gameDir);

// Looks in gameDir (and its parent) for an extracted PSP data folder or a PSP
// release zip containing PSP/GAME/HOTLINE/data/{meta,tex,rooms,sound}.z.
// Returns the path to use as `source` for a30RunPspExtract, or "" if none.
std::string a30FindPspAssets(const std::string& gameDir);

// Looks in gameDir for a GameMaker: Studio source project (*.project.gmx in
// gameDir itself or a subfolder such as HotlineMiami.gmx/, or the PSP repo's
// hotline-psp/data/gmx). Returns the folder containing the .project.gmx file,
// or "" if none. Spaces and backslashes in resource paths are handled.
std::string a30FindGmxAssets(const std::string& gameDir);

// Finds either source: a GMX project is preferred when present (full-quality
// original PNG/OGG assets), otherwise a PSP data archive or extracted data
// folder. Returns "" if neither is present.
std::string a30FindFirstRunAssets(const std::string& gameDir);

// Converts a PSP asset source (release zip or extracted data folder) into
// gameDir/data. All output is written to a temporary directory first and
// renamed into place only after validation, so an interrupted run never
// leaves a half-written data/ folder. save.dat and other files in gameDir are
// never touched.
A30ExtractResult a30RunPspExtract(const std::string& gameDir, const std::string& source, A30ExtractUi* ui);

// Same as a30RunPspExtract, but accepts either a GMX project folder/project
// file or a PSP asset source and chooses the matching converter.
A30ExtractResult a30RunFirstRunExtract(const std::string& gameDir, const std::string& source, A30ExtractUi* ui);

// Looks in gameDir for a GameMaker: Studio source project (*.project.gmx in
// gameDir itself or a subfolder such as HotlineMiami.gmx/, or the PSP repo's
// hotline-psp/data/gmx). Returns the folder containing the .project.gmx file,
// or "" if none.
std::string a30FindGmxAssets(const std::string& gameDir);

// Converts a GMX project source into gameDir/data. All output is written to a
// temporary directory first and renamed into place only after validation, so
// an interrupted run never leaves a half-written data/ folder. save.dat and
// other files in gameDir are never touched.
A30ExtractResult a30RunGmxExtract(const std::string& gameDir, const std::string& source, A30ExtractUi* ui);

// Small RGBA mask sprites for the first-run boot background collage.
struct A30MaskPreview {
  int w = 0, h = 0;
  std::vector<uint8_t> rgba;
};

// Best-effort load of the game's playable mask portraits (sprMasksBig frames)
// for the boot-screen collage. Works from a GMX project folder.
bool a30LoadMaskPreviews(const std::string& source, std::vector<A30MaskPreview>& out);
