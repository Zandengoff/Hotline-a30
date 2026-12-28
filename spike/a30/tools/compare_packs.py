#!/usr/bin/env python3
"""compare_packs.py REF_PACK A30_PACK -- prove the A30 pack differs from the reference (PSP-art) pack ONLY in the prompt glyph art.

    usage: compare_packs.py <ref pack dir (meta/rooms/pix)> <a30 pack dir> [--gmx DIR]

Checks: rooms.bin byte-identical; meta.bin identical except the glyph records of the 3
prompt fonts (fntScore, fntScoreUpdate, fntMenu); pix.bin identical outside those 3 font
atlas images; the 14 prompt characters (1..8, 14..19) present with sane metrics; every
non-prompt glyph record and every picture offset unchanged. Exit 0 if all holds."""
import os, sys, struct
import numpy as np

PROMPT_CHARS = (1, 2, 3, 4, 5, 6, 7, 8, 14, 15, 16, 17, 18, 19)

def parse(pack):
    m = open(os.path.join(pack, "meta.bin"), "rb").read()
    at = 0
    def I(k=1):
        nonlocal at
        v = struct.unpack_from("<%di" % k, m, at); at += 4 * k
        return v[0] if k == 1 else v
    assert I() == 0x32504d48
    sprites = []; pic_refs = []
    ns = I()
    for s in range(ns):
        h = I(10); fr = [I(6) for _ in range(h[4])]
        sprites.append((h, fr))
        for x, y, fw, fh, pix, mask in fr:
            if fw and fh and pix >= 0: pic_refs.append((pix, fw, fh, "spr"))
    ni = I(); imgs = [I(3) for _ in range(ni)]
    for w, h, pix in imgs:
        if pix >= 0: pic_refs.append((pix, w, h, "img"))
    nf = I(); fonts = []
    for _ in range(nf):
        w, h, pix, ng, height = I(5); gl = [I(7) for _ in range(ng)]
        fonts.append({"w": w, "h": h, "pix": pix, "height": height, "glyphs": gl, "gl_off": at - 28 * ng})
        if pix >= 0: pic_refs.append((pix, w, h, "font"))
    return {"raw": m, "sprites": sprites, "imgs": imgs, "fonts": fonts, "pic_refs": pic_refs}

def main(argv):
    if len(argv) < 3:
        print(__doc__); return 2
    A, B = parse(argv[1]), parse(argv[2])
    ok = True
    def chk(cond, msg):
        nonlocal ok
        print(("OK   " if cond else "FAIL ") + msg)
        ok = ok and cond
    ra, rb = open(os.path.join(argv[1], "rooms.bin"), "rb").read(), open(os.path.join(argv[2], "rooms.bin"), "rb").read()
    chk(ra == rb, "rooms.bin byte-identical (%d bytes)" % len(ra))
    chk(len(A["sprites"]) == len(B["sprites"]) and A["sprites"] == B["sprites"], "all %d sprite records + frames identical" % len(A["sprites"]))
    chk(A["imgs"] == B["imgs"], "all %d background image records identical" % len(A["imgs"]))
    chk(len(A["fonts"]) == len(B["fonts"]), "%d font records on both sides" % len(A["fonts"]))
    changed_fonts = []
    for i, (fa, fb) in enumerate(zip(A["fonts"], B["fonts"])):
        same_dims = (fa["w"], fa["h"], fa["pix"], fa["height"]) == (fb["w"], fb["h"], fb["pix"], fb["height"])
        ma, mb = {g[0]: g for g in fa["glyphs"]}, {g[0]: g for g in fb["glyphs"]}
        common = [c for c in ma if c in mb]
        diff = [c for c in common if ma[c] != mb[c]]
        only_prompt = all(c in PROMPT_CHARS for c in diff)
        if fa["glyphs"] != fb["glyphs"]:
            changed_fonts.append((i, diff, same_dims, only_prompt, sorted(c for c in mb if c not in ma)))
            if not (same_dims and only_prompt and not (set(mb) - set(ma))):
                chk(False, "font %d: unexpected change (dims same=%s, changed chars=%r)" % (i, same_dims, diff))
        if fa["glyphs"] != fb["glyphs"] or fa["w"] != fb["w"] or fa["h"] != fb["h"]:
            pass
    print("prompt-font changes: %d fonts" % len(changed_fonts))
    for i, diff, same_dims, only_prompt, extra in changed_fonts:
        fb = B["fonts"][i]; ma = {g[0]: g for g in A["fonts"][i]["glyphs"]}; mb = {g[0]: g for g in fb["glyphs"]}
        print("  font %d: image %dx%d (dims same as ref: %s), glyph count %d -> %d; changed chars: %s" % (
            i, fb["w"], fb["h"], same_dims, len(A["fonts"][i]["glyphs"]), len(fb["glyphs"]), ",".join(map(str, diff))))
        for c in PROMPT_CHARS:
            if c not in mb: chk(False, "font %d missing prompt char %d" % (i, c)); continue
            g = mb[c]
            inside = 0 <= g[1] and 0 <= g[2] and g[1] + g[3] <= fb["w"] and g[2] + g[4] <= fb["h"]
            if not inside or g[5] <= 0 or g[4] != max(x[4] for x in fb["glyphs"]):
                chk(False, "font %d char %d bad record %r" % (i, c, g))
        print("    glyph records (ch:x,y,w,h,sh,of): " + " ".join("%d:%d,%d,%d,%d,%d,%d" % tuple(mb[c]) for c in PROMPT_CHARS))
    # pix.bin: differences confined to the changed font images
    pa = np.memmap(os.path.join(argv[1], "pix.bin"), np.uint32, mode="r")
    pb = np.memmap(os.path.join(argv[2], "pix.bin"), np.uint32, mode="r")
    chk(pa.shape == pb.shape, "pix.bin same size (%d pixels)" % pa.size)
    diff = np.nonzero(pa != pb)[0]
    allowed = np.zeros(pa.size, bool)
    for i, *_ in changed_fonts:
        fb = B["fonts"][i]; allowed[fb["pix"]:fb["pix"] + fb["w"] * fb["h"]] = True
    outside = int(np.count_nonzero(~allowed[diff])) if len(diff) else 0
    chk(outside == 0, "pix.bin: %d differing pixels, %d outside the %d changed prompt-font images (others unchanged)" % (len(diff), outside, len(changed_fonts)))
    chk(len(A["pic_refs"]) == len(B["pic_refs"]) and all(x[0] == y[0] and x[1] == y[1] and x[2] == y[2] for x, y in zip(A["pic_refs"], B["pic_refs"])), "all %d picture references (pix offset, w, h) identical" % len(A["pic_refs"]))
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main(sys.argv))
