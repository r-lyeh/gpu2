#!/usr/bin/env python3
# tools/textures.py: writes the test textures of assets/cornell.gltf into assets/tex/ (256 x 256 PNGs: albedo, normal, metal-rough)
#   python tools/textures.py            needs numpy and Pillow
import os
import numpy as np
from PIL import Image

N = 256
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "tex")
os.makedirs(out, exist_ok=True)
rng = np.random.default_rng(7)

def noise(scale):                                   # smooth value noise in 0..1, tiling
    g = rng.random((scale, scale))
    t = np.linspace(0, scale, N, endpoint=False)
    i = t.astype(int); f = t - i; f = f * f * (3 - 2 * f)
    a = g[np.ix_(i, i)]; b = g[np.ix_(i, (i + 1) % scale)]; c = g[np.ix_((i + 1) % scale, i)]; d = g[np.ix_((i + 1) % scale, (i + 1) % scale)]
    fx = f[None, :]; fy = f[:, None]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

def normal_from_height(h, strength):
    dx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * strength
    dy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * strength
    n = np.stack([-dx, dy, np.ones_like(h)], -1)         # glTF: +y up in the image's v direction (the image's top row is v = 0)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return n * 0.5 + 0.5

def save(name, a):
    Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8)).save(os.path.join(out, name), optimize=True)

# bricks: 4 rows x 4 bricks per tile, running bond, mortar grooves
yy, xx = np.mgrid[0:N, 0:N]
rows, cols = 8, 4
row = (yy * rows) // N
xs = (xx * cols / N + 0.5 * (row % 2)) % 1.0
ys = (yy * rows / N) % 1.0
mortar = 0.06
inb = (xs > mortar) & (xs < 1 - mortar) & (ys > mortar * 1.6) & (ys < 1 - mortar * 1.6)
edge = np.minimum(np.minimum(xs - mortar, 1 - mortar - xs), np.minimum((ys - mortar * 1.6) / 1.6, (1 - mortar * 1.6 - ys) / 1.6))
h = np.where(inb, np.clip(edge * 14, 0, 1), 0.0) * 0.8 + noise(32) * 0.12
bid = rng.random((rows * 2, cols + 1))[row, ((xx * cols / N + 0.5 * (row % 2)) // 1).astype(int) % cols]
brick = np.stack([0.55 + 0.25 * bid, 0.20 + 0.10 * bid, 0.14 + 0.05 * bid], -1) * (0.85 + 0.3 * noise(48))[..., None]
mort = np.stack([0.62, 0.60, 0.55] * np.ones((N, N, 1)), -1).reshape(N, N, 3) * (0.8 + 0.3 * noise(64))[..., None]
save("bricks_albedo.png", np.where(inb[..., None], brick, mort))
save("bricks_normal.png", normal_from_height(h, 5.0))
mr = np.zeros((N, N, 3)); mr[..., 1] = np.where(inb, 0.8, 0.95); mr[..., 2] = 0.0         # glTF: g = roughness, b = metallic
save("bricks_mr.png", mr)

# tiles: 4 x 4 marble-ish squares, thin grout, glossy
tx = (xx * 4 // N); ty = (yy * 4 // N)
fx = (xx * 4 / N) % 1.0; fy = (yy * 4 / N) % 1.0
grout = (fx < 0.03) | (fx > 0.97) | (fy < 0.03) | (fy > 0.97)
dark = ((tx + ty) % 2).astype(float)
vein = np.abs(np.sin((xx + yy * 0.6) * 0.09 + noise(8) * 9.0)) ** 14
base = np.where(dark[..., None] > 0.5, np.array([0.16, 0.17, 0.20]), np.array([0.82, 0.80, 0.76]))
tile = base * (0.9 + 0.2 * noise(24))[..., None] + (vein * 0.25)[..., None]
save("tiles_albedo.png", np.where(grout[..., None], np.array([0.35, 0.34, 0.32]), tile))
ht = np.where(grout, 0.0, 1.0) * 0.5 + noise(64) * 0.02
save("tiles_normal.png", normal_from_height(np.clip(ht, 0, 1), 3.0))
mr = np.zeros((N, N, 3)); mr[..., 1] = np.where(grout, 0.9, 0.18); save("tiles_mr.png", mr)
print("textures in", out)

# ground detail for the terrain (assets/tex/ground_*.png, RGBA, tiling): rgb = albedo modulation (0.5 leaves the base colour as it is, the shader
# doubles it), a = height (0..1, the shader turns it into a bump). The base colours stay in the virtual texture; these only add the fine structure.
def fnoise(beta, seed):                              # tiling noise with a 1/f^beta power spectrum (FFT), normalised to 0..1 by its percentiles
    r = np.random.default_rng(seed)
    f = np.fft.fftfreq(N)
    k = np.sqrt(f[:, None] ** 2 + f[None, :] ** 2); k[0, 0] = 1.0
    s = np.fft.fft2(r.standard_normal((N, N))) / k ** (beta / 2.0)
    s[0, 0] = 0.0
    a = np.real(np.fft.ifft2(s))
    lo, hi = np.percentile(a, 2), np.percentile(a, 98)
    return np.clip((a - lo) / (hi - lo), 0, 1)

def save_rgba(name, rgb, h):
    Image.fromarray((np.clip(np.dstack([rgb, h]), 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(os.path.join(out, name), optimize=True)

def chroma(m, seed, amt):                            # a little per-channel variation around the grey modulation m
    return np.dstack([m + (fnoise(2.4, seed + c) - 0.5) * amt for c in range(3)])

g1 = fnoise(1.1, 11); g2 = fnoise(2.2, 12)           # grass: fine blades over a softer clumping
gh = 0.65 * g1 + 0.35 * g2
save_rgba("ground_grass.png", chroma(0.5 + (gh - 0.5) * 0.65, 20, 0.03), gh)

r1 = fnoise(2.0, 31)                                 # rock: ridged cracks (dark in the grooves) over grain
ridge = 1.0 - np.abs(2.0 * r1 - 1.0)
rh = np.clip(ridge ** 2.0 * 0.85 + fnoise(1.6, 32) * 0.15, 0, 1)
save_rgba("ground_rock.png", chroma(0.30 + rh * 0.45, 40, 0.02), rh)

s1 = fnoise(0.5, 51); rip = 0.5 + 0.5 * np.sin((yy / N * 6.0 + fnoise(2.5, 52) * 1.5) * 2 * np.pi)   # sand: grains and low ripples
sh_ = 0.75 * s1 + 0.25 * rip
save_rgba("ground_sand.png", chroma(0.5 + (sh_ - 0.5) * 0.45, 60, 0.015), sh_)

n1 = fnoise(1.6, 71)                                 # snow: soft, low contrast
save_rgba("ground_snow.png", chroma(0.5 + (n1 - 0.5) * 0.18, 80, 0.02), n1)
