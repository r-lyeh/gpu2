#!/usr/bin/env python3
"""tune.py: what each of the planner's dials is worth: how far each of its steps takes the picture away from the one without limits (Ctrl+Enter), over seven views.

    python3 tools/tune.py ticket [VIEW ..] > out/tune.txt     (gpu2 --serve or tools/host.bat runs it: about a minute a view on a GPU)
    python3 tools/tune.py measure out/tune                     prints the table for src/plan.c (pl_loss)

The distance: lightness and colour (Lab) at two sizes, so that a lost shadow counts, a lost leaf counts less, and grain does not. In units of 0.01. Needs numpy and opencv-python."""
import sys, os
VIEWS = ["lake", "glade", "forest", "falls", "meadow", "vista", "box"]
DIALS = {"ao": [.75, .5, .25], "air": [.5, 0], "detail": [.5], "pages": [.75, .5, .25], "probes": [.75, .5, .25], "ground": [.5, 0], "upscale": [0], "veg": [.75, .5, .25], "geom": [.75, .5, .25], "res": [.75, .5, .25, 0]}

def ticket(views):
    o = ["quality 9", "clock 60", "wind 40 0", "life 0 0 0 0 0 0 0", "clouds 1 0.3", "sun 60 40", "lens 0 0 0"]
    for v in views:
        o += ["anchor " + v, "settle! 40", "ultra 1", "settle! 30", "size 640 480", "average 1", "settle! 40", "shot %s_ref" % v, "average 0", "size 0", "ultra 0", "settle! 40", "shot %s_full" % v]
        for d, xs in DIALS.items():
            for x in xs: o += ["dial %s %g" % (d, x), "settle! 24", "shot %s_%s_%d" % (v, d, round(x * 100))]
            o += ["dial %s 1" % d]
    print("\n".join(o))

def measure(d):
    import numpy as np, cv2
    def lab(n):
        a = cv2.imread(os.path.join(d, n + ".png")); a = cv2.resize(a, (640, 480), interpolation=cv2.INTER_LINEAR if a.shape[1] != 640 else cv2.INTER_NEAREST)
        a = cv2.cvtColor(a.astype(np.float32) / 255, cv2.COLOR_BGR2LAB); return [cv2.GaussianBlur(a, (0, 0), s) for s in (0.8, 3.0)]
    def far(a, b): return sum(w * float(np.sqrt(((x - y) ** 2).sum(-1)).mean()) for w, x, y in zip((.5, .5), a, b))
    tot = {}
    for v in VIEWS:
        if not os.path.exists(os.path.join(d, v + "_ref.png")): continue
        ref, full = lab(v + "_ref"), lab(v + "_full"); e0 = far(ref, full)
        for k, xs in DIALS.items():
            for x in xs: tot.setdefault((k, x), []).append(far(ref, lab("%s_%s_%d" % (v, k, round(x * 100)))) - e0)
        print("%-8s everything on is %.2f from the picture without limits" % (v, e0))
    for k, xs in DIALS.items(): print("%-8s" % k, "  ".join("%.2f: %5.1f (worst view %5.1f)" % (x, 100 * np.mean(tot[k, x]), 100 * max(tot[k, x])) for x in xs))

if __name__ == "__main__": ticket(sys.argv[2:] or VIEWS) if sys.argv[1] == "ticket" else measure(sys.argv[2])
