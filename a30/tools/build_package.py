#!/usr/bin/env python3
"""Build the Hotline Miami A30 A30PORTS package (including the GMX source).

Assembles a30/dist/A30PORTS/{Hotline Miami.sh, Hotline Miami/...}, strips the ARM binary
with a read-only a30-toolchain Docker invocation, runs the ELF/GLIBC gate,
copies the bundled GMX project source (gmx/) into Hotline Miami/gmx/, verifies
no prepared data/ or generated game C++ is included, and creates
a30/dist/Hotline-a30.zip with deterministic ordering and Unix permissions.

Outputs (only):
  a30/dist/A30PORTS/Hotline Miami.sh
  a30/dist/A30PORTS/Hotline Miami/...
  a30/dist/Hotline-a30.zip
  a30/build.log (build transcript)

Everything else is read-only input from the repo (pins in a30/pins.env).
"""
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
A30 = os.path.dirname(HERE)
REPO = os.path.dirname(A30)
PINS_FILE = os.path.join(A30, "pins.env")
DIST = os.path.join(A30, "dist")
STAGE = os.path.join(DIST, "A30PORTS")
ZIP_PATH = os.path.join(DIST, "Hotline-a30.zip")
BUILD_LOG = os.path.join(A30, "build.log")
IMAGE = os.environ.get("A30_IMAGE", "a30-toolchain:latest")
MAX_GLIBC = os.environ.get("A30_MAX_GLIBC", "2.23")

# (repo-relative source, path under stage, mode)
BUNDLED_TOOLS = [
    ("a30/package/tools/prep.py", "Hotline Miami/.tools/prep.py", 0o644),
    ("a30/package/tools/export_pack_a30.py", "Hotline Miami/.tools/export_pack_a30.py", 0o644),
    ("spike/a30/a30_art.py", "Hotline Miami/.tools/a30_art.py", 0o644),
    ("spike/gl/export_gles.py", "Hotline Miami/.tools/export_gles.py", 0o644),
    ("upstream/hotline-psp/tools/sounds.py", "Hotline Miami/.tools/sounds.py", 0o644),
    ("upstream/hotline-psp/tools/project.py", "Hotline Miami/.tools/project.py", 0o644),
    ("upstream/hotline-psp/tools/gml.py", "Hotline Miami/.tools/gml.py", 0o644),
    ("upstream/hotline-psp/tools/psp_art.py", "Hotline Miami/.tools/psp_art.py", 0o644),
    ("spike/a30/tools/mksongs.cpp", "Hotline Miami/.tools/mksongs.cpp", 0o644),
    ("spike/a30/third_party/stb_vorbis.c", "Hotline Miami/.tools/stb_vorbis.c", 0o644),
    ("spike/a30/third_party/stb_vorbis.h", "Hotline Miami/.tools/stb_vorbis.h", 0o644),
    ("spike/a30/third_party/stb_vorbis-granulepos-neg1.patch",
     "Hotline Miami/.tools/stb_vorbis-granulepos-neg1.patch", 0o644),
    ("spike/a30/third_party/README.md", "Hotline Miami/.tools/THIRD_PARTY.md", 0o644),
]

lines = []


def log(msg=""):
    print(msg, flush=True)
    lines.append(msg)


def write_log():
    try:
        with open(BUILD_LOG, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
    except OSError:
        pass


def fail(msg):
    log("ERROR: " + msg)
    write_log()
    raise SystemExit(1)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def md5_file(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def load_pins(path):
    pins = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            k, v = line.split("=", 1)
            k, v = k.strip(), v.strip()
            pins[k] = os.environ.get(k, v)
    return pins


def repo_path(p):
    return p if os.path.isabs(p) else os.path.normpath(os.path.join(REPO, p))


def check_file(path, label, sha_key=None, size_key=None, pins=None):
    if not os.path.isfile(path):
        fail("missing %s: %s" % (label, path))
    if size_key and pins and size_key in pins:
        want = int(pins[size_key])
        got = os.path.getsize(path)
        if got != want:
            fail("%s size %d != expected %d (%s)" % (label, got, want, path))
    if sha_key and pins and sha_key in pins:
        want = pins[sha_key]
        got = sha256_file(path)
        if got != want:
            fail("%s sha256 mismatch:\n  got  %s\n  want %s (%s)" % (label, got, want, path))
        return got
    return sha256_file(path)


def copy_file(src, dst, mode=0o644):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)
    os.chmod(dst, mode)


def copy_tree_normalized(src, dst):
    """Copy a source tree (GMX project) with regular 0644 file modes."""
    total = 0
    for dp, dn, fn in os.walk(src):
        dn.sort()
        fn.sort()
        rel = os.path.relpath(dp, src)
        out = dst if rel == "." else os.path.join(dst, rel)
        os.makedirs(out, exist_ok=True)
        for f in fn:
            shutil.copyfile(os.path.join(dp, f), os.path.join(out, f))
            os.chmod(os.path.join(out, f), 0o644)
            total += 1
    return total


def strip_arm_binary(src, dst, work_parent):
    """Copy src, strip with a read-only a30-toolchain container, write dst."""
    work = tempfile.mkdtemp(prefix="hotline-g4-strip-", dir=work_parent)
    try:
        staged = os.path.join(work, "hotel-a30")
        shutil.copyfile(src, staged)
        os.chmod(staged, 0o755)
        host_strip = shutil.which("arm-linux-gnueabihf-strip")
        if host_strip:
            cmd = [host_strip, staged]
            log("strip: %s %s" % (host_strip, "<temp copy>"))
            rc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).returncode
        else:
            cmd = [
                "docker", "run", "--rm", "-v", work + ":/stripdir:rw",
                IMAGE, "arm-linux-gnueabihf-strip", "/stripdir/hotel-a30",
            ]
            log("strip: docker run --rm -v <temp>:/stripdir:rw %s arm-linux-gnueabihf-strip /stripdir/hotel-a30" % IMAGE)
            rc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).returncode
        if rc != 0:
            fail("ARM strip failed (exit %d)" % rc)
        stripped = os.path.join(work, "hotel-a30")
        if not os.path.isfile(stripped):
            fail("ARM strip did not leave a stripped file")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(stripped, dst)
        os.chmod(dst, 0o755)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def version_tuple(v):
    return tuple(int(x) for x in v.split("."))


def gate_binary(path, label):
    """ELF32 ARM + max GLIBC <= 2.23 + no host libstdc++/workspace paths."""
    f = subprocess.check_output(["file", "-b", path], text=True).strip()
    log("GATE %s: %s" % (label, f))
    if "ELF 32-bit" not in f or "ARM" not in f:
        fail("%s: not a 32-bit ARM ELF: %s" % (label, f))
    vi = subprocess.run(["readelf", "--version-info", path], stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT, text=True, check=True).stdout
    vers = re.findall(r"GLIBC_[0-9.]+", vi)
    top = max(vers, key=lambda s: version_tuple(s[6:])) if vers else None
    if top is None:
        log("GATE %s: no GLIBC versioned symbols" % label)
    else:
        if version_tuple(top[6:]) > version_tuple(MAX_GLIBC):
            fail("%s: max %s > GLIBC_%s" % (label, top, MAX_GLIBC))
        log("GATE %s: OK max %s <= GLIBC_%s" % (label, top, MAX_GLIBC))
    dyn = subprocess.run(["readelf", "-d", path], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, check=True).stdout
    needed = [ln.strip() for ln in dyn.splitlines() if "NEEDED" in ln]
    for ln in needed:
        log("GATE %s: %s" % (label, ln.strip()))
    if any("libstdc++.so.6" in ln for ln in needed):
        fail("%s: host libstdc++.so.6 leaked into NEEDED" % label)
    if any("/workspace/" in ln for ln in needed):
        fail("%s: absolute /workspace path in DT_NEEDED" % label)
    if "stripped" not in f:
        fail("%s: expected a stripped binary: %s" % (label, f))
    log("GATE %s: PASS (ELF32 ARM, stripped, max %s <= %s)" % (label, top or "none", MAX_GLIBC))
    return f, top, needed


def make_zip(entries, zip_path):
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel, full in entries:
            mode = stat.S_IMODE(os.stat(full).st_mode)
            zi = zipfile.ZipInfo(rel, date_time=(2026, 12, 25, 0, 0, 0))
            # GMX PNG/OGG/WAV payloads are already compressed; store them
            # directly to keep packaging fast.
            store = (rel.startswith("Hotline Miami/gmx/") and
                     os.path.splitext(rel)[1].lower() in (".png", ".ogg", ".wav"))
            zi.compress_type = zipfile.ZIP_STORED if store else zipfile.ZIP_DEFLATED
            zi.create_system = 3  # Unix
            zi.external_attr = (stat.S_IFREG | mode) << 16
            with open(full, "rb") as f:
                z.writestr(zi, f.read())


def verify_zip(zip_path, expected_entries):
    gmx_prefix = "Hotline Miami/gmx/"
    forbidden_names = {
        "meta.bin", "rooms.bin", "gfx.bin", "pix.bin", "sound.z", "songs.txt",
        "save.dat", "save.new", "save.bad", "log.txt", "log-prev.txt",
        "controls.txt",
    }
    forbidden_ext = (".mp3", ".save", ".sav", ".pyc", ".jpg", ".jpeg", ".qoi", ".ttf")
    gmx_ext = (".gmx", ".gml", ".ogg", ".wav", ".png", ".md")
    with zipfile.ZipFile(zip_path, "r") as z:
        infos = z.infolist()
        names = [i.filename for i in infos]
        if len(names) != len(set(names)):
            fail("zip contains duplicate entries")
        if sorted(names) != sorted(n for n, _ in expected_entries):
            missing = set(n for n, _ in expected_entries) - set(names)
            extra = set(names) - set(n for n, _ in expected_entries)
            fail("zip entry list mismatch (missing=%r extra=%r)" % (sorted(missing)[:8], sorted(extra)[:8]))
        modes = {}
        gmx_count = 0
        for i in infos:
            mode = (i.external_attr >> 16) & 0o7777
            modes[i.filename] = mode
            base = os.path.basename(i.filename)
            if i.filename.startswith("Hotline Miami/data/") or "/data/" in i.filename:
                fail("package contains prepared data/: %s" % i.filename)
            if base in forbidden_names:
                fail("package contains generated data/output file: %s" % i.filename)
            if "__pycache__" in i.filename or base.endswith(".pyc"):
                fail("zip contains Python cache file: %s" % i.filename)
            if i.filename.startswith(gmx_prefix):
                gmx_count += 1
                if not base.lower().endswith(gmx_ext):
                    fail("unexpected file in bundled gmx/: %s" % i.filename)
            elif base.lower().endswith((".ogg", ".wav", ".mp3", ".gmx", ".gml") +
                                      (".png", ".jpg", ".jpeg", ".qoi", ".ttf")) or \
                    base.lower().endswith(forbidden_ext):
                fail("forbidden asset/source outside gmx/: %s" % i.filename)
        for need in ("Hotline Miami/gmx/HotlineMiami.project.gmx",
                     "Hotline Miami/gmx/datafiles/Release.ogg"):
            if need not in names:
                fail("zip missing bundled GMX source file %s" % need)
        for need_exec in ("Hotline Miami.sh", "Hotline Miami/.tools/prep.sh", "Hotline Miami/hotel-a30",
                          "Hotline Miami/.tools/mksongs-host"):
            if need_exec not in names:
                fail("zip missing expected file %s" % need_exec)
            if modes[need_exec] & 0o111 == 0:
                fail("zip lost executable bit on %s (mode %o)" % (need_exec, modes[need_exec]))
        log("ZIP check: PASS (%d entries; %d bundled GMX files; no prepared data/, saves or generated C++)"
            % (len(infos), gmx_count))
        log("ZIP exec bits: Hotline Miami.sh=%04o Hotline Miami/.tools/prep.sh=%04o Hotline Miami/hotel-a30=%04o .tools/mksongs-host=%04o"
            % (modes["Hotline Miami.sh"], modes["Hotline Miami/.tools/prep.sh"], modes["Hotline Miami/hotel-a30"],
               modes["Hotline Miami/.tools/mksongs-host"]))
        return infos, modes

def main():
    log("== Hotline Miami A30 package build (with bundled GMX source) ==")
    pins = load_pins(PINS_FILE)
    log("pins: %s" % os.path.relpath(PINS_FILE, REPO))
    log("image (read-only docker use): %s" % IMAGE)

    # 1. Verify pinned inputs -------------------------------------------------
    src_bin = repo_path(pins["SRC_HOTEL_A30"])
    check_file(src_bin, "source hotel-a30", "EXPECT_SRC_HOTEL_SHA256", "EXPECT_SRC_HOTEL_SIZE", pins)
    log("OK  source hotel-a30: %d bytes sha256 %s" % (os.path.getsize(src_bin), pins["EXPECT_SRC_HOTEL_SHA256"]))
    mks_src = repo_path(pins["SRC_MKSONGS_HOST"])
    check_file(mks_src, "mksongs-host", "EXPECT_MKSONGS_HOST_SHA256", "EXPECT_MKSONGS_HOST_SIZE", pins)
    log("OK  mksongs-host: %d bytes sha256 %s" % (os.path.getsize(mks_src), pins["EXPECT_MKSONGS_HOST_SHA256"]))
    for rel, _, _ in BUNDLED_TOOLS:
        p = repo_path(rel)
        if not os.path.isfile(p):
            fail("missing bundled tool source: %s" % rel)
    for doc in ("a30/package/README.md", "a30/package/NOTICE.md", "a30/package/Hotline.sh",
                "a30/package/tools/prep.sh", "a30/package/licenses/stb_vorbis.txt",
                "a30/package/licenses/stb_image.txt", "a30/package/licenses/minimp3.txt",
                "a30/package/licenses/sdl2.zlib.txt", "a30/package/licenses/zlib.zlib.txt",
                "gmx/HotlineMiami.project.gmx", "gmx/README.md"):
        if not os.path.isfile(repo_path(doc)):
            fail("missing package source: %s" % doc)

    # 2. Clean dist and assemble stage ---------------------------------------
    if os.path.exists(DIST):
        shutil.rmtree(DIST)
    os.makedirs(STAGE)
    os.makedirs(os.path.join(A30), exist_ok=True)  # DIST is under A30 already

    package = os.path.join(A30, "package")
    copy_file(os.path.join(package, "Hotline.sh"), os.path.join(STAGE, "Hotline Miami.sh"), 0o755)
    hot = os.path.join(STAGE, "Hotline Miami")
    os.makedirs(hot)

    # Strip binary (temp copy -> stripped file in stage)
    tmp_strip_parent = tempfile.mkdtemp(prefix="hotline-strip-parent-")
    try:
        strip_arm_binary(src_bin, os.path.join(hot, "hotel-a30"), tmp_strip_parent)
    finally:
        shutil.rmtree(tmp_strip_parent, ignore_errors=True)
    stripped = os.path.join(hot, "hotel-a30")
    got_sz = os.path.getsize(stripped)
    got_sha = sha256_file(stripped)
    if got_sz != int(pins["EXPECT_HOTEL_SIZE"]) or got_sha != pins["EXPECT_HOTEL_SHA256"]:
        fail("stripped hotel-a30 mismatch:\n  got  %d bytes sha256 %s\n  want %s bytes sha256 %s"
             % (got_sz, got_sha, pins["EXPECT_HOTEL_SIZE"], pins["EXPECT_HOTEL_SHA256"]))
    log("OK  stripped hotel-a30: %d bytes sha256 %s" % (got_sz, got_sha))

    copy_file(os.path.join(package, "tools", "prep.sh"), os.path.join(hot, ".tools", "prep.sh"), 0o755)
    copy_file(os.path.join(package, "README.md"), os.path.join(hot, "README.md"), 0o644)
    copy_file(os.path.join(package, "NOTICE.md"), os.path.join(hot, "NOTICE.md"), 0o644)

    lic_dir = os.path.join(package, "licenses")
    for f in sorted(os.listdir(lic_dir)):
        if f.endswith(".txt"):
            copy_file(os.path.join(lic_dir, f), os.path.join(hot, "LICENSES", f), 0o644)

    for rel, dst_rel, mode in BUNDLED_TOOLS:
        copy_file(repo_path(rel), os.path.join(STAGE, dst_rel), mode)
    copy_file(mks_src, os.path.join(STAGE, "Hotline Miami/.tools/mksongs-host"), 0o755)

    # Bundle the GMX project source (Pi0h1/HotlineMiami.gmx @ d7dc510) so the
    # release works on first launch without a separate asset download.
    gmx_count = copy_tree_normalized(repo_path("gmx"), os.path.join(hot, "gmx"))
    log("OK  bundled GMX source: %d files -> Hotline Miami/gmx/" % gmx_count)

    # Ensure no Python caches sneaked in from our sources.
    for dp, dn, fn in os.walk(STAGE):
        for d in list(dn):
            if d == "__pycache__":
                shutil.rmtree(os.path.join(dp, d))
                dn.remove(d)
        for f in fn:
            if f.endswith(".pyc"):
                os.remove(os.path.join(dp, f))

    # 3. Gate the shipped binary --------------------------------------------
    gate_binary(stripped, "Hotline Miami/hotel-a30")
    gate_sh = os.path.join(REPO, "spike", "a30", "gate.sh")
    if os.path.isfile(gate_sh):
        log("running repo gate mirror: sh spike/a30/gate.sh <stripped hotel-a30>")
        r = subprocess.run(["sh", gate_sh, stripped], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        for ln in r.stdout.splitlines():
            log("  " + ln)
        if r.returncode != 0:
            fail("spike/a30/gate.sh failed on stripped hotel-a30")

    # 4. Collect entries, generated-data sanity checks on tree -------------
    entries = []
    for dp, dn, fn in os.walk(STAGE):
        dn.sort()
        fn.sort()
        for f in fn:
            full = os.path.join(dp, f)
            rel = os.path.relpath(full, STAGE).replace(os.sep, "/")
            if rel.startswith("Hotline Miami/data/") or "/data/" in rel:
                fail("data/ appeared in package tree: %s" % rel)
            entries.append((rel, full))
    entries.sort()
    for rel, full in entries:
        base = os.path.basename(rel)
        if base in ("meta.bin", "rooms.bin", "gfx.bin", "pix.bin", "sound.z", "songs.txt",
                    "save.dat", "log.txt", "log-prev.txt"):
            fail("game data/output file in package tree: %s" % rel)
        if rel.startswith("Hotline Miami/gmx/"):
            if base.lower().endswith(".pyc"):
                fail("Python cache in gmx source tree: %s" % rel)
            if not base.lower().endswith((".gmx", ".gml", ".ogg", ".wav", ".png", ".md")):
                fail("unexpected file in gmx source tree: %s" % rel)
            continue
        if base.lower().endswith((".ogg", ".wav", ".mp3", ".gmx", ".gml", ".pyc")):
            fail("forbidden asset/source in package tree: %s" % rel)

    # 5. Build zip + verify --------------------------------------------------
    make_zip(entries, ZIP_PATH)
    infos, modes = verify_zip(ZIP_PATH, entries)
    zip_sz = os.path.getsize(ZIP_PATH)
    zip_sha = sha256_file(ZIP_PATH)
    log("")
    log("== zip contents (%s) ==" % os.path.relpath(ZIP_PATH, REPO))
    gmx_files = 0
    gmx_bytes = 0
    for i in sorted(infos, key=lambda x: x.filename):
        if i.filename.startswith("Hotline Miami/gmx/"):
            gmx_files += 1
            gmx_bytes += i.file_size
            continue
        mode = (i.external_attr >> 16) & 0o7777
        sha = sha256_file(os.path.join(STAGE, i.filename))
        log("  %04o %10d  %s  %s" % (mode, i.file_size, sha[:16], i.filename))
    log("  [Hotline Miami/gmx/] %d files, %d bytes (GMX source + assets)" % (gmx_files, gmx_bytes))
    log("")
    log("zip: %d bytes (%.2f MB), sha256 %s" % (zip_sz, zip_sz / 1e6, zip_sha))
    if zip_sz > 500 * 1024 * 1024:
        fail("zip unexpectedly large (%d bytes)" % zip_sz)
    total_stage = sum(os.path.getsize(f) for _, f in entries)
    log("staged tree: %d files, %d bytes" % (len(entries), total_stage))
    log("OK  package ready: %s" % os.path.relpath(STAGE, REPO))
    log("OK  zip ready: %s" % os.path.relpath(ZIP_PATH, REPO))
    write_log()


if __name__ == "__main__":
    main()
