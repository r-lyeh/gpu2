#!/usr/bin/env python3
# tools/heightmap.py: writes a 16-bit grayscale test heightmap, assets/heightmap_test.png (2048 x 2048, the whole 4096 m world; 0 = -64 m, 65535 = +192 m): ridged mountains, a
# river valley and a flat plateau. Copy it to assets/heightmap.png (or `heightmap assets/heightmap_test.png` in a ticket) to use it; without a file the renderer uses its built-in noise.   python tools/heightmap.py [size]   (numpy and Pillow). A 4096 or 8192 file is streamed: the world grows to 2 m a texel (8192 m or 16384 m) and the height texture follows the camera. (Size 4096 writes heightmap_test_4096.png.)
import os, sys
import numpy as np
from PIL import Image

n = int(sys.argv[1]) if len(sys.argv) > 1 else 2048
rng = np.random.default_rng(7)
def value_noise(size, cells):
    g = rng.random((cells + 2, cells + 2))
    ys, xs = np.mgrid[0:size, 0:size] / size * cells
    x0, y0 = xs.astype(int), ys.astype(int); fx, fy = xs - x0, ys - y0
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    return (g[y0, x0] * (1 - fx) + g[y0, x0 + 1] * fx) * (1 - fy) + (g[y0 + 1, x0] * (1 - fx) + g[y0 + 1, x0 + 1] * fx) * fy
h = np.zeros((n, n)); amp = 1.0; tot = 0.0
for o in range(8):
    nz = value_noise(n, 4 << o)
    h += amp * (1.0 - np.abs(2 * nz - 1)) ** 2               # ridged
    tot += amp; amp *= 0.5
h /= tot
yy, xx = np.mgrid[0:n, 0:n] / n
river = np.exp(-(((xx - 0.5) + 0.12 * np.sin(yy * 9)) ** 2) / 0.0008)         # a winding valley down the middle
plateau = np.exp(-(((xx - 0.3) ** 2 + (yy - 0.4) ** 2) / 0.01))
h = h * (1 - 0.7 * river) * (1 - 0.6 * plateau) + 0.15 * plateau
h = (h - h.min()) / (h.max() - h.min())
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "heightmap_test.png" if n == 2048 else "heightmap_test_%d.png" % n)
Image.fromarray((h * 60000).astype(np.uint16)).save(out)
print(out, os.path.getsize(out), "bytes")
