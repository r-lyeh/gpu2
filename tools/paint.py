#!/usr/bin/env python3
# tools/paint.py: writes assets/paint_test.png, a painted map for the terrain (2048 x 2048 RGBA over the 4096 m world, 2 m a pixel; rgb: albedo, a: how much
# replaces the rules): a winding dirt road with soft edges and some patches of red flowers around the meadow anchor.  `paint assets/paint_test.png` in a ticket.
# Needs numpy and PIL (the image is written with PIL).  python tools/paint.py
import math, os, random
import numpy as np
from PIL import Image

N, WORLD = 2048, 4096.0
img = np.zeros((N, N, 4), np.float32)
ys, xs = np.mgrid[0:N, 0:N].astype(np.float32)
wx = (xs + 0.5) / N * WORLD - WORLD / 2       # world x of each pixel; the image's row is world z
wz = (ys + 0.5) / N * WORLD - WORLD / 2

def over(color, alpha):
    a = np.clip(alpha, 0.0, 1.0)[..., None]
    img[..., :3] = img[..., :3] * (1 - a) + np.array(color, np.float32) * a      # (premultiplied while painting)
    img[..., 3] = img[..., 3] * (1 - a[..., 0]) + a[..., 0]

road = [(-900, -900), (-700, -860), (-560, -760), (-470, -690), (-380, -600), (-300, -470), (-180, -400), (-40, -380), (120, -330)]
d = np.full((N, N), 1e9, np.float32)
for (x0, z0), (x1, z1) in zip(road, road[1:]):
    vx, vz = x1 - x0, z1 - z0
    t = np.clip(((wx - x0) * vx + (wz - z0) * vz) / (vx * vx + vz * vz), 0, 1)
    d = np.minimum(d, np.hypot(wx - (x0 + t * vx), wz - (z0 + t * vz)))
over((0.47, 0.36, 0.24), np.clip((4.0 - d) / 2.5, 0, 1) * 0.92)           # the road: 8 m wide, a soft edge
random.seed(3)
for _ in range(40):                                                         # flower patches
    cx, cz, r = random.uniform(-700, -150), random.uniform(-800, -300), random.uniform(5, 14)
    over((0.80, 0.16, 0.20) if random.random() < 0.5 else (0.95, 0.85, 0.25), np.clip((r - np.hypot(wx - cx, wz - cz)) / (0.5 * r), 0, 1) * 0.55 * (d > 6))
img[..., :3] /= np.maximum(img[..., 3:4], 1e-4)                                  # (straight alpha in the file)
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "paint_test.png")
Image.fromarray((img * 255 + 0.5).astype(np.uint8), "RGBA").save(out, optimize=True)
print("wrote", out)
