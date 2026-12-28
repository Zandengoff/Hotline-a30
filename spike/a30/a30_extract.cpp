// a30_extract.cpp — first-run Hotline Miami A30 asset extraction.
//
// Source: the Hotline Miami PSP release zip (HotlineMiami-PSP-v*.zip from
// https://github.com/jorgechavezxyz/hotline-psp) or an extracted copy of its
// PSP/GAME/HOTLINE/data folder. Output: the private A30 data/ folder:
//
//   data/meta.bin     HMP2 pack (A30 prompt badges, A30 title wordmark)
//   data/rooms.bin    decompressed from rooms.z (byte-identical to PC prep)
//   data/gfx.bin      HMGA atlas converted from PSP 4/8-bit texture sheets
//   data/sound.z      copied from the PSP release (identical format/data)
//   data/music/*.mp3  copied unchanged (A30 audio decodes MP3 via minimp3)
//   data/music/songs.txt  PSP sample counts (name, samples, frames)
//
// The conversion mirrors spikes/a30/export_pack_a30.py + spike/gl/export_gles.py:
// PSP meta/tex pictures are decoded to RGBA, A30 prompt badges and the A30
// title logo replace the PSP versions, and pictures are deduplicated and
// packed into 1024x1024 RGBA4444/RGBA8888 atlas pages. PC prep.sh from
// data/gmx remains the full-quality path; this first-run path uses the
// already-quantized PSP textures from the release zip.
#include "a30_extract.h"
#include <zlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// small file/path helpers
// ---------------------------------------------------------------------------
bool pathExists(const std::string& p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0;
}
bool pathIsDir(const std::string& p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
bool pathIsFile(const std::string& p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
std::string joinPath(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  if (a.back() == '/') return a + b;
  return a + "/" + b;
}
std::string baseName(const std::string& p) {
  size_t e = p.find_last_not_of('/');
  if (e == std::string::npos) return p;
  size_t s = p.rfind('/', e);
  return p.substr(s == std::string::npos ? 0 : s + 1, e - (s == std::string::npos ? 0 : s + 1) + 1);
}
std::string lowerExt(const std::string& p) {
  size_t d = p.rfind('.');
  if (d == std::string::npos) return "";
  std::string e = p.substr(d);
  for (char& c : e) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  return e;
}
bool makeDirs(const std::string& p) {
  if (p.empty() || pathIsDir(p)) return true;
  size_t slash = p.find_last_of('/');
  if (slash != std::string::npos && slash > 0) {
    if (!makeDirs(p.substr(0, slash))) return false;
  }
  if (mkdir(p.c_str(), 0777) == 0) return true;
  return errno == EEXIST && pathIsDir(p);
}
bool removeTree(const std::string& p) {
  struct stat st;
  if (lstat(p.c_str(), &st) != 0) return true;
  if (S_ISDIR(st.st_mode)) {
    DIR* d = opendir(p.c_str());
    if (!d) return false;
    bool ok = true;
    for (;;) {
      struct dirent* e = readdir(d);
      if (!e) break;
      if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      if (!removeTree(joinPath(p, e->d_name))) ok = false;
    }
    closedir(d);
    return rmdir(p.c_str()) == 0 && ok;
  }
  return unlink(p.c_str()) == 0;
}
bool readWholeFile(const std::string& p, std::vector<uint8_t>& out, std::string& err) {
  FILE* f = fopen(p.c_str(), "rb");
  if (!f) { err = "cannot open " + p; return false; }
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); err = "cannot seek " + p; return false; }
  long n = ftell(f);
  if (n < 0) { fclose(f); err = "cannot size " + p; return false; }
  rewind(f);
  out.resize((size_t)n);
  bool ok = n == 0 || fread(out.data(), 1, (size_t)n, f) == (size_t)n;
  fclose(f);
  if (!ok) { err = "cannot read " + p; return false; }
  return true;
}
bool writeWholeFile(const std::string& p, const uint8_t* data, size_t n, std::string& err) {
  FILE* f = fopen(p.c_str(), "wb");
  if (!f) { err = "cannot create " + p; return false; }
  bool ok = n == 0 || fwrite(data, 1, n, f) == n;
  ok = fclose(f) == 0 && ok;
  if (!ok) err = "cannot write " + p;
  return ok;
}
std::vector<std::string> listDir(const std::string& dir, bool wantDirs) {
  std::vector<std::string> v;
  DIR* d = opendir(dir.c_str());
  if (!d) return v;
  for (;;) {
    struct dirent* e = readdir(d);
    if (!e) break;
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    std::string p = joinPath(dir, e->d_name);
    if (wantDirs ? pathIsDir(p) : pathIsFile(p)) v.push_back(e->d_name);
  }
  closedir(d);
  std::sort(v.begin(), v.end());
  return v;
}

bool rawInflate(const uint8_t* in, size_t inLen, uint8_t* out, size_t outLen, std::string& err) {
  z_stream z{};
  if (inflateInit2(&z, -15) != Z_OK) { err = "zlib init failed"; return false; }
  z.next_in = const_cast<Bytef*>(in);
  z.avail_in = (uInt)inLen;
  z.next_out = out;
  z.avail_out = (uInt)outLen;
  bool ok = false;
  for (;;) {
    int r = inflate(&z, Z_NO_FLUSH);
    if (r == Z_STREAM_END) { ok = z.total_out == outLen; break; }
    if (r != Z_OK) break;
    if (z.avail_out == 0) {
      // output full; accept only if the stream is complete
      uint8_t extra = 0;
      z.next_out = &extra;
      z.avail_out = 1;
      int r2 = inflate(&z, Z_FINISH);
      ok = (r2 == Z_STREAM_END) && (z.total_out == outLen);
      break;
    }
    if (z.avail_in == 0) break;
  }
  inflateEnd(&z);
  if (!ok) err = "compressed block is damaged";
  return ok;
}

bool zlibDecompress(const uint8_t* in, size_t inLen, size_t expected, std::vector<uint8_t>& out, std::string& err) {
  if (expected > 512u * 1024u * 1024u) { err = "compressed block is too large"; return false; }
  out.resize(expected);
  uLongf dest = (uLongf)expected;
  int r = uncompress(out.data(), &dest, in, (uLong)inLen);
  if (r != Z_OK || dest != expected) {
    err = "zlib decompression failed";
    return false;
  }
  return true;
}

bool zlibInflateDynamic(const uint8_t* in, size_t inLen, size_t maxOut, std::vector<uint8_t>& out, std::string& err) {
  z_stream z{};
  if (inflateInit(&z) != Z_OK) { err = "zlib init failed"; return false; }
  z.next_in = const_cast<Bytef*>(in);
  z.avail_in = (uInt)inLen;
  std::vector<uint8_t> buf(64 * 1024);
  out.clear();
  int r = Z_OK;
  for (;;) {
    z.next_out = buf.data();
    z.avail_out = (uInt)buf.size();
    r = inflate(&z, Z_NO_FLUSH);
    if (r != Z_OK && r != Z_STREAM_END) break;
    size_t got = buf.size() - z.avail_out;
    if (out.size() + got > maxOut) { r = Z_MEM_ERROR; break; }
    out.insert(out.end(), buf.data(), buf.data() + got);
    if (r == Z_STREAM_END) break;
    if (z.avail_in == 0 && got == 0) { r = Z_BUF_ERROR; break; }
  }
  inflateEnd(&z);
  if (r != Z_STREAM_END) { err = "zlib decompression failed"; return false; }
  return true;
}

bool loadZFileBytes(const std::vector<uint8_t>& z, std::vector<uint8_t>& out, std::string& err) {
  if (z.size() < 4) { err = "compressed file is too small"; return false; }
  uint32_t n;
  memcpy(&n, z.data(), 4);
  return zlibDecompress(z.data() + 4, z.size() - 4, n, out, err);
}

bool checkSoundZ(const uint8_t* data, size_t size, std::string& err) {
  if (size < 8) { err = "sound.z is too small"; return false; }
  uint32_t n;
  memcpy(&n, data, 4);
  if (n < 4 || n > 64u * 1024u * 1024u) { err = "sound.z has a bad header"; return false; }
  std::vector<uint8_t> body;
  if (!zlibDecompress(data + 4, size - 4, n, body, err)) { err = "sound.z is damaged"; return false; }
  if (memcmp(body.data(), "HMS2", 4) != 0) { err = "sound.z payload is not HMS2"; return false; }
  return true;
}

// ---------------------------------------------------------------------------
// minimal ZIP reader (stored + deflate, no ZIP64/encryption)
// ---------------------------------------------------------------------------
struct ZipEntry {
  std::string name;
  uint16_t method = 0;
  uint32_t crc = 0, csize = 0, usize = 0;
  uint32_t localOff = 0;
};

class ZipReader {
 public:
  ~ZipReader() { close(); }
  void close() {
    if (f) { fclose(f); f = nullptr; }
    entries.clear();
    fileSize = 0;
  }
  bool open(const std::string& path, std::string& err) {
    close();
    f = fopen(path.c_str(), "rb");
    if (!f) { err = "cannot open " + path; return false; }
    if (fseek(f, 0, SEEK_END) != 0) { err = "cannot seek " + path; close(); return false; }
    long sz = ftell(f);
    if (sz < 22) { err = path + " is not a zip file"; close(); return false; }
    fileSize = (uint64_t)sz;
    size_t tailLen = (size_t)std::min<uint64_t>(fileSize, 65557);
    std::vector<uint8_t> tail(tailLen);
    if (fseek(f, (long)(fileSize - tailLen), SEEK_SET) != 0 || fread(tail.data(), 1, tailLen, f) != tailLen) {
      err = "cannot read zip directory"; close(); return false;
    }
    const uint32_t EOCD = 0x06054b50u;
    long eocd = -1;
    for (long i = (long)tailLen - 22; i >= 0; i--) {
      if (memcmp(tail.data() + i, &EOCD, 4) == 0) { eocd = i; break; }
    }
    if (eocd < 0) { err = path + " is not a zip file"; close(); return false; }
    const uint8_t* e = tail.data() + eocd;
    uint16_t total16 = rd16(e + 10), cdSize16 = rd16(e + 12), cdOff16 = rd16(e + 16);
    uint32_t cdSize32 = rd32(e + 12), cdOff32 = rd32(e + 16);
    uint16_t disk = rd16(e + 4), cdDisk = rd16(e + 6);
    if (disk != 0 || cdDisk != 0) { err = "multi-disk zip files are not supported"; close(); return false; }
    if (total16 == 0xffff || cdSize16 == 0xffff || cdOff16 == 0xffff || cdSize32 == 0xffffffffu || cdOff32 == 0xffffffffu) {
      err = "ZIP64 archives are not supported"; close(); return false;
    }
    uint32_t total = total16, cdSize = cdSize32, cdOff = cdOff32;
    if ((uint64_t)cdOff + cdSize > fileSize) { err = "zip central directory is out of range"; close(); return false; }
    std::vector<uint8_t> cd(cdSize);
    if (fseek(f, (long)cdOff, SEEK_SET) != 0 || (cdSize && fread(cd.data(), 1, cdSize, f) != cdSize)) {
      err = "cannot read zip central directory"; close(); return false;
    }
    size_t p = 0;
    for (uint32_t i = 0; i < total; i++) {
      if (p + 46 > cd.size() || rd32(cd.data() + p) != 0x02014b50u) { err = "damaged zip central directory"; close(); return false; }
      ZipEntry ze;
      uint16_t flags = rd16(cd.data() + p + 8);
      ze.method = rd16(cd.data() + p + 10);
      ze.crc = rd32(cd.data() + p + 16);
      ze.csize = rd32(cd.data() + p + 20);
      ze.usize = rd32(cd.data() + p + 24);
      uint16_t nameLen = rd16(cd.data() + p + 28);
      uint16_t extraLen = rd16(cd.data() + p + 30);
      uint16_t commentLen = rd16(cd.data() + p + 32);
      ze.localOff = rd32(cd.data() + p + 42);
      if (p + 46 + (size_t)nameLen + extraLen + commentLen > cd.size()) { err = "damaged zip entry"; close(); return false; }
      ze.name.assign((const char*)cd.data() + p + 46, nameLen);
      if (flags & 1) { err = "encrypted zip entries are not supported"; close(); return false; }
      entries.push_back(std::move(ze));
      p += 46 + (size_t)nameLen + extraLen + commentLen;
    }
    return true;
  }
  const std::vector<ZipEntry>& list() const { return entries; }
  const ZipEntry* find(const std::string& name) const {
    for (const auto& e : entries) if (e.name == name) return &e;
    return nullptr;
  }
  bool read(const ZipEntry& ze, std::vector<uint8_t>& out, std::string& err) const {
    if (!f) { err = "zip file is closed"; return false; }
    if (ze.method != 0 && ze.method != 8) { err = "unsupported zip compression method"; return false; }
    if (ze.usize > 512u * 1024u * 1024u) { err = "zip entry is too large"; return false; }
    uint8_t lh[30];
    if (fseek(f, (long)ze.localOff, SEEK_SET) != 0 || fread(lh, 1, 30, f) != 30 || memcmp(lh, "\x50\x4b\x03\x04", 4) != 0) {
      err = "damaged zip local header for " + ze.name; return false;
    }
    uint16_t nameLen = rd16(lh + 26), extraLen = rd16(lh + 28);
    long dataOff = (long)ze.localOff + 30 + nameLen + extraLen;
    if ((uint64_t)dataOff + ze.csize > fileSize) { err = "zip entry out of range: " + ze.name; return false; }
    std::vector<uint8_t> comp(ze.csize);
    if (fseek(f, dataOff, SEEK_SET) != 0 || (ze.csize && fread(comp.data(), 1, ze.csize, f) != ze.csize)) {
      err = "cannot read zip entry " + ze.name; return false;
    }
    if (ze.method == 0) {
      if (ze.csize != ze.usize) { err = "stored zip entry size mismatch: " + ze.name; return false; }
      out = std::move(comp);
    } else {
      out.resize(ze.usize);
      if (!rawInflate(comp.data(), comp.size(), out.data(), out.size(), err)) { err = "deflate failed for " + ze.name; return false; }
    }
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, out.data(), (uInt)out.size());
    if ((uint32_t)crc != ze.crc) { err = "zip CRC mismatch for " + ze.name; return false; }
    return true;
  }
 private:
  static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
  static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  }
  FILE* f = nullptr;
  uint64_t fileSize = 0;
  std::vector<ZipEntry> entries;
};

// ---------------------------------------------------------------------------
// PSP asset source: folder PSP/GAME/HOTLINE/data or zip containing it
// ---------------------------------------------------------------------------
struct AssetSource {
  bool isZip = false;
  std::string path;      // zip path or data folder
  ZipReader zip;
  std::string prefix;    // zip entry prefix ending in '/' (e.g. PSP/GAME/HOTLINE/data/)
  std::vector<ZipEntry> files;  // zip entries under prefix, or unused for folder

  bool open(const std::string& src, std::string& err) {
    if (pathIsDir(src)) {
      isZip = false;
      path = src;
      if (!pathExists(joinPath(path, "meta.z"))) { err = "PSP data folder is missing meta.z"; return false; }
      return true;
    }
    isZip = true;
    path = src;
    if (!zip.open(src, err)) return false;
    prefix.clear();
    // Prefer the canonical PSP release path; also accept a zip whose root is data/.
    std::vector<std::string> prefixes;
    for (const auto& e : zip.list()) {
      if (e.name == "PSP/GAME/HOTLINE/data/meta.z") prefixes.insert(prefixes.begin(), "PSP/GAME/HOTLINE/data/");
      else if (endsWith(e.name, "/PSP/GAME/HOTLINE/data/meta.z")) prefixes.push_back(e.name.substr(0, e.name.size() - strlen("meta.z")));
      else if (e.name == "data/meta.z") prefixes.push_back("data/");
      else if (endsWith(e.name, "/data/meta.z")) prefixes.push_back(e.name.substr(0, e.name.size() - strlen("meta.z")));
    }
    for (const auto& pre : prefixes) {
      if (zip.find(pre + "meta.z") && zip.find(pre + "tex.z") && zip.find(pre + "rooms.z") &&
          zip.find(pre + "sound.z") && zip.find(pre + "music/songs.txt")) {
        prefix = pre;
        break;
      }
    }
    if (prefix.empty()) { err = baseName(src) + " does not contain PSP/GAME/HOTLINE/data (meta.z/tex.z/rooms.z/sound.z)"; return false; }
    for (const auto& e : zip.list()) {
      if (e.name.compare(0, prefix.size(), prefix) == 0 && e.name.size() > prefix.size() && e.name.back() != '/')
        files.push_back(e);
    }
    return true;
  }
  bool read(const std::string& rel, std::vector<uint8_t>& out, std::string& err) const {
    if (!isZip) return readWholeFile(joinPath(path, rel), out, err);
    const ZipEntry* e = zip.find(prefix + rel);
    if (!e) { err = "asset missing from " + baseName(path) + ": " + rel; return false; }
    return zip.read(*e, out, err);
  }
  std::vector<std::string> listMusic() const {
    std::vector<std::string> names;
    std::string mpre = "music/";
    if (!isZip) {
      for (const auto& n : listDir(joinPath(path, "music"), false))
        if (lowerExt(n) == ".mp3") names.push_back(n);
    } else {
      for (const auto& e : files) {
        if (e.name.size() < prefix.size() + mpre.size() ||
            e.name.compare(prefix.size(), mpre.size(), mpre) != 0) continue;
        std::string rel = e.name.substr(prefix.size());
        if (rel.find('/', mpre.size()) != std::string::npos) continue;  // not directly in music/
        if (lowerExt(rel) == ".mp3") names.push_back(rel.substr(mpre.size()));
      }
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
  }
  static bool endsWith(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
  }
};

bool looksLikePspDataDir(const std::string& dir) {
  return pathIsDir(dir) && pathIsFile(joinPath(dir, "meta.z")) && pathIsFile(joinPath(dir, "tex.z")) &&
         pathIsFile(joinPath(dir, "rooms.z")) && pathIsFile(joinPath(dir, "sound.z")) &&
         pathIsFile(joinPath(dir, "music/songs.txt"));
}

bool zipLooksLikePsp(const std::string& zipPath) {
  ZipReader z;
  std::string err;
  if (!z.open(zipPath, err)) return false;
  for (const auto& e : z.list()) {
    if (e.name == "PSP/GAME/HOTLINE/data/meta.z" || AssetSource::endsWith(e.name, "/PSP/GAME/HOTLINE/data/meta.z") ||
        e.name == "data/meta.z" || AssetSource::endsWith(e.name, "/data/meta.z")) {
      // Let AssetSource validate the rest (open scans them all anyway).
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------
// PSP meta/tex parsing and A30 conversion
// ---------------------------------------------------------------------------
struct PFrame { int x, y, w, h, pix, mask; };
struct PSprite { int w, h, ox, oy, nf, prec, l, t, r, b; std::vector<PFrame> f; };
struct PImage { int w, h, pix; };
struct PGlyph { int ch, x, y, w, h, shift, offset; };
struct PFont { int w, h, pix, ng, height; std::vector<PGlyph> g; };
struct PSheet { int at; uint16_t w, h; uint8_t lw, lh, fmt, pad; int packed; };
struct PPart { uint16_t x, y, w, h, u, v, sheet, pal; };
struct PPic { int first, n; };

struct Cur {
  const uint8_t* d = nullptr;
  size_t n = 0, p = 0;
  bool ok = true;
  int I() {
    if (!ok || p + 4 > n) { ok = false; return 0; }
    int v;
    memcpy(&v, d + p, 4);
    p += 4;
    return v;
  }
  bool skip(size_t bytes) {
    if (!ok || p + bytes > n) { ok = false; return false; }
    p += bytes;
    return true;
  }
};

struct PspMeta {
  std::vector<PSprite> sprites;
  std::vector<PImage> images;
  std::vector<PFont> fonts;
  std::vector<uint8_t> rawRoomsAndSound;  // sound lengths + room records, copied verbatim
  std::vector<uint8_t> rawMasks;          // compressed/uncompressed mask tail, copied verbatim
  int tailStart = 0;
};

bool parsePspMeta(const std::vector<uint8_t>& m, PspMeta& M, std::string& err) {
  Cur c{m.data(), m.size()};
  if ((uint32_t)c.I() != 0x32504d48u) { err = "PSP meta.z has an unexpected header"; return false; }
  int ns = c.I();
  if (!c.ok || ns < 0 || ns > 20000) { err = "PSP meta.z sprite table is damaged"; return false; }
  M.sprites.resize(ns);
  for (auto& s : M.sprites) {
    s.w = c.I(); s.h = c.I(); s.ox = c.I(); s.oy = c.I(); s.nf = c.I();
    s.prec = c.I(); s.l = c.I(); s.t = c.I(); s.r = c.I(); s.b = c.I();
    if (!c.ok || s.nf < 0 || s.nf > 10000) { err = "PSP meta.z sprite is damaged"; return false; }
    s.f.resize(s.nf);
    for (auto& f : s.f) { f.x = c.I(); f.y = c.I(); f.w = c.I(); f.h = c.I(); f.pix = c.I(); f.mask = c.I(); }
    if (!c.ok) { err = "PSP meta.z sprite frames are damaged"; return false; }
  }
  int ni = c.I();
  if (!c.ok || ni < 0 || ni > 10000) { err = "PSP meta.z image table is damaged"; return false; }
  M.images.resize(ni);
  for (auto& b : M.images) { b.w = c.I(); b.h = c.I(); b.pix = c.I(); }
  if (!c.ok) { err = "PSP meta.z image table is damaged"; return false; }
  int nf = c.I();
  if (!c.ok || nf < 0 || nf > 1000) { err = "PSP meta.z font table is damaged"; return false; }
  M.fonts.resize(nf);
  for (auto& f : M.fonts) {
    f.w = c.I(); f.h = c.I(); f.pix = c.I(); f.ng = c.I(); f.height = c.I();
    if (!c.ok || f.ng < 0 || f.ng > 1000) { err = "PSP meta.z font is damaged"; return false; }
    f.g.resize(f.ng);
    for (auto& g : f.g) { g.ch = c.I(); g.x = c.I(); g.y = c.I(); g.w = c.I(); g.h = c.I(); g.shift = c.I(); g.offset = c.I(); }
    if (!c.ok) { err = "PSP meta.z font glyphs are damaged"; return false; }
  }
  int soundStart = (int)c.p;
  int nsnd = c.I();
  if (!c.ok || nsnd < 0 || nsnd > 10000 || !c.skip((size_t)nsnd * 4)) { err = "PSP meta.z sound table is damaged"; return false; }
  int nr = c.I();
  if (!c.ok || nr < 0 || nr > 10000 || !c.skip((size_t)nr * 187 * 4)) { err = "PSP meta.z room table is damaged"; return false; }
  M.tailStart = (int)c.p;
  M.rawRoomsAndSound.assign(m.begin() + soundStart, m.begin() + M.tailStart);
  if (c.p + 4 > m.size()) { err = "PSP meta.z is missing its mask table"; return false; }
  // Validate the tail shape (plain or packed) without changing it.
  int t0 = c.I();
  if (t0 < 0) {
    int n = c.I();
    if (!c.ok || n < 0 || (size_t)n > m.size() - c.p) { err = "PSP meta.z packed mask table is damaged"; return false; }
  } else {
    if ((size_t)t0 > m.size() - c.p) { err = "PSP meta.z mask table is damaged"; return false; }
  }
  M.rawMasks.assign(m.begin() + M.tailStart, m.end());
  return true;
}

bool parsePspTex(const std::vector<uint8_t>& t, std::vector<PSheet>& sheets, std::vector<int>& palOff,
                 std::vector<PPic>& pics, std::vector<PPart>& parts, std::string& err) {
  Cur c{t.data(), t.size()};
  if (t.size() < 24 || memcmp(t.data(), "HMT2", 4) != 0) { err = "PSP tex.z has an unexpected header"; return false; }
  c.p = 4;
  int nS = c.I(), nP = c.I(), nC = c.I(), nT = c.I(), nHint = c.I();
  if (!c.ok || nS < 0 || nS > 20000 || nP < 0 || nP > 100000 || nC < 0 || nC > 100000 ||
      nT < 0 || nT > 500000 || nHint < 0 || nHint > 100000) {
    err = "PSP tex.z header is damaged"; return false;
  }
  if (!c.skip((size_t)nS * 16 + (size_t)nP * 4 + (size_t)nC * 8 + (size_t)nT * 16 + (size_t)nHint * 2)) {
    err = "PSP tex.z tables are truncated"; return false;
  }
  size_t base = ((size_t)(24 + (size_t)nS * 16 + (size_t)nP * 4 + (size_t)nC * 8 + (size_t)nT * 16 + (size_t)nHint * 2) + 63) & ~(size_t)63;
  if (base > t.size()) { err = "PSP tex.z data offset is damaged"; return false; }
  sheets.resize(nS); palOff.resize(nP); pics.resize(nC); parts.resize(nT);
  size_t p = 24;
  for (int i = 0; i < nS; i++, p += 16) {
    PSheet& s = sheets[i];
    memcpy(&s.at, t.data() + p, 4);
    memcpy(&s.w, t.data() + p + 4, 2); memcpy(&s.h, t.data() + p + 6, 2);
    s.lw = t[p + 8]; s.lh = t[p + 9]; s.fmt = t[p + 10]; s.pad = t[p + 11];
    memcpy(&s.packed, t.data() + p + 12, 4);
    if (s.w == 0 || s.h == 0 || s.fmt > 1 || s.packed < 0 || s.at < 0 || (size_t)s.at + (size_t)s.packed > t.size()) {
      err = "PSP tex.z sheet is damaged"; return false;
    }
  }
  for (int i = 0; i < nP; i++, p += 4) memcpy(&palOff[i], t.data() + p, 4);
  for (int i = 0; i < nC; i++, p += 8) { memcpy(&pics[i].first, t.data() + p, 4); memcpy(&pics[i].n, t.data() + p + 4, 4); }
  for (int i = 0; i < nT; i++, p += 16) {
    PPart& q = parts[i];
    memcpy(&q.x, t.data() + p + 0, 2); memcpy(&q.y, t.data() + p + 2, 2);
    memcpy(&q.w, t.data() + p + 4, 2); memcpy(&q.h, t.data() + p + 6, 2);
    memcpy(&q.u, t.data() + p + 8, 2); memcpy(&q.v, t.data() + p + 10, 2);
    memcpy(&q.sheet, t.data() + p + 12, 2); memcpy(&q.pal, t.data() + p + 14, 2);
  }
  // Validate palette offsets (size depends on sheet fmt; require at least 64 bytes).
  for (int i = 0; i < nP; i++) {
    if (palOff[i] < 0 || (size_t)palOff[i] + 64 > t.size()) { err = "PSP tex.z palette is damaged"; return false; }
  }
  for (const auto& q : parts) {
    if (q.sheet >= sheets.size() || q.pal >= palOff.size() || q.x + q.w > 10000 || q.y + q.h > 10000) {
      err = "PSP tex.z part table is damaged"; return false;
    }
  }
  for (const auto& pi : pics) {
    if (pi.first < 0 || pi.n < 0 || (size_t)pi.first + (size_t)pi.n > parts.size()) {
      err = "PSP tex.z picture table is damaged"; return false;
    }
  }
  return true;
}

class TexDecoder {
 public:
  const std::vector<uint8_t>& tex;
  const std::vector<PSheet>& sheets;
  const std::vector<int>& palOff;
  const std::vector<PPic>& pics;
  const std::vector<PPart>& parts;
  std::vector<uint8_t> sheetReady;
  std::vector<std::vector<uint8_t>> sheetPx;

  TexDecoder(const std::vector<uint8_t>& t, const std::vector<PSheet>& s, const std::vector<int>& po,
             const std::vector<PPic>& pi, const std::vector<PPart>& pa)
      : tex(t), sheets(s), palOff(po), pics(pi), parts(pa),
        sheetReady(s.size(), 0), sheetPx(s.size()) {}

  bool getSheet(int idx, const uint8_t*& px, size_t& size, std::string& err) {
    if (idx < 0 || idx >= (int)sheets.size()) { err = "bad texture sheet"; return false; }
    if (!sheetReady[idx]) {
      const PSheet& s = sheets[idx];
      size_t want = (size_t)s.w * s.h >> (s.fmt ? 0 : 1);
      sheetPx[idx].resize(want);
      if (!rawInflate(tex.data() + s.at, s.packed, sheetPx[idx].data(), want, err)) return false;
      sheetReady[idx] = 1;
    }
    px = sheetPx[idx].data();
    size = sheetPx[idx].size();
    return true;
  }

  bool decodePicture(int picIdx, int w, int h, std::vector<uint8_t>& out, std::string& err) {
    if (picIdx < 0 || picIdx >= (int)pics.size()) { err = "PSP picture index out of range"; return false; }
    if (w < 0 || h < 0 || (size_t)w * h > 128u * 1024u * 1024u) { err = "PSP picture is too large"; return false; }
    out.assign((size_t)w * h * 4, 0);
    const PPic& pic = pics[picIdx];
    for (int k = 0; k < pic.n; k++) {
      const PPart& q = parts[pic.first + k];
      const PSheet& s = sheets[q.sheet];
      const uint8_t* spx = nullptr;
      size_t ssize = 0;
      if (!getSheet(q.sheet, spx, ssize, err)) return false;
      const uint8_t* pal = tex.data() + palOff[q.pal];
      bool big = s.fmt != 0;
      if (big && (size_t)palOff[q.pal] + 1024 > tex.size()) { err = "PSP palette is truncated"; return false; }
      int line = big ? s.w : s.w / 2;
      if (line < 16 || (line & 15)) { err = "PSP sheet width is invalid"; return false; }
      for (int yy = 0; yy < q.h; yy++) {
        int py = q.y + yy;
        if (py < 0 || py >= h) continue;
        int V = q.v + yy;
        for (int xx = 0; xx < q.w; xx++) {
          int px = q.x + xx;
          if (px < 0 || px >= w) continue;
          int U = q.u + xx;
          int bx = big ? U : U / 2;
          size_t bi = (size_t)((V / 8) * (line / 16) + bx / 16) * 128 + (size_t)(V % 8) * 16 + (size_t)(bx % 16);
          if (bi >= ssize) { err = "PSP sheet pixel index out of range"; return false; }
          int idx = spx[bi];
          if (!big) idx = (U & 1) ? (idx >> 4) : (idx & 15);
          uint32_t c;
          memcpy(&c, pal + (size_t)idx * 4, 4);
          uint8_t* o = out.data() + ((size_t)py * w + px) * 4;
          o[0] = (uint8_t)(c & 255);
          o[1] = (uint8_t)((c >> 8) & 255);
          o[2] = (uint8_t)((c >> 16) & 255);
          o[3] = (uint8_t)((c >> 24) & 255);
        }
      }
    }
    return true;
  }
};

// ---------------------------------------------------------------------------
// A30 prompt art port (spike/a30/a30_art.py, scalar C++)
// ---------------------------------------------------------------------------
struct IconMask {
  int w = 0, h = 0;
  std::vector<uint8_t> a;   // one byte per pixel: 0/95/255 alpha
};

const char* const kLetS[4][7] = {
  {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"},  // A (Cross code 1)
  {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."},  // B (Circle code 2)
  {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"},  // X (Square code 3)
  {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."},  // Y (Triangle code 4)
};
const char* const kLetL[4][9] = {
  {"..###..", "..#.#..", ".#...#.", ".#...#.", "#.....#", "#######", "#.....#", "#.....#", "#.....#"},
  {"######.", "#.....#", "#.....#", "#.....#", "######.", "#.....#", "#.....#", "#.....#", "######."},
  {"#.....#", "#.....#", ".#...#.", "..#.#..", "...#...", "..#.#..", ".#...#.", "#.....#", "#.....#"},
  {"#.....#", "#.....#", ".#...#.", "..#.#..", "...#...", "...#...", "...#...", "...#...", "...#..."},
};
const char* const kLPix[5] = {"#....", "#....", "#....", "#....", "#####"};
const char* const kRPix[5] = {"####.", "#...#", "####.", "#..#.", "#...#"};
const char* const kOne[5] = {".#.", "##.", ".#.", ".#.", "###"};

IconMask badge(int n, int kind) {   // kind 0..3 = A,B,X,Y
  IconMask m;
  m.w = m.h = n;
  m.a.assign((size_t)n * n, 0);
  std::vector<uint8_t> on((size_t)n * n, 0);
  double c = (n - 1) / 2.0;
  double lim = (n / 2.0) * (n / 2.0) - 0.3;
  for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
    double dx = x - c, dy = y - c;
    if (dx * dx + dy * dy <= lim) on[(size_t)y * n + x] = 1;
  }
  const char* const* pat = (n >= 16) ? kLetL[kind] : kLetS[kind];
  int lh = (n >= 16) ? 9 : 7, lw = (n >= 16) ? 7 : 5;
  int oy = (n - lh) / 2, ox = (n - lw) / 2;
  for (int y = 0; y < lh; y++) for (int x = 0; x < lw; x++)
    if (pat[y][x] == '#') on[(size_t)(oy + y) * n + (ox + x)] = 0;
  for (size_t i = 0; i < on.size(); i++) m.a[i] = on[i] ? 255 : 0;
  return m;
}

IconMask shoulder(int h, bool left) {
  // g: 5 rows x 9 cols: letter (5) at 0..4, gap at 5, "1" (3) at 6..8
  const char* const* pix = left ? kLPix : kRPix;
  bool g[5][9] = {};
  for (int y = 0; y < 5; y++) {
    for (int x = 0; x < 5; x++) g[y][x] = pix[y][x] == '#';
    for (int x = 0; x < 3; x++) g[y][6 + x] = kOne[y][x] == '#';
  }
  int m = h - 5;
  if (m <= 0) return {};
  int gw = (h >= 13) ? 18 : 9;
  std::vector<uint8_t> sc((size_t)m * gw, 0);
  for (int y = 0; y < m; y++) {
    int sy = (int)((double)y * 5.0 / (double)m);   // numpy (arange(m)*5/m).astype(int)
    if (sy < 0) sy = 0;
    if (sy > 4) sy = 4;
    for (int x = 0; x < 9; x++) {
      bool v = g[sy][x];
      if (h >= 13) { sc[(size_t)y * gw + x * 2] = v; sc[(size_t)y * gw + x * 2 + 1] = v; }
      else sc[(size_t)y * gw + x] = v;
    }
  }
  IconMask im;
  im.w = gw + 8; im.h = h;
  im.a.assign((size_t)im.w * im.h, 0);
  std::vector<uint8_t> on((size_t)im.w * im.h, 1);
  int o = (h - m) / 2;
  for (int y = 0; y < m; y++) for (int x = 0; x < gw; x++)
    if (sc[(size_t)y * gw + x]) on[(size_t)(o + y) * im.w + (4 + x)] = 0;
  int cut = (h < 13) ? 3 : 4;
  for (int i = 0; i < cut; i++) {
    int k = cut - i;
    if (left) { for (int x = 0; x < k; x++) on[(size_t)i * im.w + x] = 0; }
    else { for (int x = 0; x < k; x++) on[(size_t)i * im.w + (im.w - 1 - x)] = 0; }
  }
  on[(size_t)0 * im.w + (left ? im.w - 1 : 0)] = 0;
  on[(size_t)(im.h - 1) * im.w + 0] = 0;
  on[(size_t)(im.h - 1) * im.w + (im.w - 1)] = 0;
  for (size_t i = 0; i < on.size(); i++) im.a[i] = on[i] ? 255 : 0;
  return im;
}

IconMask cross(int n, int kind) {   // kind: 0=UP,1=DOWN,2=LEFT,3=PAD
  IconMask im;
  im.w = im.h = n;
  im.a.assign((size_t)n * n, 0);
  int t = (n / 3) | 1;
  int s = (n - t) / 2;
  for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
    bool v = (x >= s && x < s + t), hh = (y >= s && y < s + t);
    im.a[(size_t)y * n + x] = (v || hh) ? 95 : 0;
  }
  if (kind == 3) {
    for (size_t i = 0; i < im.a.size(); i++) if (im.a[i]) im.a[i] = 255;
    return im;
  }
  int c = n / 2;
  std::vector<uint8_t> b((size_t)n * n, 0);
  auto setB = [&](int x, int y) {
    if (x < 0 || y < 0 || x >= n || y >= n) return;
    b[(size_t)y * n + x] = 1;
  };
  for (int i = 0; i <= s; i++)
    for (int x = c - i; x <= c + i; x++) setB(x, i);
  for (int y = s + 1; y <= c + 1; y++)
    for (int x = c - t / 4; x <= c + t / 4; x++) setB(x, y);
  for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
    bool hit = false;
    if (kind == 0) hit = b[(size_t)y * n + x];
    else if (kind == 1) hit = b[(size_t)(n - 1 - y) * n + x];       // b[::-1]
    else if (kind == 2) hit = b[(size_t)x * n + y];                 // b.T
    if (hit) im.a[(size_t)y * n + x] = 255;
  }
  return im;
}

IconMask nub(int n, int kind) {    // kind: 0=NUB, 1=NUP, 2=NDOWN, 3=NLEFT
  IconMask im;
  im.w = im.h = n;
  im.a.assign((size_t)n * n, 0);
  double c = (n - 1) / 2.0;
  double lim = (n / 2.0) * (n / 2.0) - 0.3;
  double lim2 = (n / 2.0 - 2.6) * (n / 2.0 - 2.6);
  for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
    double dx = x - c, dy = y - c, d = dx * dx + dy * dy;
    im.a[(size_t)y * n + x] = (d <= lim) ? 95 : 0;
    if (kind == 0 && d <= lim2) im.a[(size_t)y * n + x] = 255;
  }
  if (kind == 0) return im;
  int ck = (kind == 1) ? 0 : (kind == 2) ? 1 : 2;   // UP/DOWN/LEFT
  IconMask cr = cross(n, ck);
  for (size_t i = 0; i < im.a.size(); i++) if (cr.a[i] == 255) im.a[i] = 255;
  return im;
}

void appendGlyph(std::vector<uint8_t>& atlas, int& w, int& h, std::vector<PGlyph>& glyphs, int n, int shH, int bottom,
                 std::string& err) {
  int H = 0;
  for (const auto& g : glyphs) if (g.h > H) H = g.h;
  if (H <= 0) { err = "font has no glyphs"; return; }
  uint8_t bgR = atlas.size() >= 4 ? atlas[0] : 0, bgG = atlas.size() >= 4 ? atlas[1] : 0, bgB = atlas.size() >= 4 ? atlas[2] : 0;
  int rowBytes = w * 4, rowH = H + 2;
  std::vector<std::vector<uint8_t>> rows;
  struct Spec { int code; int type; };
  // order: face CROSS,CIRCLE,SQUARE,TRIANGLE; L,R; UP,DOWN,LEFT,PAD; NUB,NUP,NDOWN,NLEFT
  std::vector<std::pair<int, IconMask>> icons;
  for (int k = 0; k < 4; k++) { icons.push_back({1 + k, badge(n, k)}); }
  icons.push_back({5, shoulder(shH, true)});
  icons.push_back({6, shoulder(shH, false)});
  for (int k = 0; k < 4; k++) { icons.push_back({k == 3 ? 16 : (k == 0 ? 7 : k == 1 ? 8 : 14), cross(n, k)}); }
  for (int k = 0; k < 4; k++) { icons.push_back({k == 0 ? 15 : (k == 1 ? 17 : k == 2 ? 18 : 19), nub(n, k)}); }
  int x = w;
  for (auto& ic : icons) {
    const IconMask& m = ic.second;
    int top = (ic.first >= 5 && ic.first <= 6) ? (bottom - shH - (n - shH) / 2)
              : (bottom - n);
    if (m.w <= 0 || m.h <= 0 || top < 0 || top + m.h > H || m.w + 4 >= w) {
      err = "A30 prompt glyph does not fit its font atlas"; return;
    }
    if (x + m.w >= w) {
      std::vector<uint8_t> row((size_t)rowBytes * rowH, 0);
      for (int y = 0; y < rowH; y++) for (int xx = 0; xx < w; xx++) {
        uint8_t* p = &row[(size_t)y * rowBytes + xx * 4];
        p[0] = bgR; p[1] = bgG; p[2] = bgB; p[3] = 0;
      }
      rows.push_back(std::move(row));
      x = 2;
    }
    std::vector<uint8_t>& row = rows.back();
    for (int yy = 0; yy < m.h; yy++) for (int xx = 0; xx < m.w; xx++) {
      uint8_t* p = &row[(size_t)(1 + top + yy) * rowBytes + (x + xx) * 4];
      p[0] = 255; p[1] = 255; p[2] = 255; p[3] = m.a[(size_t)yy * m.w + xx];
    }
    PGlyph g;
    g.ch = ic.first; g.x = x;
    g.y = h + (int)(rows.size() - 1) * rowH + 1;
    g.w = m.w; g.h = H; g.shift = m.w + 2; g.offset = 1;
    glyphs.push_back(g);
    x += m.w + 2;
  }
  std::vector<uint8_t> out;
  out.reserve((size_t)w * (h + (int)rows.size() * rowH) * 4);
  out.insert(out.end(), atlas.begin(), atlas.begin() + (size_t)w * h * 4);
  for (auto& r : rows) out.insert(out.end(), r.begin(), r.end());
  atlas.swap(out);
  h += (int)rows.size() * rowH;
}

// ---- A30 title logo (port of a30_art.logo()) ----
struct HiRes {
  int W, H;
  std::vector<uint8_t> p;
  HiRes(int w, int h) : W(w), H(h), p((size_t)w * h, 0) {}
  void set(int x, int y, uint8_t v) { if (x >= 0 && y >= 0 && x < W && y < H) p[(size_t)y * W + x] = v; }
  void poly(const std::vector<std::pair<double, double>>& pts, uint8_t v, int S) {
    if (pts.size() < 3) return;
    double minx = 1e9, maxx = -1e9, miny = 1e9, maxy = -1e9;
    for (auto& q : pts) {
      double X = q.first * S, Y = q.second * S;
      minx = std::min(minx, X); maxx = std::max(maxx, X);
      miny = std::min(miny, Y); maxy = std::max(maxy, Y);
    }
    int x0 = std::max(0, (int)std::floor(minx - 1)), x1 = std::min(W - 1, (int)std::ceil(maxx + 1));
    int y0 = std::max(0, (int)std::floor(miny - 1)), y1 = std::min(H - 1, (int)std::ceil(maxy + 1));
    // even-odd point-in-polygon at pixel centres (PIL polygon covers pixel centres)
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
      double px = x + 0.5, py = y + 0.5;
      bool in = false;
      for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++) {
        double xi = pts[i].first * S, yi = pts[i].second * S;
        double xj = pts[j].first * S, yj = pts[j].second * S;
        bool cross = ((yi > py) != (yj > py)) &&
                     (px < (xj - xi) * (py - yi) / (yj - yi) + xi);
        if (cross) in = !in;
      }
      if (in) set(x, y, v);
    }
  }
  void rect(double x0, double y0, double x1, double y1, uint8_t v, int S) {
    poly({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, v, S);
  }
  void ellipse(double x0, double y0, double x1, double y1, uint8_t v, int S) {
    double X0 = x0 * S, Y0 = y0 * S, X1 = x1 * S, Y1 = y1 * S;
    // PIL ellipse bounding box is inclusive of endpoints; use a tiny outward pad
    double cx = (X0 + X1) / 2.0, cy = (Y0 + Y1) / 2.0;
    double rx = (X1 - X0) / 2.0 + 0.5, ry = (Y1 - Y0) / 2.0 + 0.5;
    int ix0 = std::max(0, (int)std::floor(X0) - 1), ix1 = std::min(W - 1, (int)std::ceil(X1) + 1);
    int iy0 = std::max(0, (int)std::floor(Y0) - 1), iy1 = std::min(H - 1, (int)std::ceil(Y1) + 1);
    for (int y = iy0; y <= iy1; y++) for (int x = ix0; x <= ix1; x++) {
      double dx = (x + 0.5 - cx) / rx, dy = (y + 0.5 - cy) / ry;
      if (dx * dx + dy * dy <= 1.0) set(x, y, v);
    }
  }
};

std::vector<uint8_t> makeA30Logo(int w, int h) {
  const int S = 8, T = 13, B = 62, s = 9, b = 14;
  HiRes im(w * S, h * S);
  auto Q = [&](double x0, double y0, double x1, double y1, uint8_t c = 1) { im.rect(x0, y0, x1, y1, c, S); };
  auto P = [&](std::vector<std::pair<double, double>> pts, uint8_t c = 1) { im.poly(pts, c, S); };
  auto H = [&](double x, double ww) { Q(x, T, x + s, B); Q(x + ww - s, T, x + ww, B); Q(x, 30, x + ww, 43); };
  auto O = [&](double x, double ww) {
    im.ellipse(x, T - 1, x + ww, B + 1, 1, S);
    im.ellipse(x + s, T + 12, x + ww - s, B - 12, 0, S);
  };
  auto Tt = [&](double x, double ww) {
    double c = x + ww / 2;
    Q(x, T, x + ww, T + b);
    P({{c - s / 2.0, T}, {c + s / 2.0, T}, {c + s / 2.0, 77}, {c - s / 2.0, 73}});
  };
  auto Ll = [&](double x, double ww) { Q(x, T, x + s, B); Q(x, B - b, x + ww, B); };
  auto I = [&](double x, double ww) { Q(x, T, x + ww, B); };
  auto N = [&](double x, double ww) {
    Q(x, T, x + s, B); Q(x + ww - s, T, x + ww, B);
    P({{x, T}, {x + s + 1, T}, {x + ww, B}, {x + ww - s - 1, B}});
  };
  auto E = [&](double x, double ww) {
    Q(x, T, x + s, B); Q(x, T, x + ww, T + 12); Q(x, 31, x + ww - 3, 43); Q(x, B - 12, x + ww, B);
  };
  auto M = [&](double x, double ww, double f0, double f1, double f2, double f3) {
    double c = x + ww / 2;
    P({{x, T}, {x + s, T}, {x + s, B + f1}, {x, B + f0}});
    P({{x + ww - s, T}, {x + ww, T}, {x + ww, B + f3}, {x + ww - s, B + f2}});
    P({{x, T}, {x + s + 2, T}, {c, 36}, {x + ww - s - 2, T}, {x + ww, T}, {c + 4, 54}, {c - 4, 54}});
  };
  auto A = [&](double x, double ww) {
    P({{x + ww / 2.0 - 8, T}, {x + ww / 2.0 + 8, T}, {x + ww, B}, {x + ww - s - .5, B},
       {x + ww - s - 2.5, 52}, {x + s + 2.5, 52}, {x + s + .5, B}, {x, B}});
    double c = x + ww / 2;
    P({{c - 1, T + 13}, {c + 1, T + 13}, {c + 4, 41}, {c - 4, 41}}, 0);
  };
  struct L { int kind, ww, gap; };
  const L seq[] = {
    {0, 30, 3}, {1, 31, 2}, {2, 28, 2}, {3, 23, 3}, {4, s + 1, 3}, {5, 31, 3}, {6, 24, 16},
    {7, 39, 3}, {4, s + 1, 2}, {8, 34, 2}, {9, 39, 3}, {4, s + 1, 0},
  };
  double x = 24;
  for (const auto& q : seq) {
    switch (q.kind) {
      case 0: H(x, q.ww); break;
      case 1: O(x, q.ww); break;
      case 2: Tt(x, q.ww); break;
      case 3: Ll(x, q.ww); break;
      case 4: I(x, q.ww); break;
      case 5: N(x, q.ww); break;
      case 6: E(x, q.ww); break;
      case 7: M(x, q.ww, 0, 0, 0, 0); break;
      case 8: A(x, q.ww); break;
      case 9: M(x, q.ww, 15, 11, 8, 4); break;
    }
    x += q.ww + q.gap;
  }
  std::vector<uint8_t> out((size_t)w * h * 4, 0);
  for (int y = 0; y < h; y++) for (int xx = 0; xx < w; xx++) {
    int cnt = 0;
    for (int sy = 0; sy < S; sy++) for (int sx = 0; sx < S; sx++)
      if (im.p[(size_t)(y * S + sy) * im.W + xx * S + sx]) cnt++;
    // Python: Image.resize(BOX) ~ floor/round average, threshold > 127 -> > half coverage
    if (cnt >= (S * S) / 2) {
      uint8_t* o = &out[((size_t)y * w + xx) * 4];
      o[0] = o[1] = o[2] = o[3] = 255;
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// meta writer + atlas builder
// ---------------------------------------------------------------------------
void putI(std::vector<uint8_t>& v, int x) {
  uint8_t b[4] = {(uint8_t)(x & 255), (uint8_t)((x >> 8) & 255), (uint8_t)((x >> 16) & 255), (uint8_t)((unsigned)x >> 24)};
  v.insert(v.end(), b, b + 4);
}

struct ContentU {
  int w = 0, h = 0;
  bool hi = false;
  std::vector<uint8_t> data;
};
struct PicRef {
  int pixOff = 0, w = 0, h = 0, cid = -1;
};

uint64_t hashBytes(const uint8_t* p, size_t n, uint64_t h = 1469598103934665603ULL) {
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ULL; }
  return h;
}

struct AtlasBuilder {
  std::vector<ContentU> contents;
  std::unordered_map<uint64_t, std::vector<int>> buckets;
  std::vector<PicRef> refs;

  void addRef(int pixOff, int w, int h, std::vector<uint8_t>&& rgba, bool hi) {
    if (w <= 0 || h <= 0) return;
    uint64_t h0 = hashBytes((const uint8_t*)&w, sizeof w);
    h0 = hashBytes((const uint8_t*)&h, sizeof h, h0);
    h0 = hashBytes(rgba.data(), rgba.size(), h0);
    int cid = -1;
    auto& b = buckets[h0];
    for (int id : b) {
      ContentU& c = contents[id];
      if (c.w == w && c.h == h && c.data.size() == rgba.size() &&
          memcmp(c.data.data(), rgba.data(), rgba.size()) == 0) { cid = id; break; }
    }
    if (cid < 0) {
      cid = (int)contents.size();
      ContentU c;
      c.w = w; c.h = h; c.hi = hi; c.data = std::move(rgba);
      contents.push_back(std::move(c));
      b.push_back(cid);
    } else if (hi) {
      contents[cid].hi = true;
    }
    PicRef r; r.pixOff = pixOff; r.w = w; r.h = h; r.cid = cid;
    refs.push_back(r);
  }
};

struct PackedPos {
  int page = 0, x = 0, y = 0;
};

bool buildAtlas(const AtlasBuilder& ab, const std::string& outPath, A30ExtractUi* ui, int pct0, int pct1, std::string& err) {
  const int W = 1024, H = 1024, pad = 1;
  int nC = (int)ab.contents.size();
  std::vector<std::pair<int, int>> dims(nC);
  std::vector<int> grp[2];
  for (int i = 0; i < nC; i++) {
    dims[i] = {ab.contents[i].w, ab.contents[i].h};
    int fmt = ab.contents[i].hi ? 1 : 0;
    grp[fmt].push_back(i);
  }
  struct Page { int fmt; std::vector<int> members; };
  std::vector<Page> pages;
  std::vector<PackedPos> pos(nC);
  for (int fmt = 0; fmt < 2; fmt++) {
    std::vector<int>& ids = grp[fmt];
    if (ids.empty()) continue;
    std::vector<int> order(ids.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
      const auto& A = dims[ids[a]], B = dims[ids[b]];
      if (A.second != B.second) return A.second > B.second;
      if (A.first != B.first) return A.first > B.first;
      return a < b;
    });
    Page cur; cur.fmt = fmt;
    int x = 0, y = 0, rowh = 0;
    auto flush = [&]() { if (!cur.members.empty()) { pages.push_back(std::move(cur)); cur.members.clear(); } };
    for (int oi : order) {
      int id = ids[oi];
      int w = dims[id].first, h = dims[id].second;
      if (w > W || h > H) { err = "a picture is too large for the 1024x1024 atlas page"; return false; }
      if (x + w > W) { x = 0; y += rowh + pad; rowh = 0; }
      if (y + h > H) { flush(); x = y = rowh = 0; }
      pos[id].page = (int)pages.size();
      pos[id].x = x; pos[id].y = y;
      cur.members.push_back(id);
      x += w + pad;
      rowh = std::max(rowh, h);
    }
    flush();
  }
  int nP = (int)pages.size();
  int nPics = (int)ab.refs.size();
  std::vector<uint32_t> pageOff(nP), pageSize(nP);
  uint32_t curOff = (uint32_t)((32 + (size_t)nP * 16 + (size_t)nPics * 16 + 3) & ~3u);
  for (int i = 0; i < nP; i++) {
    uint32_t sz = (uint32_t)((size_t)W * H * (pages[i].fmt == 0 ? 2 : 4));
    pageOff[i] = curOff; pageSize[i] = sz;
    curOff += (sz + 3) & ~3u;
  }
  FILE* f = fopen(outPath.c_str(), "wb");
  if (!f) { err = "cannot create " + outPath; return false; }
  auto wr = [&](const void* p, size_t n) { return n == 0 || fwrite(p, 1, n, f) == n; };
  bool ok = true;
  // header
  uint8_t hdr[32] = {};
  memcpy(hdr, "HMGA", 4);
  uint32_t ver = 1, np = (uint32_t)nP, npi = (uint32_t)nPics, pagesOff = 32, picsOff = 32 + (uint32_t)nP * 16, flags = 0, res = 0;
  memcpy(hdr + 4, &ver, 4); memcpy(hdr + 8, &np, 4); memcpy(hdr + 12, &npi, 4);
  memcpy(hdr + 16, &pagesOff, 4); memcpy(hdr + 20, &picsOff, 4); memcpy(hdr + 24, &flags, 4); memcpy(hdr + 28, &res, 4);
  ok = wr(hdr, sizeof hdr);
  // page table
  for (int i = 0; ok && i < nP; i++) {
    uint8_t rec[16] = {};
    uint32_t off = pageOff[i], sz = pageSize[i];
    uint16_t w = W, h = H;
    uint8_t fmt = (uint8_t)pages[i].fmt;
    memcpy(rec + 0, &off, 4); memcpy(rec + 4, &sz, 4); memcpy(rec + 8, &w, 2); memcpy(rec + 10, &h, 2); rec[12] = fmt;
    ok = wr(rec, 16);
  }
  // picture table sorted by pixOff
  std::vector<const PicRef*> sorted;
  sorted.reserve(ab.refs.size());
  for (const auto& r : ab.refs) sorted.push_back(&r);
  std::sort(sorted.begin(), sorted.end(), [](const PicRef* a, const PicRef* b) { return a->pixOff < b->pixOff; });
  for (size_t i = 0; ok && i < sorted.size(); i++) {
    const PicRef& r = *sorted[i];
    const PackedPos& pp = pos[r.cid];
    uint8_t rec[16] = {};
    int32_t po = r.pixOff;
    uint16_t page = (uint16_t)pp.page, x = (uint16_t)pp.x, y = (uint16_t)pp.y, w = (uint16_t)r.w, h = (uint16_t)r.h;
    memcpy(rec + 0, &po, 4); memcpy(rec + 4, &page, 2); memcpy(rec + 6, &x, 2); memcpy(rec + 8, &y, 2);
    memcpy(rec + 10, &w, 2); memcpy(rec + 12, &h, 2);
    ok = wr(rec, 16);
  }
  if (fclose(f) != 0) ok = false;
  if (!ok) { err = "cannot write " + outPath; return false; }

  // Append page pixel data in a second pass (header/tables already written).
  f = fopen(outPath.c_str(), "r+b");
  if (!f) { err = "cannot reopen " + outPath; return false; }
  for (int pi = 0; ok && pi < nP; pi++) {
    if (ui) {
      int pct = pct0 + (int)((int64_t)(pct1 - pct0) * pi / std::max(1, nP));
      ui->update("Building texture atlas", pct, nullptr);
      if (ui->cancelled()) { ok = false; err = "extraction cancelled"; break; }
    }
    if (fseek(f, (long)pageOff[pi], SEEK_SET) != 0) { ok = false; break; }
    int fmt = pages[pi].fmt;
    size_t rowBytes = (size_t)W * (fmt == 0 ? 2 : 4);
    std::vector<uint8_t> buf(rowBytes, 0);
    std::vector<int> members = pages[pi].members;
    for (int y = 0; y < H && ok; y++) {
      memset(buf.data(), 0, rowBytes);
      for (int id : members) {
        const ContentU& c = ab.contents[id];
        const PackedPos& pp = pos[id];
        if (y < pp.y || y >= pp.y + c.h) continue;
        int sy = y - pp.y;
        const uint8_t* src = c.data.data() + (size_t)sy * c.w * 4;
        if (fmt == 1) {
          memcpy(buf.data() + (size_t)pp.x * 4, src, (size_t)c.w * 4);
        } else {
          uint16_t* dst = (uint16_t*)(buf.data() + (size_t)pp.x * 2);
          for (int x = 0; x < c.w; x++) {
            uint32_t r = src[x * 4 + 0], g = src[x * 4 + 1], b = src[x * 4 + 2], a = src[x * 4 + 3];
            uint32_t qr = (r * 15 + 127) / 255, qg = (g * 15 + 127) / 255, qb = (b * 15 + 127) / 255, qa = (a * 15 + 127) / 255;
            uint16_t v = (uint16_t)((qr << 12) | (qg << 8) | (qb << 4) | qa);
            dst[x] = v;
          }
        }
      }
      ok = wr(buf.data(), rowBytes);
    }
    if (ok) {
      size_t padn = (4 - (pageSize[pi] & 3)) & 3;
      if (padn) { uint8_t z[4] = {0, 0, 0, 0}; ok = wr(z, padn); }
    }
  }
  if (fclose(f) != 0) ok = false;
  if (!ok) { if (err.empty()) err = "cannot write " + outPath; return false; }
  if (ui) ui->update("Building texture atlas", pct1, nullptr);
  return true;
}

// ---------------------------------------------------------------------------
// PSP -> A30 meta + atlas conversion
// ---------------------------------------------------------------------------
bool convertMetaAndAtlas(const std::vector<uint8_t>& pspMetaRaw, const std::vector<uint8_t>& pspTexRaw,
                         const std::string& metaOutPath, const std::string& gfxOutPath,
                         A30ExtractUi* ui, std::string& err) {
  PspMeta M;
  if (!parsePspMeta(pspMetaRaw, M, err)) return false;
  std::vector<PSheet> sheets; std::vector<int> palOff; std::vector<PPic> pics; std::vector<PPart> parts;
  if (!parsePspTex(pspTexRaw, sheets, palOff, pics, parts, err)) return false;
  TexDecoder dec(pspTexRaw, sheets, palOff, pics, parts);

  // Find sprTitle: 400x78, origin 200/44, bbox 17/12..380/77 (same as A30 meta).
  int titleIdx = -1;
  for (int i = 0; i < (int)M.sprites.size(); i++) {
    const PSprite& s = M.sprites[i];
    if (s.w == 400 && s.h == 78 && s.ox == 200 && s.oy == 44 && s.nf >= 4 &&
        s.l == 17 && s.t == 12 && s.r == 380 && s.b == 77) { titleIdx = i; break; }
  }
  if (titleIdx < 0) { err = "PSP asset pack does not contain the expected title sprite (sprTitle)"; return false; }

  AtlasBuilder ab;
  std::vector<uint8_t> metaOut;
  metaOut.reserve(pspMetaRaw.size() + 1024);
  putI(metaOut, 0x32504d48);
  putI(metaOut, (int)M.sprites.size());
  int pixelCursor = 0;   // in pixels, like export_pack_a30.py's npix

  auto allocPicture = [&](int w, int h, std::vector<uint8_t>&& rgba, bool hi) -> int {
    int off = pixelCursor;
    if (w > 0 && h > 0) {
      ab.addRef(off, w, h, std::move(rgba), hi);
      pixelCursor += w * h;
    }
    return off;
  };

  std::vector<uint8_t> a30Logo = makeA30Logo(400, 78);
  // Work out the title crop boxes (same rule as export_pack_a30.py: vis = any channel != 0).
  struct Crop { int x, y, w, h; };
  std::vector<Crop> titleCrops(M.sprites[titleIdx].f.size());
  std::vector<std::vector<uint8_t>> titleFrames(M.sprites[titleIdx].f.size());
  for (size_t fi = 0; fi < titleCrops.size(); fi++) {
    bool useLogo = (fi == 0 || fi == 3);
    std::vector<uint8_t> frame(useLogo ? a30Logo : std::vector<uint8_t>((size_t)400 * 78 * 4, 0));
    int x0 = 400, y0 = 78, x1 = -1, y1 = -1;
    for (int y = 0; y < 78; y++) for (int x = 0; x < 400; x++) {
      const uint8_t* p = &frame[((size_t)y * 400 + x) * 4];
      if (p[0] | p[1] | p[2] | p[3]) {
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
      }
    }
    if (x1 < x0 || y1 < y0) { titleCrops[fi] = {0, 0, 0, 0}; titleFrames[fi].clear(); }
    else {
      int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
      titleCrops[fi] = {x0, y0, cw, ch};
      std::vector<uint8_t> crop((size_t)cw * ch * 4);
      for (int y = 0; y < ch; y++)
        memcpy(&crop[(size_t)y * cw * 4], &frame[((size_t)(y0 + y) * 400 + x0) * 4], (size_t)cw * 4);
      titleFrames[fi] = std::move(crop);
    }
  }

  for (int si = 0; si < (int)M.sprites.size(); si++) {
    const PSprite& s = M.sprites[si];
    putI(metaOut, s.w); putI(metaOut, s.h); putI(metaOut, s.ox); putI(metaOut, s.oy);
    putI(metaOut, s.nf); putI(metaOut, s.prec); putI(metaOut, s.l); putI(metaOut, s.t); putI(metaOut, s.r); putI(metaOut, s.b);
    for (int fi = 0; fi < s.nf; fi++) {
      if (si == titleIdx) {
        const Crop& c = titleCrops[fi];
        int off = allocPicture(c.w, c.h, std::vector<uint8_t>(titleFrames[fi]), false);
        putI(metaOut, c.x); putI(metaOut, c.y); putI(metaOut, c.w); putI(metaOut, c.h);
        putI(metaOut, off); putI(metaOut, -1);
      } else {
        const PFrame& f = s.f[fi];
        std::vector<uint8_t> rgba;
        if (!dec.decodePicture(f.pix, f.w, f.h, rgba, err)) return false;
        int off = allocPicture(f.w, f.h, std::move(rgba), false);
        putI(metaOut, f.x); putI(metaOut, f.y); putI(metaOut, f.w); putI(metaOut, f.h);
        putI(metaOut, off); putI(metaOut, f.mask);
      }
    }
    if (ui && (si % 24) == 0) {
      int pct = 30 + (int)(35LL * si / std::max(1, (int)M.sprites.size()));
      ui->update("Decoding game pictures", pct, "sprites");
      if (ui->cancelled()) { err = "extraction cancelled"; return false; }
    }
  }
  // Backgrounds
  putI(metaOut, (int)M.images.size());
  for (const auto& b : M.images) {
    std::vector<uint8_t> rgba;
    if (!dec.decodePicture(b.pix, b.w, b.h, rgba, err)) return false;
    int off = allocPicture(b.w, b.h, std::move(rgba), true);
    putI(metaOut, b.w); putI(metaOut, b.h); putI(metaOut, off);
  }
  if (ui) {
    ui->update("Decoding game pictures", 53, "backgrounds");
    if (ui->cancelled()) { err = "extraction cancelled"; return false; }
  }
  // Fonts
  putI(metaOut, (int)M.fonts.size());
  for (int fi = 0; fi < (int)M.fonts.size(); fi++) {
    const PFont& pf = M.fonts[fi];
    std::vector<uint8_t> atlas;
    if (!dec.decodePicture(pf.pix, pf.w, pf.h, atlas, err)) return false;
    int w = pf.w, h = pf.h;
    std::vector<PGlyph> glyphs = pf.g;
    bool hasPrompt = false;
    int minPromptY = std::numeric_limits<int>::max();
    for (const auto& g : glyphs) if (g.ch > 0 && g.ch < 32) { hasPrompt = true; minPromptY = std::min(minPromptY, g.y); }
    if (hasPrompt) {
      int origH = minPromptY - 1;
      if (origH <= 0 || origH > h) { err = "PSP font prompt rows have unexpected coordinates"; return false; }
      std::vector<uint8_t> top((size_t)w * origH * 4);
      memcpy(top.data(), atlas.data(), top.size());
      atlas.swap(top);
      h = origH;
      std::vector<PGlyph> keep;
      for (const auto& g : glyphs) if (!(g.ch > 0 && g.ch < 32)) keep.push_back(g);
      glyphs.swap(keep);
      // Infer the font from the PSP badge width (font names are not in meta.bin).
      int badgeW = 0;
      for (const auto& g : pf.g) if (g.ch == 1) { badgeW = g.w; break; }
      int n, shH, bottom;
      if (badgeW == 17) { n = 17; shH = 15; bottom = 20; }        // fntMenu
      else if (badgeW == 13) { n = 13; shH = 11; bottom = 15; }   // fntScore / fntScoreUpdate
      else { err = "unknown PSP prompt font (badge width)"; return false; }
      appendGlyph(atlas, w, h, glyphs, n, shH, bottom, err);
      if (!err.empty()) return false;
    }
    int off = allocPicture(w, h, std::move(atlas), true);
    putI(metaOut, w); putI(metaOut, h); putI(metaOut, off); putI(metaOut, (int)glyphs.size()); putI(metaOut, pf.height);
    for (const auto& g : glyphs) {
      putI(metaOut, g.ch); putI(metaOut, g.x); putI(metaOut, g.y); putI(metaOut, g.w);
      putI(metaOut, g.h); putI(metaOut, g.shift); putI(metaOut, g.offset);
    }
  }
  // Sound lengths + room records (verbatim) + masks tail (verbatim)
  metaOut.insert(metaOut.end(), M.rawRoomsAndSound.begin(), M.rawRoomsAndSound.end());
  metaOut.insert(metaOut.end(), M.rawMasks.begin(), M.rawMasks.end());
  if (!writeWholeFile(metaOutPath, metaOut.data(), metaOut.size(), err)) return false;
  // Drop decoded sheets before atlas packing to keep device RAM comfortable.
  dec.sheetPx.clear(); dec.sheetPx.shrink_to_fit();
  if (ui) {
    int pct = 55;
    ui->update("Building texture atlas", pct, nullptr);
    if (ui->cancelled()) { err = "extraction cancelled"; return false; }
  }
  return buildAtlas(ab, gfxOutPath, ui, 55, 94, err);
}

// ---------------------------------------------------------------------------
// rooms.z -> rooms.bin
// ---------------------------------------------------------------------------
bool convertRooms(const std::vector<uint8_t>& roomsZ, const std::string& outPath, std::string& err) {
  if (roomsZ.size() < 4) { err = "rooms.z is too small"; return false; }
  uint32_t n;
  memcpy(&n, roomsZ.data(), 4);
  if (n == 0 || n > 4096) { err = "rooms.z has an unexpected room count"; return false; }
  if (roomsZ.size() < 4 + (size_t)n * 8) { err = "rooms.z directory is truncated"; return false; }
  FILE* f = fopen(outPath.c_str(), "wb");
  if (!f) { err = "cannot create " + outPath; return false; }
  bool ok = true;
  for (uint32_t i = 0; ok && i < n; i++) {
    uint32_t off, sz;
    memcpy(&off, roomsZ.data() + 4 + (size_t)i * 8, 4);
    memcpy(&sz, roomsZ.data() + 4 + (size_t)i * 8 + 4, 4);
    if ((uint64_t)off + sz > roomsZ.size() || sz == 0) { ok = false; err = "rooms.z room block is truncated"; break; }
    std::vector<uint8_t> room;
    if (!zlibInflateDynamic(roomsZ.data() + off, sz, 64u * 1024u * 1024u, room, err)) {
      ok = false; err = "rooms.z room block is damaged"; break;
    }
    if (room.empty() || fwrite(room.data(), 1, room.size(), f) != room.size()) {
      ok = false; err = "cannot write rooms.bin"; break;
    }
  }
  if (fclose(f) != 0 && ok) { ok = false; err = "cannot write rooms.bin"; }
  if (!ok) unlink(outPath.c_str());
  return ok;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool a30DataReady(const std::string& gameDir) {
  const char* need[] = {
    "data/meta.bin", "data/rooms.bin", "data/gfx.bin", "data/sound.z", "data/music/songs.txt",
  };
  for (const char* rel : need) if (!pathIsFile(joinPath(gameDir, rel))) return false;
  return true;
}

std::string a30FindPspAssets(const std::string& gameDir) {
  std::string folder = joinPath(gameDir, "PSP/GAME/HOTLINE/data");
  if (looksLikePspDataDir(folder)) return folder;
  // Also accept an extracted folder whose root holds data/ directly (rare).
  const std::string dirs[] = {gameDir, joinPath(gameDir, "..")};
  for (const auto& d : dirs) {
    for (const auto& n : listDir(d, false)) {
      if (lowerExt(n) != ".zip") continue;
      std::string p = joinPath(d, n);
      if (zipLooksLikePsp(p)) return p;
    }
  }
  return "";
}

A30ExtractResult a30RunPspExtract(const std::string& gameDir, const std::string& source, A30ExtractUi* ui) {
  A30ExtractResult res;
  auto fail = [&](const std::string& what) { res.ok = false; res.error = what; return res; };
  auto report = [&](const char* stage, int pct, const char* sub) {
    if (ui) ui->update(stage, pct, sub);
  };
  if (ui && ui->cancelled()) return fail("extraction cancelled");
  AssetSource src;
  std::string err;
  if (!src.open(source, err)) return fail(err);
  res.sourceName = baseName(source);
  report("Reading PSP release", 3, res.sourceName.c_str());

  // Copy/convert into a sibling temporary directory; install only after checks.
  std::string tmp = joinPath(gameDir, ".hotline-firstrun-tmp");
  std::string tmpData = joinPath(tmp, "data");
  removeTree(tmp);
  if (!makeDirs(joinPath(tmpData, "music"))) return fail("cannot create temporary directory next to " + gameDir);

  // 1. small PSP data files
  std::vector<uint8_t> metaZ, texZ, roomsZ, soundZ, songsTxt;
  if (!src.read("meta.z", metaZ, err) || !src.read("tex.z", texZ, err) ||
      !src.read("rooms.z", roomsZ, err) || !src.read("sound.z", soundZ, err) ||
      !src.read("music/songs.txt", songsTxt, err)) {
    removeTree(tmp); return fail(err);
  }
  if (ui && ui->cancelled()) { removeTree(tmp); return fail("extraction cancelled"); }

  // 2. music + songs.txt
  report("Copying music", 8, "music");
  std::vector<std::string> mp3s = src.listMusic();
  if (mp3s.empty()) { removeTree(tmp); return fail("PSP release contains no music/*.mp3 files"); }
  std::string songsText((const char*)songsTxt.data(), songsTxt.size());
  // Validate songs.txt names against the extracted MP3s.
  {
    size_t p = 0;
    std::vector<std::string> listed;
    while (p < songsText.size()) {
      size_t e = songsText.find('\n', p);
      if (e == std::string::npos) e = songsText.size();
      std::string line = songsText.substr(p, e - p);
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
      if (!line.empty()) {
        char name[80] = {};
        unsigned samples = 0, frames = 0;
        if (sscanf(line.c_str(), "%79s %u %u", name, &samples, &frames) != 3 || !name[0] || samples == 0) {
          removeTree(tmp); return fail("PSP music/songs.txt is malformed");
        }
        listed.push_back(name);
      }
      p = e + 1;
    }
    if (listed.empty()) { removeTree(tmp); return fail("PSP music/songs.txt is empty"); }
    for (const auto& name : listed) {
      if (std::find(mp3s.begin(), mp3s.end(), name + ".mp3") == mp3s.end()) {
        removeTree(tmp); return fail("PSP release is missing music/" + name + ".mp3");
      }
    }
  }
  for (size_t i = 0; i < mp3s.size(); i++) {
    if (ui && ui->cancelled()) { removeTree(tmp); return fail("extraction cancelled"); }
    std::vector<uint8_t> data;
    if (!src.read("music/" + mp3s[i], data, err)) { removeTree(tmp); return fail(err); }
    if (data.size() < 4) { removeTree(tmp); return fail("music/" + mp3s[i] + " is empty or damaged"); }
    if (!writeWholeFile(joinPath(tmpData, "music/" + mp3s[i]), data.data(), data.size(), err)) { removeTree(tmp); return fail(err); }
    int pct = 8 + (int)(14LL * (i + 1) / mp3s.size());
    report("Copying music", pct, mp3s[i].c_str());
  }
  if (!writeWholeFile(joinPath(tmpData, "music/songs.txt"), songsTxt.data(), songsTxt.size(), err)) { removeTree(tmp); return fail(err); }

  // 3. rooms.bin and sound.z
  if (ui && ui->cancelled()) { removeTree(tmp); return fail("extraction cancelled"); }
  report("Converting rooms and sounds", 24, nullptr);
  if (!convertRooms(roomsZ, joinPath(tmpData, "rooms.bin"), err)) { removeTree(tmp); return fail(err); }
  if (!checkSoundZ(soundZ.data(), soundZ.size(), err)) { removeTree(tmp); return fail(err); }
  if (!writeWholeFile(joinPath(tmpData, "sound.z"), soundZ.data(), soundZ.size(), err)) { removeTree(tmp); return fail(err); }

  // 4. meta.bin + gfx.bin from meta.z + tex.z
  if (ui && ui->cancelled()) { removeTree(tmp); return fail("extraction cancelled"); }
  report("Decoding game pictures", 26, "meta.z");
  std::vector<uint8_t> pspMeta, pspTex;
  if (!loadZFileBytes(metaZ, pspMeta, err)) { removeTree(tmp); return fail("meta.z: " + err); }
  if (!loadZFileBytes(texZ, pspTex, err)) { removeTree(tmp); return fail("tex.z: " + err); }
  if (!convertMetaAndAtlas(pspMeta, pspTex, joinPath(tmpData, "meta.bin"), joinPath(tmpData, "gfx.bin"), ui, err)) {
    removeTree(tmp); return fail(err);
  }
  // free input buffers before installing
  metaZ.clear(); metaZ.shrink_to_fit(); texZ.clear(); texZ.shrink_to_fit();
  pspMeta.clear(); pspMeta.shrink_to_fit(); pspTex.clear(); pspTex.shrink_to_fit();

  // 5. validate output files
  report("Verifying prepared data", 96, nullptr);
  if (ui && ui->cancelled()) { removeTree(tmp); return fail("extraction cancelled"); }
  {
    std::vector<uint8_t> m, chk;
    if (!readWholeFile(joinPath(tmpData, "meta.bin"), m, err) || m.size() < 8 || memcmp(m.data(), "HMP2", 4) != 0) {
      removeTree(tmp); return fail("converted meta.bin did not validate");
    }
    if (!readWholeFile(joinPath(tmpData, "gfx.bin"), chk, err) || chk.size() < 32 || memcmp(chk.data(), "HMGA", 4) != 0) {
      removeTree(tmp); return fail("converted gfx.bin did not validate");
    }
    if (!readWholeFile(joinPath(tmpData, "rooms.bin"), chk, err) || chk.empty()) {
      removeTree(tmp); return fail("converted rooms.bin did not validate");
    }
    if (!readWholeFile(joinPath(tmpData, "sound.z"), chk, err) || !checkSoundZ(chk.data(), chk.size(), err)) {
      removeTree(tmp); return fail("copied sound.z did not validate");
    }
  }

  // 6. install atomically: move any old data/ aside, rename temp data/, remove old
  std::string dataDir = joinPath(gameDir, "data");
  std::string oldDir = joinPath(gameDir, ".hotline-firstrun-old");
  removeTree(oldDir);
  bool hadOld = pathExists(dataDir);
  if (hadOld && rename(dataDir.c_str(), oldDir.c_str()) != 0) {
    removeTree(tmp); return fail("cannot move existing data/ aside");
  }
  if (rename(tmpData.c_str(), dataDir.c_str()) != 0) {
    if (hadOld) rename(oldDir.c_str(), dataDir.c_str());
    removeTree(tmp); return fail("cannot install prepared data/ (rename failed)");
  }
  if (hadOld) removeTree(oldDir);
  removeTree(tmp);
  report("Prepared data installed", 100, nullptr);
  res.ok = true;
  return res;
}
