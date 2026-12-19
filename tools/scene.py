#!/usr/bin/env python3
# tools/scene.py: writes assets/ruins.gltf, a dense test scene for the cluster / LOD path (about 180 000 triangles): a ring of fluted columns, five displaced
# rocks, a torus-knot statue on a pedestal, a floor slab and a small light. y up, about 3 x 3 units (14 m a unit once placed), centered on x and z.
# glTF 2.0 with the buffer embedded (base64).   python tools/scene.py   (stdlib only; takes a few seconds)
import base64, json, math, os, random, struct

def sub(a, b): return [a[i] - b[i] for i in range(3)]
def cross(a, b): return [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]
def norm(a):
    l = math.sqrt(sum(x*x for x in a)) or 1.0
    return [x / l for x in a]

def smooth_normals(pos, idx):
    nor = [[0.0, 0.0, 0.0] for _ in pos]
    for t in range(0, len(idx), 3):
        a, b, c = idx[t], idx[t+1], idx[t+2]
        n = cross(sub(pos[b], pos[a]), sub(pos[c], pos[a]))          # (the length is the area: bigger faces weigh more)
        for i in (a, b, c):
            for k in range(3): nor[i][k] += n[k]
    return [norm(n) for n in nor]

def lathe(profile, seg, cx, cz, ry=0.0):           # profile: (radius function of angle, y) rings from bottom to top
    pos, uv, idx = [], [], []
    for j, (rf, y) in enumerate(profile):
        for i in range(seg + 1):
            a = 2 * math.pi * i / seg
            r = rf(a)
            pos.append([cx + r * math.cos(a), y, cz + r * math.sin(a)]); uv.append([i / seg, j / (len(profile) - 1)])
    for j in range(len(profile) - 1):
        for i in range(seg):
            a = j * (seg + 1) + i; b = a + 1; c = a + seg + 1; d = c + 1
            idx += [a, c, b, b, c, d]              # (counter-clockwise seen from outside)
    return pos, uv, idx

def sphere_rock(subdiv, radius, cx, cy, cz, seed, squash):
    t = (1 + 5 ** 0.5) / 2
    v = [norm(p) for p in [[-1,t,0],[1,t,0],[-1,-t,0],[1,-t,0],[0,-1,t],[0,1,t],[0,-1,-t],[0,1,-t],[t,0,-1],[t,0,1],[-t,0,-1],[-t,0,1]]]
    f = [[0,11,5],[0,5,1],[0,1,7],[0,7,10],[0,10,11],[1,5,9],[5,11,4],[11,10,2],[10,7,6],[7,1,8],[3,9,4],[3,4,2],[3,2,6],[3,6,8],[3,8,9],[4,9,5],[2,4,11],[6,2,10],[8,6,7],[9,8,1]]
    for _ in range(subdiv):
        cache, nf = {}, []
        def mid(a, b):
            k = (min(a, b), max(a, b))
            if k not in cache:
                cache[k] = len(v); v.append(norm([(v[a][i] + v[b][i]) / 2 for i in range(3)]))
            return cache[k]
        for a, b, c in f:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            nf += [[a, ab, ca], [b, bc, ab], [c, ca, bc], [ab, bc, ca]]
        f = nf
    rnd = random.Random(seed)
    ph = [[rnd.uniform(0, 6.28) for _ in range(3)] for _ in range(6)]
    pos = []
    for p in v:
        d = 0.0; amp = 0.22; fr = 1.7
        for o in range(6):                                           # a few octaves of smooth sines: lumpy, with some fine detail
            d += amp * (math.sin(fr * p[0] * 3 + ph[o][0]) * math.sin(fr * p[1] * 3 + ph[o][1]) + math.sin(fr * p[2] * 3 + ph[o][2]) * 0.6)
            amp *= 0.5; fr *= 2.1
        r = radius * (1 + d * 0.5)
        pos.append([cx + p[0] * r, cy + p[1] * r * squash, cz + p[2] * r])
    idx = [i for tri in f for i in tri]
    return pos, [[0, 0]] * len(pos), idx

def knot(seg, tube, cx, cy, cz, scale, rad):
    pos, uv, idx = [], [], []
    def curve(u):
        return [math.sin(u) + 2 * math.sin(2 * u), math.cos(u) - 2 * math.cos(2 * u), -math.sin(3 * u)]
    for i in range(seg + 1):
        u = 2 * math.pi * i / seg
        p, q = curve(u), curve(u + 0.001)
        tg = norm(sub(q, p)); nn = norm(cross(tg, [0.3, 1, 0.2])); bn = cross(tg, nn)
        for j in range(tube + 1):
            a = 2 * math.pi * j / tube
            pos.append([cx + (p[0] + rad * (math.cos(a) * nn[0] + math.sin(a) * bn[0])) * scale, cy + (p[1] + rad * (math.cos(a) * nn[1] + math.sin(a) * bn[1])) * scale,
                        cz + (p[2] + rad * (math.cos(a) * nn[2] + math.sin(a) * bn[2])) * scale]); uv.append([i / seg, j / tube])
    for i in range(seg):
        for j in range(tube):
            a = i * (tube + 1) + j; b = a + 1; c = a + tube + 1; d = c + 1
            idx += [a, b, c, b, d, c]
    return pos, uv, idx

def box(cx, cz, hx, hz, h):
    c = [[cx-hx,0,cz-hz],[cx+hx,0,cz-hz],[cx+hx,0,cz+hz],[cx-hx,0,cz+hz],[cx-hx,h,cz-hz],[cx+hx,h,cz-hz],[cx+hx,h,cz+hz],[cx-hx,h,cz+hz]]
    pos, nor, idx = [], [], []
    for n, q in [([1,0,0],[1,2,6,5]),([-1,0,0],[3,0,4,7]),([0,1,0],[4,5,6,7]),([0,0,1],[2,3,7,6]),([0,0,-1],[0,1,5,4])]:
        b = len(pos); fp = [c[i] for i in q]; pos += fp; nor += [n] * 4
        w = cross(sub(fp[1], fp[0]), sub(fp[2], fp[0]))
        idx += [b, b+1, b+2, b, b+2, b+3] if sum(w[k] * n[k] for k in range(3)) > 0 else [b, b+2, b+1, b, b+3, b+2]
    return pos, nor, [[0, 0]] * 4 * 5, idx

stone, rock, gold, light, tiles = 0, 1, 2, 3, 4
mats = [("stone", [0.62,0.6,0.55,1], 0.85, 0.0), ("rock", [0.36,0.34,0.32,1], 0.95, 0.0), ("gold", [0.95,0.72,0.3,1], 0.35, 1.0), ("light", [0,0,0,1], 0.9, 0.0), ("tiles", [1,1,1,1], 1.0, 1.0)]
parts = []                                                              # (name, pos, normals or None, uv, idx, material)
def add(name, pos, uv, idx, m, nor=None): parts.append((name, pos, nor if nor else smooth_normals(pos, idx), uv, idx, m))

# floor slab: the cornell floor's tiles, 3 x 3 units
fl = [[-1.5,0,-1.5],[1.5,0,-1.5],[1.5,0,1.5],[-1.5,0,1.5]]
add("floor", fl, [[0,0],[6,0],[6,6],[0,6]], [0,2,1,0,3,2], tiles, [[0,1,0]] * 4)
# columns: a ring of 8, fluted, with a base and a capital (64 rings of 48 segments each)
for k in range(8):
    a = 2 * math.pi * k / 8 + 0.2
    prof = []
    for j in range(65):
        y = 1.0 * j / 64
        base = 1.0 + (0.35 * math.exp(-y * 40) if y < 0.15 else 0) + (0.3 * math.exp(-(1 - y) * 35) if y > 0.85 else 0)
        prof.append(((lambda r0: (lambda ang: r0 * (1 + 0.05 * math.cos(12 * ang))))(0.07 * base), y))
    pos, uv, idx = lathe(prof, 48, 1.15 * math.cos(a), 1.15 * math.sin(a))
    add("column%d" % k, pos, uv, idx, stone)
# rocks (20 480 triangles each)
for k, (x, z, r, sq) in enumerate([(-0.45, 0.3, 0.33, 0.8), (0.4, 0.55, 0.22, 0.9), (-0.1, -0.5, 0.28, 0.7), (0.6, -0.4, 0.18, 1.0), (-0.75, -0.35, 0.2, 0.85)]):
    pos, uv, idx = sphere_rock(5, r, x, r * sq * 0.6, z, 100 + k, sq)
    add("rock%d" % k, pos, uv, idx, rock)
# the statue: a torus knot on a pedestal
pb, pn, pu, pi_ = box(0.05, 0.0, 0.18, 0.18, 0.18)
add("pedestal", pb, pu, pi_, stone, pn)
pos, uv, idx = knot(256, 48, 0.05, 0.5, 0.0, 0.07, 0.8)
add("statue", pos, uv, idx, gold)
# a small light above it
pos, uv, idx = sphere_rock(2, 0.03, 0.05, 1.05, 0.0, 1, 1.0)
pos = [[0.05 + (p[0] - 0.05) / 1.0, p[1], p[2]] for p in pos]
add("light", pos, uv, idx, light)

blob = bytearray(); views, accs, meshes, nodes = [], [], [], []
def put(data, target, ctype, count, typ, extra=None):
    while len(blob) % 4: blob.append(0)
    views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data), "target": target})
    blob.extend(data)
    a = {"bufferView": len(views) - 1, "componentType": ctype, "count": count, "type": typ}
    if extra: a.update(extra)
    accs.append(a); return len(accs) - 1
tris = 0
for name, pos, nor, uv, idx, m in parts:
    flat = [c for v in pos for c in v]
    lo = [min(v[i] for v in pos) for i in range(3)]; hi = [max(v[i] for v in pos) for i in range(3)]
    ap = put(struct.pack("<%df" % len(flat), *flat), 34962, 5126, len(pos), "VEC3", {"min": lo, "max": hi})
    an = put(struct.pack("<%df" % (len(pos) * 3), *[c for v in nor for c in v]), 34962, 5126, len(nor), "VEC3")
    au = put(struct.pack("<%df" % (len(uv) * 2), *[c for v in uv for c in v]), 34962, 5126, len(uv), "VEC2")
    big = len(pos) > 65535
    ai = put(struct.pack("<%d%s" % (len(idx), "I" if big else "H"), *idx), 34963, 5125 if big else 5123, len(idx), "SCALAR")
    meshes.append({"name": name, "primitives": [{"attributes": {"POSITION": ap, "NORMAL": an, "TEXCOORD_0": au}, "indices": ai, "material": m}]})
    nodes.append({"name": name, "mesh": len(meshes) - 1})
    tris += len(idx) // 3

gltf = {
    "asset": {"version": "2.0", "generator": "gpu2 tools/scene.py"},
    "extensionsUsed": ["KHR_materials_emissive_strength"],
    "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
    "materials": [dict({"name": n, "pbrMetallicRoughness": dict({"baseColorFactor": c, "metallicFactor": mt, "roughnessFactor": r}, **(
                            {"baseColorTexture": {"index": 0}, "metallicRoughnessTexture": {"index": 2}} if n == "tiles" else {}))},
                       **({"emissiveFactor": [1.0, 0.85, 0.6], "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 14.0}}} if n == "light" else {}),
                       **({"normalTexture": {"index": 1}} if n == "tiles" else {}))
                  for n, c, r, mt in mats],
    "textures": [{"source": j} for j in range(3)],
    "images": [{"uri": "tex/tiles_%s.png" % kind} for kind in ("albedo", "normal", "mr")],
    "accessors": accs, "bufferViews": views,
    "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(blob)).decode()}],
}
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "ruins.gltf")
json.dump(gltf, open(out, "w", newline="\n"), separators=(",", ":"))
print(out, os.path.getsize(out), "bytes,", tris, "triangles in", len(parts), "parts")
