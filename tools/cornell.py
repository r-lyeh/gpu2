#!/usr/bin/env python3
# tools/cornell.py: writes assets/cornell.gltf, a Cornell box (open front, light in the ceiling, walls 0.08 thick), 2 x 2 x 2 units inside, y up, centered on x and z.
# glTF 2.0 with the buffer embedded (base64), so the repo carries no .bin.   python tools/cornell.py
import base64, json, math, os, struct

def sub(a, b): return [a[i] - b[i] for i in range(3)]
def cross(a, b): return [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]
def dot(a, b): return sum(a[i]*b[i] for i in range(3))

def quad(p, n):                                   # 4 corners in a loop, counter-clockwise seen from the side n points to
    c = cross(sub(p[1], p[0]), sub(p[2], p[0]))
    if dot(c, n) < 0: p = [p[0], p[3], p[2], p[1]]
    return p, n

def box(cx, cz, w, h, d, yaw):                    # on the floor, rotated about y
    s, c = math.sin(yaw), math.cos(yaw)
    def pt(x, y, z): return [cx + x*c + z*s, y, cz - x*s + z*c]
    def nm(x, y, z): return [x*c + z*s, y, -x*s + z*c]
    hx, hz = w / 2, d / 2
    faces = []
    for (n, q) in [((1,0,0), [(hx,0,-hz),(hx,0,hz),(hx,h,hz),(hx,h,-hz)]), ((-1,0,0), [(-hx,0,-hz),(-hx,0,hz),(-hx,h,hz),(-hx,h,-hz)]),
                   ((0,1,0), [(-hx,h,-hz),(hx,h,-hz),(hx,h,hz),(-hx,h,hz)]), ((0,-1,0), [(-hx,0,-hz),(hx,0,-hz),(hx,0,hz),(-hx,0,hz)]),
                   ((0,0,1), [(-hx,0,hz),(hx,0,hz),(hx,h,hz),(-hx,h,hz)]), ((0,0,-1), [(-hx,0,-hz),(hx,0,-hz),(hx,h,-hz),(-hx,h,-hz)])]:
        faces.append(quad([pt(*v) for v in q], nm(*n)))
    return faces

white, red, green, light, tiles, bricks = 0, 1, 2, 3, 4, 5
T = 0.08                                           # the walls are slabs, not single quads: seen from outside they are solid (the inner faces are where the old quads were)
def slab(x0, x1, y0, y1, z0, z1):                  # a box from two corners, six faces, counter-clockwise from outside
    return [quad([[x0,y0,z0],[x1,y0,z0],[x1,y1,z0],[x0,y1,z0]], [0,0,-1]), quad([[x0,y0,z1],[x1,y0,z1],[x1,y1,z1],[x0,y1,z1]], [0,0,1]),
            quad([[x0,y0,z0],[x0,y0,z1],[x0,y1,z1],[x0,y1,z0]], [-1,0,0]), quad([[x1,y0,z0],[x1,y0,z1],[x1,y1,z1],[x1,y1,z0]], [1,0,0]),
            quad([[x0,y0,z0],[x1,y0,z0],[x1,y0,z1],[x0,y0,z1]], [0,-1,0]), quad([[x0,y1,z0],[x1,y1,z0],[x1,y1,z1],[x0,y1,z1]], [0,1,0])]
parts = [                                          # (name, faces, material)
    ("floor",   slab(-1-T, 1+T, -T, 0, -1-T, 1), tiles),
    ("ceiling", slab(-1-T, 1+T, 2, 2+T, -1-T, 1), white),
    ("back",    slab(-1-T, 1+T, 0, 2, -1-T, -1), white),      # (between floor and ceiling, as the sides: their edges and its outer face lay in one plane and fought)
    ("left",    slab(-1-T, -1, 0, 2, -1, 1), red),
    ("right",   slab(1, 1+T, 0, 2, -1, 1), green),
    ("short_box", box(0.38, 0.32, 0.6, 0.6, 0.6, math.radians(-18)), white),
    ("tall_box",  box(-0.36, -0.28, 0.6, 1.2, 0.6, math.radians(20)), bricks),
    ("light",   [quad([[-0.25,1.99,-0.25],[0.25,1.99,-0.25],[0.25,1.99,0.25],[-0.25,1.99,0.25]], [0,-1,0])], light),
]
mats = [("white", [0.73,0.73,0.73,1], 0.9), ("red", [0.65,0.05,0.05,1], 0.9), ("green", [0.12,0.45,0.15,1], 0.9), ("light", [0,0,0,1], 0.9), ("tiles", [1,1,1,1], 1.0), ("bricks", [1,1,1,1], 1.0)]
textured = {tiles: ("tiles", 2.0), bricks: ("bricks", 8.0)}      # material -> (texture set in assets/tex, repeats per unit)

blob = bytearray()
views, accs, meshes, nodes = [], [], [], []
def add(data, target, ctype, count, typ, extra=None):
    while len(blob) % 4: blob.append(0)
    views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data), "target": target})
    blob.extend(data)
    a = {"bufferView": len(views) - 1, "componentType": ctype, "count": count, "type": typ}
    if extra: a.update(extra)
    accs.append(a)
    return len(accs) - 1

for name, faces, m in parts:
    pos, nor, idx, uvs = [], [], [], []
    for p, n in faces:
        b = len(pos)
        pos += p; nor += [n] * 4
        e1, e2 = sub(p[1], p[0]), sub(p[3], p[0])                    # planar uv from the face's own edges: the texture keeps its proportions on every face
        l1, l2 = math.sqrt(dot(e1, e1)), math.sqrt(dot(e2, e2))
        ppu = textured[m][1] if m in textured else 1.0
        uvs += [[dot(sub(q, p[0]), e1) / l1 * ppu, dot(sub(q, p[0]), e2) / l2 * ppu] for q in p]
        idx += [b, b + 1, b + 2, b, b + 2, b + 3]
    flat = [c for v in pos for c in v]
    lo = [min(v[i] for v in pos) for i in range(3)]; hi = [max(v[i] for v in pos) for i in range(3)]
    ap = add(struct.pack("<%df" % len(flat), *flat), 34962, 5126, len(pos), "VEC3", {"min": lo, "max": hi})
    an = add(struct.pack("<%df" % (len(pos) * 3), *[c for v in nor for c in v]), 34962, 5126, len(nor), "VEC3")
    au = add(struct.pack("<%df" % (len(uvs) * 2), *[c for v in uvs for c in v]), 34962, 5126, len(uvs), "VEC2")
    ai = add(struct.pack("<%dH" % len(idx), *idx), 34963, 5123, len(idx), "SCALAR")
    meshes.append({"name": name, "primitives": [{"attributes": {"POSITION": ap, "NORMAL": an, "TEXCOORD_0": au}, "indices": ai, "material": m}]})
    nodes.append({"name": name, "mesh": len(meshes) - 1})

gltf = {
    "asset": {"version": "2.0", "generator": "gpu2 tools/cornell.py"},
    "extensionsUsed": ["KHR_materials_emissive_strength"],
    "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
    "materials": [dict({"name": n, "pbrMetallicRoughness": dict({"baseColorFactor": c, "metallicFactor": 0.0, "roughnessFactor": r}, **(
                            {"baseColorTexture": {"index": 3 * k}, "metallicRoughnessTexture": {"index": 3 * k + 2}, "metallicFactor": 1.0} if i in textured else {}))},
                       **({"emissiveFactor": [1.0, 0.85, 0.6], "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 14.0}}} if n == "light" else {}),
                       **({"normalTexture": {"index": 3 * k + 1}} if i in textured else {}))
                  for i, (n, c, r) in enumerate(mats) for k in [list(textured).index(i) if i in textured else 0]],
    "textures": [{"source": j} for j in range(3 * len(textured))],
    "images": [{"uri": "tex/%s_%s.png" % (textured[m][0], kind)} for m in textured for kind in ("albedo", "normal", "mr")],
    "accessors": accs, "bufferViews": views,
    "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(blob)).decode()}],
}
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "cornell.gltf")
json.dump(gltf, open(out, "w", newline="\n"), indent=1)
print(out, os.path.getsize(out), "bytes")
