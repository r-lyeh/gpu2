#!/usr/bin/env python3
# tools/scotland.py: the Scotland demo of Corange as a world: assets/scotland/heightmap.raw (1024 x 1024, 16 bit) and color.png (1024 x 1024) are mirrored 2 x 2 into the
# 2048 x 2048 files the renderer reads (2 m a texel over the 4 km world; the original was 0.5 m a texel, so the world is 4 x wider, and 3 x taller: a little gentler than the demo).
# Heights: the lowest ground sits at 0 m, the top at +192 m. The colour map is the painted map (alpha 1: no snow or rock rules on top; the fine mottling is added by the bake).
#   python tools/scotland.py        then, in a ticket:   heightmap assets/scotland_height.png   and   paint assets/scotland_paint.png        (numpy and Pillow)
import os
import numpy as np
from PIL import Image

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = os.path.join(root, "assets", "scotland")

def mirror(a):                                                # a seamless 2 x 2 tiling: every edge meets its own reflection
    return np.block([[a, a[:, ::-1]], [a[::-1], a[::-1, ::-1]]]) if a.ndim == 2 else np.concatenate([np.concatenate([a, a[:, ::-1]], 1), np.concatenate([a[::-1], a[::-1, ::-1]], 1)], 0)

raw = np.fromfile(os.path.join(src, "heightmap.raw"), dtype="<u2").reshape(1024, 1024).astype(np.float64)
h = 0.25 * 65535.0 + 0.75 * raw                              # 0 m at the lowest, +192 m at the highest (x3 the original's 64 m)
Image.fromarray(mirror(h).astype(np.uint16)).save(os.path.join(root, "assets", "scotland_height.png"), optimize=True)

col = np.asarray(Image.open(os.path.join(src, "color.png")).convert("RGB"))
rgba = np.dstack([mirror(col), np.full((2048, 2048), 255, np.uint8)])
Image.fromarray(rgba, "RGBA").save(os.path.join(root, "assets", "scotland_paint.png"), optimize=True)
print("wrote assets/scotland_height.png and assets/scotland_paint.png")
