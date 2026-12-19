#!/usr/bin/env python3
# tools/paint_tiles.py: splits a big painted map (one square RGBA .png, 2 m a texel: 2048 px = the 4096 m world, 8192 px = 16 km) into the folder the streamed paint reads:
#   <out>/t_<i>_<j>.png   256 x 256 texels (512 m), i and j counted from the world's corner (x and z); tiles that are fully clear are not written (a missing tile is clear)
#   <out>/overview.png    the whole world at up to 1024 x 1024 (what the far levels of the virtual texture read)
# python tools/paint_tiles.py assets/paint_test.png assets/paint_tiles      then   painttiles assets/paint_tiles   in a ticket.   Needs PIL and numpy.
import os, sys
import numpy as np
from PIL import Image

src, out = sys.argv[1], sys.argv[2]
im = Image.open(src).convert("RGBA")
n = im.size[0]
assert im.size[0] == im.size[1] and n % 256 == 0, "the map must be square, a multiple of 256 texels"
os.makedirs(out, exist_ok=True)
a = np.array(im)
t = 0
for j in range(n // 256):
    for i in range(n // 256):
        tile = a[j * 256:(j + 1) * 256, i * 256:(i + 1) * 256]
        if tile[..., 3].max() == 0:
            continue
        Image.fromarray(tile, "RGBA").save(os.path.join(out, "t_%d_%d.png" % (i, j)), optimize=True)
        t += 1
ov = min(n, 1024)
# the overview: a box average of the premultiplied colour (a plain resize would bleed the clear texels' black into the edges)
f = n // ov
p = a.astype(np.float32) / 255.0
p[..., :3] *= p[..., 3:4]
p = p.reshape(ov, f, ov, f, 4).mean(axis=(1, 3))
p[..., :3] /= np.maximum(p[..., 3:4], 1e-4)
Image.fromarray((np.clip(p, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(os.path.join(out, "overview.png"), optimize=True)
print("wrote %d tiles and the %d x %d overview to %s" % (t, ov, ov, out))
