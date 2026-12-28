#!/usr/bin/env python3
"""export_gles.py — build the GS2 (Mali-400 GLES2) texture atlas from the G0 pack.

usage: export_gles.py <pack dir with meta.bin + pix.bin> <out gfx.bin>
                        [--all-4444] [--page 1024x1024] [--no-dedupe]

Reads (never modifies) data/pack/meta.bin + data/pack/pix.bin — the same files
the PSP/host exporter (upstream/hotline-psp/tools/export_pack.py) wrote and
the runtime loads (engine.cpp loadPack, runtime/gfx.h bePicture(pix,w,h)).
Writes one derived asset file gfx.bin; derived from the game: never publish.

What it does
------------
1. Parse meta.bin exactly as export_pack.py wrote it / engine.cpp loadPack reads
   it, collecting every picture reference: sprite frames, backgrounds (images)
   and font atlases. A "picture" is identified by its pixel offset `pix` into
   pix.bin plus its crop size (w,h); the runtime later calls
   bePicture(pix, w, h) with exactly these values.
2. Dedupe pictures by pixel *content* (BLAKE2b-128 over the RGBA bytes, with a
   byte-exact confirmation on digest hits): 9669 refs -> 6682 unique pictures.
3. Pack unique pictures into 1024x1024 pages (shelf packing, 1 px gap, sorted
   by height then width then first-appearance id — fully deterministic).
   Two page formats:
     fmt 0 = RGBA4444 (GL_UNSIGNED_SHORT_4_4_4_4, 2 bytes/px)  — sprite art
     fmt 1 = RGBA8888 (GL_UNSIGNED_BYTE, 4 bytes/px)           — fonts + backgrounds
   Fonts keep 8-bit alpha (antialiased glyph edges) and backgrounds keep
   8-bit colour (photos/gradients) — combined they are only ~2.3 Mpx (~1/10
   of the texels). `--all-4444` puts everything in RGBA4444 pages (smallest
   memory, 4-bit alpha/colour banding on text and photos).
4. Emit gfx.bin: a small header + page table + picture table (sorted by pix
   offset for binary search) + page pixel data. Format documented in
   spike/gl/README.md and parsed by spike/gl/gfx_atlas.h.
"""
import os
import sys
import struct
import time
import hashlib

import numpy as np

MAGIC = b"HMGA"
VERSION = 1
HDR_FMT = "<4sIIIIIII"          # magic, version, nPages, nPics, pagesOff, picsOff, flags, reserved
HDR_SIZE = struct.calcsize(HDR_FMT)
PAGE_FMT = "<IIHHB3x"           # dataOff, dataSize, w, h, fmt(0=4444,1=8888), pad
PAGE_SIZE = struct.calcsize(PAGE_FMT)
PIC_FMT = "<iHHHHH2x"           # pixOff, page, x, y, w, h, pad
PIC_SIZE = struct.calcsize(PIC_FMT)
FMT_4444, FMT_8888 = 0, 1
# pictures of these kinds go to RGBA8888 pages unless --all-4444
HI_KINDS = ("font", "img")


def parse_meta(m):
    """Walk meta.bin exactly like engine.cpp loadPack/export_pack.py wrote it.
    Returns list of (pix, w, h, kind)."""
    at = 0
    def I(k=1):
        nonlocal at
        v = struct.unpack_from("<%di" % k, m, at)
        at += 4 * k
        return v[0] if k == 1 else v
    assert I() == 0x32504d48, "meta.bin magic (HMP2) mismatch"
    pics = []
    ns = I()
    for _ in range(ns):
        w, h, ox, oy, nf, prec, l, t, r, b = I(10)
        for _ in range(nf):
            x, y, fw, fh, pix, mask = I(6)
            if fw and fh and pix >= 0:
                pics.append((pix, fw, fh, "spr"))
    ni = I()
    for _ in range(ni):
        w, h, pix = I(3)
        if pix >= 0:
            pics.append((pix, w, h, "img"))
    nfont = I()
    for _ in range(nfont):
        w, h, pix, ng, height = I(5)
        if pix >= 0:
            pics.append((pix, w, h, "font"))
        I(7 * ng)
    nsnd = I()
    I(nsnd)
    nr = I()
    for _ in range(nr):
        I(8)
        I(8 * 12)
        I(8 * 10)
        I(3)
    I()  # mask table size
    return pics


def shelves(items, W, H, pad=1):
    """items: list of (w, h, key). Deterministic shelf packing.
    Returns (pages, pos) with pages = list of lists of item indices, pos[key] = (page, x, y)."""
    order = sorted(range(len(items)), key=lambda i: (-items[i][1], -items[i][0], i))
    pages, pos = [], {}
    cur, x, y, rowh = [], 0, 0, 0
    for i in order:
        w, h, key = items[i]
        assert w <= W and h <= H, "picture %r too big for page %dx%d" % (key, W, H)
        if x + w > W:
            x = 0
            y += rowh + pad
            rowh = 0
        if y + h > H:
            pages.append(cur)
            cur, x, y, rowh = [], 0, 0, 0
        pos[key] = (len(pages), x, y)
        cur.append(i)
        x += w + pad
        rowh = max(rowh, h)
    if cur:
        pages.append(cur)
    return pages, pos


def to4444(a):
    """RGBA uint8 (h,w,4) -> uint16 little-endian packed 4:4:4:4 (R in bits 15..12)."""
    q = (a.astype(np.uint16) * 15 + 127) // 255
    v = (q[..., 0] << 12) | (q[..., 1] << 8) | (q[..., 2] << 4) | q[..., 3]
    return v.astype("<u2")


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    flags = set(a for a in argv[1:] if a.startswith("--"))
    if len(args) != 2:
        print(__doc__)
        return 2
    D, O = args
    all4444 = "--all-4444" in flags
    nodedupe = "--no-dedupe" in flags
    W, H = 1024, 1024
    for f in flags:
        if f.startswith("--page="):
            W, H = (int(x) for x in f[7:].split("x"))
    t0 = time.time()
    m = open(os.path.join(D, "meta.bin"), "rb").read()
    pics = parse_meta(m)
    px = np.memmap(os.path.join(D, "pix.bin"), np.uint32, mode="r")
    # ---- content dedupe
    # content id = first picture (in meta order) with these exact bytes
    cid_of_hash = {}
    contents = []          # per cid: dict(w, h, kind, data=uint8(h,w,4) bytes view, refs=pixOffs)
    ref_of_pix = {}        # pixOff -> (cid, w, h)
    hsize = 16
    for pix, w, h, kind in pics:
        a = np.asarray(px[pix:pix + w * h]).view(np.uint8).reshape(h, w, 4)
        digest = hashlib.blake2b(memoryview(a).cast("B"), digest_size=hsize).digest()
        cid = cid_of_hash.get(digest)
        if cid is not None:
            c = contents[cid]
            if c["w"] != w or c["h"] != h or c["data"].tobytes() != a.tobytes():
                cid = None   # digest collision: treat as new content
        else:
            cid = None
        if cid is None and nodedupe:
            cid = None
        if cid is None:
            cid = len(contents)
            cid_of_hash[digest] = cid
            contents.append({"w": w, "h": h, "kind": kind, "data": a, "refs": 0})
        else:
            if kind in HI_KINDS:
                contents[cid]["kind"] = kind
        contents[cid]["refs"] += 1
        ref_of_pix[pix] = (cid, w, h)
    # one pix offset must map to exactly one (w,h)
    dup = {}
    for pix, w, h, kind in pics:
        if pix in dup and dup[pix] != (w, h):
            raise SystemExit("meta.bin: pix offset %d used with two sizes %r / %r" % (pix, dup[pix], (w, h)))
        dup[pix] = (w, h)
    uniq_pix = {}          # pixOff -> (cid, w, h) (last kind priority already folded into contents)
    for pix, w, h, kind in pics:
        uniq_pix[pix] = (ref_of_pix[pix][0], w, h)

    # ---- format assignment: per page group
    def fmt_of(c):
        if all4444:
            return FMT_4444
        return FMT_8888 if c["kind"] in HI_KINDS else FMT_4444

    groups = {FMT_4444: [], FMT_8888: []}
    for cid, c in enumerate(contents):
        groups[fmt_of(c)].append((c["w"], c["h"], cid))
    # ---- pack
    pages = []             # list of dict(fmt, w, h, items=[cid], data=bytes)
    cpos = {}              # cid -> (pageIdx, x, y)
    for fmt, items in groups.items():
        if not items:
            continue
        base = len(pages)                       # shelves() numbers pages within this group
        pg, pos = shelves(items, W, H)
        for members in pg:
            pages.append({"fmt": fmt, "w": W, "h": H, "members": members})
        for cid, (p, x, y) in pos.items():
            cpos[cid] = (base + p, x, y)
    # sort pages by fmt then original order -> already grouped; ensure deterministic
    # remap page indices after possible reorder (none: fmt 4444 pages first, then 8888)
    # ---- render page buffers
    for pi, pg in enumerate(pages):
        fmt = pg["fmt"]
        if fmt == FMT_4444:
            buf = np.zeros((H, W), "<u2")
        else:
            buf = np.zeros((H, W, 4), np.uint8)
        for m_i in pg["members"]:
            cid = groups[fmt][m_i][2]
            c = contents[cid]
            p, x, y = cpos[cid]
            assert p == pi, "page move bug"
            if fmt == FMT_4444:
                buf[y:y + c["h"], x:x + c["w"]] = to4444(c["data"])
            else:
                buf[y:y + c["h"], x:x + c["w"]] = c["data"]
        pg["data"] = buf.tobytes()
    # ---- picture table (sorted by pixOff for binary search)
    pt = []
    for pix in sorted(uniq_pix):
        cid, w, h = uniq_pix[pix]
        c = contents[cid]
        assert (c["w"], c["h"]) == (w, h)
        p, x, y = cpos[cid]
        assert x + w <= W and y + h <= H
        pt.append(struct.pack(PIC_FMT, pix, p, x, y, w, h))
    # ---- file layout
    nP, nC = len(pages), len(pt)
    pagesOff = HDR_SIZE
    picsOff = pagesOff + nP * PAGE_SIZE
    dataOff = (picsOff + nC * PIC_SIZE + 3) & ~3
    pageTab, blob, off = [], [], dataOff
    for pg in pages:
        d = pg["data"]
        pad = (-len(d)) % 4
        pageTab.append(struct.pack(PAGE_FMT, off, len(d), pg["w"], pg["h"], pg["fmt"]))
        blob.append(d + bytes(pad))
        off += len(d) + pad
    hdr = struct.pack(HDR_FMT, MAGIC, VERSION, nP, nC, pagesOff, picsOff, 0, 0)
    out = bytearray()
    out += hdr + b"".join(pageTab) + b"".join(pt)
    out += bytes(dataOff - len(out))
    out += b"".join(blob)
    os.makedirs(os.path.dirname(os.path.abspath(O)), exist_ok=True)
    tmp = O + ".tmp"
    with open(tmp, "wb") as f:
        f.write(out)
    os.replace(tmp, O)
    # ---- stats
    n4444 = sum(1 for p in pages if p["fmt"] == FMT_4444)
    n8888 = nP - n4444
    used = sum(c["w"] * c["h"] for c in contents)
    texels4444 = n4444 * W * H
    texels8888 = n8888 * W * H
    print("pictures: %d refs, %d unique contents (%d unique pix offsets)" % (len(pics), len(contents), nC))
    print("pages: %d x %dx%d = %d RGBA4444 (%.1f MB) + %d RGBA8888 (%.1f MB)" % (
        n4444, W, H, n4444, texels4444 * 2 / 1e6, n8888, texels8888 * 4 / 1e6))
    print("unique pixels %.2f Mpx; packed texels %.2f Mpx (4444) + %.2f Mpx (8888); shelf use %.1f%%" % (
        used / 1e6, texels4444 / 1e6, texels8888 / 1e6,
        100.0 * used / (texels4444 + texels8888) if (texels4444 + texels8888) else 0))
    print("wrote %s: %.1f MB in %.1f s" % (O, len(out) / 1e6, time.time() - t0))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
