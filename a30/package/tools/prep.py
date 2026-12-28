#!/usr/bin/env python3
"""prep.py - prepare private Hotline Miami A30 game data on a PC.

usage: prep.py <path-to-HotlineMiami.gmx> [music-dir] [--out DIR] [--tools DIR]

Turns the player's OWN HotlineMiami.gmx project folder and music OGG folder into
the private data directory the A30 port reads:

  data/meta.bin     sprites/backgrounds/fonts table + collision masks (A30 prompt art)
  data/rooms.bin    room records
  data/gfx.bin      GLES2 texture atlas for Mali-400 (built from meta.bin + pix.bin,
                    then pix.bin is dropped: hotel-a30 does not need it)
  data/sound.z      sound effects (HMS2, IMA ADPCM + zlib; from .gmx sound/audio/*.wav)
  data/music/*.ogg  all .ogg files copied unchanged from the music folder
  data/music/songs.txt  sample counts for the music thread (stb_vorbis, patched)

Defaults: music-dir = <HotlineMiami.gmx>/datafiles
          output    = <this package's Hotline Miami>/data (parent of .tools/)

Tools are loaded from .tools/ next to this script (or --tools DIR /
HOTLINE_TOOLS). Nothing is downloaded; the .gmx and music are read-only inputs.
This script never bundles game data: it only writes the user's output data dir.
"""
import argparse
import glob
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

TOOL_FILES = (
    "export_pack_a30.py",
    "a30_art.py",
    "export_gles.py",
    "sounds.py",
    "project.py",
    "gml.py",
    "psp_art.py",
    "mksongs.cpp",
    "stb_vorbis.c",
    "stb_vorbis.h",
    "stb_vorbis-granulepos-neg1.patch",
)
GMX_DIRS = (
    "objects",
    "scripts",
    "sprites",
    "rooms",
    "fonts",
    "background",
    "sound/audio",
)
# Actual staging payload is ~221 MB (pix.bin 137.5 MB + gfx.bin 73.6 MB +
# meta/rooms/sound ~10 MB) plus the music copy; keep a margin.
STAGE_EXTRA_BYTES = 240 * 1024 * 1024


def die(msg, code=1):
    sys.stderr.write("prep: error: %s\n" % msg)
    raise SystemExit(code)


def note(msg):
    print(msg, flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def check_prereqs():
    try:
        import numpy  # noqa: F401
        from PIL import Image  # noqa: F401
    except Exception as e:
        die(
            "missing Python prerequisite (%s).\n"
            "  prep.sh needs Python 3 with numpy and Pillow (PIL).\n"
            "  Without root:  python3 -m pip install --user numpy pillow\n"
            "  Debian/Ubuntu: sudo apt install python3-numpy python3-pil\n"
            "  Or use a venv:  python3 -m venv ~/hm-venv && ~/hm-venv/bin/pip install numpy pillow"
            % e,
            code=2,
        )


def check_tools(tools):
    missing = [f for f in TOOL_FILES if not os.path.isfile(os.path.join(tools, f))]
    if missing:
        die(
            "tools are missing from %s: %s\n"
            "  Extract the complete 'Hotline Miami' folder from Hotline-a30.zip (its .tools/ is required)."
            % (tools, ", ".join(missing))
        )


def check_gmx(gmx):
    if not os.path.isdir(gmx):
        die("HotlineMiami.gmx folder not found: %s" % gmx)
    missing = [d for d in GMX_DIRS if not os.path.isdir(os.path.join(gmx, d))]
    if missing:
        die(
            "%s does not look like a HotlineMiami.gmx project folder (missing: %s).\n"
            "  Pass the folder that contains HotlineMiami.project.gmx, objects/, scripts/, sprites/, rooms/, fonts/, background/, sound/."
            % (gmx, ", ".join(missing))
        )
    if not glob.glob(os.path.join(gmx, "*.project.gmx")):
        die("%s has no *.project.gmx file (expected HotlineMiami.project.gmx)." % gmx)


def find_oggs(music):
    if not os.path.isdir(music):
        die(
            "music folder not found: %s\n"
            "  Pass your Hotline Miami music folder (containing the .ogg files) as the second argument,\n"
            "  or keep the original .ogg files in <HotlineMiami.gmx>/datafiles/." % music
        )
    names = sorted(
        n
        for n in os.listdir(music)
        if n.endswith(".ogg") and os.path.isfile(os.path.join(music, n))
    )
    if not names:
        die(
            "no .ogg files found in music folder: %s\n"
            "  Supply the folder with the original Hotline Miami music .ogg files (lowercase .ogg)."
            % music
        )
    return names


def run_cmd(cmd, env, what, code=1):
    try:
        rc = subprocess.run(cmd, env=env).returncode
    except OSError as e:
        die("%s could not start (%s): %s" % (what, e, " ".join(cmd)), code=code)
    if rc != 0:
        die("%s failed (exit code %d)." % (what, rc), code=code)


def make_env():
    env = os.environ.copy()
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    return env


def apply_stb_patch(tools, workdir):
    """Copy stb_vorbis.c to temp and apply the documented one-line patch."""
    src_path = os.path.join(tools, "stb_vorbis.c")
    with open(src_path, "r", encoding="utf-8", errors="surrogateescape") as f:
        src = f.read()
    old = "   if (loc >= ((uint64)1 << 50)) return error(f, VORBIS_invalid_granule_pos);"
    new = "   if (loc != ~(uint64)0 && loc >= ((uint64)1 << 50)) return error(f, VORBIS_invalid_granule_pos);"
    if new in src and old not in src:
        patched = src
    else:
        if src.count(old) != 1:
            die(
                "cannot apply the stb_vorbis granulepos patch: expected line not found exactly once in %s"
                % src_path
            )
        patched = src.replace(old, new, 1)
    dst = os.path.join(workdir, "stb_vorbis.c")
    with open(dst, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(patched)
    return dst


def build_mksongs(tools, workdir, env):
    """Fallback: compile bundled mksongs.cpp + patched stb_vorbis.c in temp."""
    gcc = os.environ.get("CC") or shutil.which("gcc") or shutil.which("cc")
    gxx = os.environ.get("CXX") or shutil.which("g++") or shutil.which("c++")
    if not gcc or not gxx:
        die(
            "bundled mksongs-host cannot run on this machine and no C/C++ compiler\n"
            "  (gcc/g++) is available to build it from .tools/mksongs.cpp.\n"
            "  Run prep.sh on an x86_64 Linux PC, or install gcc/g++ and retry."
        )
    patch_c = apply_stb_patch(tools, workdir)
    obj = os.path.join(workdir, "stb_vorbis.o")
    out = os.path.join(workdir, "mksongs-host")
    note("-- building mksongs-host from bundled source (gcc/g++ in a temp dir)")
    run_cmd([gcc, "-O2", "-I", tools, "-c", patch_c, "-o", obj], env, "gcc stb_vorbis.c")
    run_cmd(
        [gxx, "-O2", "-I", tools, os.path.join(tools, "mksongs.cpp"), obj, "-o", out, "-lm"],
        env,
        "g++ mksongs.cpp",
    )
    return out


def make_songs(tools, music_src, oggs, music_dst, workdir, env):
    os.makedirs(music_dst, exist_ok=True)
    total = 0
    for n in oggs:
        sp = os.path.join(music_src, n)
        dp = os.path.join(music_dst, n)
        shutil.copyfile(sp, dp)
        if os.path.getsize(dp) != os.path.getsize(sp):
            die("copy failed or size changed for %s" % sp)
        total += os.path.getsize(dp)
    note("-- copied %d .ogg files unchanged (%.1f MB)" % (len(oggs), total / 1e6))

    songs_out = os.path.join(music_dst, "songs.txt")
    bundled = os.path.join(tools, "mksongs-host")
    built = None
    mks = None
    if os.path.isfile(bundled):
        try:
            rc = subprocess.run([bundled, music_dst, songs_out], env=env).returncode
            if rc == 0:
                mks = bundled
            elif rc in (126, 127):
                note("-- bundled mksongs-host could not execute (exit %d); using source fallback" % rc)
            else:
                die(
                    "mksongs-host failed (exit %d) reading your music folder.\n"
                    "  Check that every .ogg is a valid Ogg Vorbis file (the original game music). "
                    "No output was installed." % rc
                )
        except OSError as e:
            note("-- bundled mksongs-host could not run (%s); using source fallback" % e)
    else:
        note("-- bundled mksongs-host missing; using source fallback")

    if mks is None:
        build_dir = os.path.join(workdir, "build-tools")
        os.makedirs(build_dir, exist_ok=True)
        built = build_mksongs(tools, build_dir, env)
        rc = subprocess.run([built, music_dst, songs_out], env=env).returncode
        if rc != 0:
            die(
                "built mksongs-host failed (exit %d) reading your music folder.\n"
                "  Check that every .ogg is a valid Ogg Vorbis file." % rc
            )
        mks = built

    if not os.path.isfile(songs_out):
        die("music sample counter did not write %s" % songs_out)
    names = set()
    with open(songs_out, encoding="utf-8") as f:
        for ln, line in enumerate(f, 1):
            parts = line.split()
            if not parts:
                continue
            if len(parts) != 3:
                die("malformed songs.txt line %d: %r" % (ln, line.rstrip()))
            names.add(parts[0])
    want = {n[:-4] for n in oggs}
    if names != want:
        missing = sorted(want - names)
        extra = sorted(names - want)
        die(
            "songs.txt does not match the supplied OGG files (missing: %s; unexpected: %s)"
            % (", ".join(missing) or "-", ", ".join(extra) or "-")
        )
    note("-- songs.txt: %d songs (%s)" % (len(names), os.path.basename(mks)))


def check_sound_z(path):
    """sound.z = u32 length + zlib(payload starting with HMS2); verify both."""
    try:
        import struct
        import zlib
        with open(path, "rb") as f:
            data = f.read()
        if len(data) < 8:
            die("sound.z is too small (%d bytes)" % len(data))
        n = struct.unpack_from("<I", data, 0)[0]
        payload = zlib.decompress(data[4:])
        if payload[:4] != b"HMS2" or n != len(payload):
            die("sound.z format check failed (header/length mismatch)")
    except SystemExit:
        raise
    except Exception as e:
        die("sound.z is damaged (%s); sound pack failed or wrong input" % e)


def check_magic(path, magic, label):
    try:
        with open(path, "rb") as f:
            got = f.read(4)
    except OSError as e:
        die("cannot read %s: %s" % (label, e))
    if got != magic:
        die("%s has unexpected header %r (expected %r); export failed or wrong input" % (label, got, magic))


def main(argv=None):
    script_dir = os.path.dirname(os.path.abspath(__file__))
    default_out = os.path.join(os.path.dirname(script_dir), "data")

    ap = argparse.ArgumentParser(
        prog="prep.sh",
        description="Prepare private Hotline Miami A30 data from your own HotlineMiami.gmx and music.",
    )
    ap.add_argument("gmx", help="path to your HotlineMiami.gmx project folder")
    ap.add_argument(
        "music",
        nargs="?",
        default=None,
        help="folder with the original .ogg music files (default: <gmx>/datafiles)",
    )
    ap.add_argument(
        "--out",
        default=None,
        metavar="DIR",
        help="output data directory (default: this package's Hotline Miami/data)",
    )
    ap.add_argument(
        "--tools",
        default=None,
        metavar="DIR",
        help="tool directory (default: .tools next to prep.sh, or $HOTLINE_TOOLS)",
    )
    args = ap.parse_args(argv)

    tools = args.tools or os.environ.get("HOTLINE_TOOLS") or script_dir
    tools = os.path.abspath(tools)
    gmx = os.path.abspath(args.gmx)
    music = os.path.abspath(args.music) if args.music else os.path.join(gmx, "datafiles")
    out = os.path.abspath(args.out) if args.out else default_out

    check_prereqs()
    check_tools(tools)
    check_gmx(gmx)
    oggs = find_oggs(music)
    if out == gmx or out.startswith(gmx + os.sep):
        die("--out must not be inside the .gmx input folder: %s" % out)
    if os.path.exists(out) and not os.path.isdir(out):
        die("--out exists and is not a directory: %s" % out)

    parent = os.path.dirname(out) or os.sep
    try:
        os.makedirs(parent, exist_ok=True)
    except OSError as e:
        die("cannot create output parent directory %s: %s" % (parent, e))
    music_bytes = sum(os.path.getsize(os.path.join(music, n)) for n in oggs)
    try:
        free = shutil.disk_usage(parent).free
        need = music_bytes + STAGE_EXTRA_BYTES
        if free < need:
            die(
                "not enough free disk space next to the output dir (%s): need about %d MB, %d MB free"
                % (parent, need // (1024 * 1024), free // (1024 * 1024))
            )
    except OSError:
        pass

    note("== Hotline Miami A30 prep ==")
    note("  gmx:   %s" % gmx)
    note("  music: %s (%d .ogg)" % (music, len(oggs)))
    note("  tools: %s" % tools)
    note("  out:   %s" % out)

    env = make_env()
    tmp = tempfile.mkdtemp(prefix=".hotline-prep-", dir=parent)
    ok = False
    try:
        pack = os.path.join(tmp, "pack")
        meta = os.path.join(pack, "meta.bin")
        rooms = os.path.join(pack, "rooms.bin")
        pix = os.path.join(pack, "pix.bin")
        gfx = os.path.join(tmp, "gfx.bin")
        sound = os.path.join(tmp, "sound.z")
        music_dst = os.path.join(tmp, "music")

        note("-- [1/4] A30 pack (meta.bin, rooms.bin, temp pix.bin) from .gmx")
        run_cmd(
            [sys.executable, os.path.join(tools, "export_pack_a30.py"), gmx, pack, "--tools", tools],
            env,
            "A30 pack export (export_pack_a30.py)",
        )
        check_magic(meta, b"HMP2", "meta.bin")
        if not os.path.isfile(rooms) or os.path.getsize(rooms) == 0:
            die("rooms.bin was not produced by export_pack_a30.py")
        if not os.path.isfile(pix) or os.path.getsize(pix) == 0:
            die("pix.bin was not produced by export_pack_a30.py")

        note("-- [2/4] GLES2 atlas (gfx.bin) from the pack")
        run_cmd(
            [sys.executable, os.path.join(tools, "export_gles.py"), pack, gfx],
            env,
            "GLES2 atlas export (export_gles.py)",
        )
        check_magic(gfx, b"HMGA", "gfx.bin")
        if os.path.exists(pix):
            os.remove(pix)
            note("-- dropped temp pix.bin (hotel-a30 uses gfx.bin)")

        note("-- [3/4] sound effects (sound.z) from .gmx sound/audio/*.wav")
        run_cmd(
            [sys.executable, os.path.join(tools, "sounds.py"), gmx, sound],
            env,
            "sound pack (sounds.py)",
        )
        check_sound_z(sound)

        note("-- [4/4] music OGGs + songs.txt")
        make_songs(tools, music, oggs, music_dst, tmp, env)

        note("-- installing prepared data into %s" % out)
        os.makedirs(out, exist_ok=True)
        for f in (meta, rooms, gfx, sound):
            os.replace(f, os.path.join(out, os.path.basename(f)))
        dst_music = os.path.join(out, "music")
        if os.path.islink(dst_music) or os.path.isfile(dst_music):
            os.unlink(dst_music)
        elif os.path.isdir(dst_music):
            shutil.rmtree(dst_music)
        shutil.move(music_dst, dst_music)
        stale_pix = os.path.join(out, "pix.bin")
        if os.path.exists(stale_pix):
            os.remove(stale_pix)
        ok = True
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    assert ok
    note("")
    note("== prepared data summary ==")
    total = 0
    for rel in ("meta.bin", "rooms.bin", "gfx.bin", "sound.z", "music/songs.txt"):
        p = os.path.join(out, rel)
        if not os.path.isfile(p):
            die("expected output missing after install: %s" % p)
        sz = os.path.getsize(p)
        total += sz
        note("  %-18s %10d bytes  sha256 %s" % (rel, sz, sha256_file(p)))
    for n in oggs:
        total += os.path.getsize(os.path.join(out, "music", n))
    note("  music/*.ogg        %d files" % len(oggs))
    note("  total              %.1f MB (no pix.bin)" % (total / 1e6))
    note("  temp files         removed")
    if os.path.abspath(out) != os.path.abspath(default_out):
        note("")
        note("Output is not the package's Hotline Miami/data folder.")
        note("Copy the contents of %s into '/mnt/SDCARD/Roms/A30PORTS/Hotline Miami/data/' on the A30," % out)
        note("or copy the whole prepared 'Hotline Miami' folder into /mnt/SDCARD/Roms/A30PORTS/.")
    else:
        note("")
        note("Copy or extract the prepared 'Hotline Miami' folder and 'Hotline Miami.sh' to /mnt/SDCARD/Roms/A30PORTS/")
        note("(if this package is already on the A30's SD card, just eject it safely), then launch")
        note("Hotline Miami from the spruce menu.")
    note("prep: done")
    return 0


if __name__ == "__main__":
    sys.exit(main())
