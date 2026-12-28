#!/usr/bin/env python3
"""cmp_ppm.py A.ppm B.ppm [--tol N] — compare two P6 PPMs (480x270 RGB).
Prints mean/max absolute channel difference, the percentage of pixels whose
largest channel difference exceeds the tolerance (default 8, i.e. the RGBA4444
rounding bound) and the first few worst pixels. Exit 0 if within thresholds
(mean <= 2.0, >tol pixels <= 3%), 1 otherwise.
usage: cmp_ppm.py a.ppm b.ppm [--tol 8] [--mean-max 2.0] [--pct-max 3.0]"""
import sys, numpy as np
from PIL import Image

def load(p):
    return np.asarray(Image.open(p).convert("RGB")).astype(np.int16)

def main(argv):
    if len(argv) < 3:
        print(__doc__); return 2
    a, b = load(argv[1]), load(argv[2])
    tol, mean_max, pct_max = 8, 2.0, 3.0
    args = argv[3:]
    for i in range(0, len(args) - 1):
        if args[i] == "--tol": tol = int(args[i + 1])
        elif args[i] == "--mean-max": mean_max = float(args[i + 1])
        elif args[i] == "--pct-max": pct_max = float(args[i + 1])
    if a.shape != b.shape:
        print("shape mismatch", a.shape, b.shape); return 1
    d = np.abs(a - b)
    dmax = d.max(axis=2)
    mean = d.mean(); worst = int(dmax.max())
    over = float((dmax > tol).mean() * 100.0)
    over32 = float((dmax > 32).mean() * 100.0)
    print("%s vs %s: mean %.3f, max %d, >%d: %.2f%% of pixels, >32: %.3f%%" % (argv[1], argv[2], mean, worst, tol, over, over32))
    ok = mean <= mean_max and over <= pct_max
    print("VERDICT", "PASS" if ok else "FAIL", "(thresholds: mean<=%.1f, >%d pixels<=%.1f%%)" % (mean_max, tol, pct_max))
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main(sys.argv))
