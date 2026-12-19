#!/usr/bin/env python3
"""motion.py: how much the picture flickers while the camera moves.

    python3 tools/motion.py ticket > out/motion.txt      the ticket: twelve short moves (two of them none at all), every frame a shot (tools/host.bat or gpu2 --serve runs it)
    python3 tools/motion.py measure out/motion [WORST]   the numbers, and WORST.png: where it flickers, one row a move

A pixel flickers when it differs from the mean of the frame before and the frame after it, both moved to where the camera has them (optical flow). Parts that the move uncovers are left out.
The unit is one step of 255. Wind and small animals are off: they are meant to move. Needs numpy and opencv-python."""
import sys, glob, os
MOVES = [  # name, start: x y z yaw pitch, end, frames
    ("box_still",  (-128.64, 12.04, -28.90, -6.744, -0.24), (-128.64, 12.04, -28.90, -6.744, -0.24), 14),
    ("box_walk",   (-128.64, 12.04, -28.90, -6.744, -0.24), (-129.40, 12.10, -30.60, -6.744, -0.24), 24),
    ("forest_walk", (-180.0, 8.82, 468.0, 2.356, -0.10), (-178.7, 9.0, 469.3, 2.356, -0.10), 24),
    ("forest_turn", (-180.0, 8.82, 468.0, 2.20, 0.0), (-180.0, 8.82, 468.0, 2.50, 0.0), 24),
    ("glade_walk", (1056.0, 16.33, -228.0, -0.7854, 0.0), (1054.7, 16.3, -229.3, -0.7854, 0.0), 24),
    ("meadow_fly", (-859.8, 26.5, -740.4, -0.81, -0.25), (-862.0, 27.0, -742.4, -0.81, -0.25), 24),
    ("cliff_turn", (-5.0, 14.2, 418.0, -0.15, 0.2), (-5.0, 14.2, 418.0, 0.10, 0.2), 24),
    ("lake_walk",  (1035.0, 1.0, 272.0, 0.1, -0.1), (1036.0, 1.0, 270.5, 0.1, -0.1), 24),
    # the world that is built (assets/world.txt)
    ("hamlet_walk", (258.6, 12.1, -477.74, 2.7662, -0.027), (259.19, 12.1, -476.25, 2.7662, -0.027), 24),
    ("corn_still", (227.72, 10.59, -384.88, 0.3441, -0.05), (227.72, 10.59, -384.88, 0.3441, -0.05), 14),      # (a walk through a field says nothing: stalks that pass each other count as flicker, and a perfect picture had a worse number than ours)
    ("oldwood_walk", (628.72, 18.24, -604.03, -2.3606, 0.2355), (627.59, 18.24, -602.89, -2.3606, 0.2355), 24),
    ("castle_turn", (307.57, 19.59, -747.78, -2.1598, 0.1686), (307.57, 19.59, -747.78, -1.9098000000000002, 0.1686), 24)]

def ticket(res):
    o = ["quality 9"] + (["dial res %g" % res] if res < 1 else []) + ["clock 60", "wind 40 0", "life 0 0 0 0 0 0 0", "clouds 0", "sun 60 40", "lens 0 0 0"]
    for n, a, b, f in MOVES:
        o += ["cam %g %g %g %g %g" % a, "settle! 60"]
        o += ["fly %s %g %g %g %g %g %d 1" % ((n,) + b + (f,))]
    print("\n".join(o))

def measure(d, out):
    import numpy as np, cv2
    rows, tot = [], []
    for n, a, b, f in MOVES:
        fs = sorted(glob.glob(os.path.join(d, n + "_[0-9]*.png")))[4:]
        if len(fs) < 3: continue
        im = [cv2.imread(x) for x in fs]; g = [cv2.cvtColor(i, cv2.COLOR_BGR2GRAY) for i in im]; h, w = g[0].shape
        dis = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM); gx, gy = np.meshgrid(np.arange(w, dtype=np.float32), np.arange(h, dtype=np.float32))
        acc, cnt = np.zeros((h, w), np.float32), np.zeros((h, w), np.float32)
        for k in range(1, len(im) - 1):
            W, ok = [], np.ones((h, w), bool)
            for o in (k - 1, k + 1):
                fl = dis.calc(g[k], g[o], None); bk = dis.calc(g[o], g[k], None); X, Y = gx + fl[..., 0], gy + fl[..., 1]
                b2 = cv2.remap(bk, X, Y, cv2.INTER_LINEAR); ok &= (np.hypot(fl[..., 0] + b2[..., 0], fl[..., 1] + b2[..., 1]) < 0.7) & (X > 1) & (Y > 1) & (X < w - 2) & (Y < h - 2)
                W.append(cv2.remap(im[o], X, Y, cv2.INTER_CUBIC).astype(np.float32))
            e = np.abs(im[k].astype(np.float32) - 0.5 * (W[0] + W[1])).mean(2); acc += e * ok; cnt += ok
        m = acc / np.maximum(cnt, 1); good = cnt > 0.4 * (len(im) - 2); v = m[good]
        tot.append(v.mean()); print("%-12s mean %5.2f   worst 5%% %6.2f   (%d frames, %d%% of the picture)" % (n, v.mean(), np.sort(v)[-len(v) // 20:].mean(), len(im), 100 * good.mean()))
        rows.append(np.hstack([im[len(im) // 2], cv2.cvtColor(np.clip(m * good * 8, 0, 255).astype(np.uint8), cv2.COLOR_GRAY2BGR)]))
    print("all          mean %5.2f" % (sum(tot) / max(len(tot), 1)))
    if out and rows: cv2.imwrite(out + ".png", np.vstack(rows))

if len(sys.argv) > 1 and sys.argv[1] == "ticket": ticket(float(sys.argv[2]) if len(sys.argv) > 2 else 1.0)
elif len(sys.argv) > 2 and sys.argv[1] == "measure": measure(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None)
else: print(__doc__)
