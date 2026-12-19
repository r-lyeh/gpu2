#!/usr/bin/env python3
# tools/hall.py: writes assets/hall.gltf, a long hall (2 wide, 2 high, 12 long, open at both ends) with 12 small ceiling lamps in four colours:
# the test for many lights (each lamp is one point light; `model assets/hall.gltf`).  python tools/hall.py   (stdlib only)
import base64, json, math, os, struct

walls = [("floor", [[-1,0,-6],[1,0,-6],[1,0,6],[-1,0,6]], [0,1,0], 0), ("ceiling", [[-1,2,-6],[1,2,-6],[1,2,6],[-1,2,6]], [0,-1,0], 0),
         ("left", [[-1,0,-6],[-1,0,6],[-1,2,6],[-1,2,-6]], [1,0,0], 0), ("right", [[1,0,-6],[1,0,6],[1,2,6],[1,2,-6]], [-1,0,0], 0)]
lamp_cols = [[1.0,0.8,0.5], [0.5,0.7,1.0], [1.0,0.3,0.25], [0.35,1.0,0.45]]
mats = [("white", [0.73,0.73,0.73,1], 0.8, 0.0)] + [("lamp%d" % i, [0,0,0,1], 0.9, 0.0) for i in range(4)]
blob = bytearray(); views, accs, meshes, nodes = [], [], [], []
def add(data, target, ctype, count, typ, extra=None):
    while len(blob) % 4: blob.append(0)
    views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data), "target": target}); blob.extend(data)
    a = {"bufferView": len(views) - 1, "componentType": ctype, "count": count, "type": typ}
    if extra: a.update(extra)
    accs.append(a); return len(accs) - 1
def mesh(name, pos, nor, uv, idx, m):
    flat = [c for v in pos for c in v]
    lo = [min(v[i] for v in pos) for i in range(3)]; hi = [max(v[i] for v in pos) for i in range(3)]
    ap = add(struct.pack("<%df" % len(flat), *flat), 34962, 5126, len(pos), "VEC3", {"min": lo, "max": hi})
    an = add(struct.pack("<%df" % (len(nor) * 3), *[c for v in nor for c in v]), 34962, 5126, len(nor), "VEC3")
    au = add(struct.pack("<%df" % (len(uv) * 2), *[c for v in uv for c in v]), 34962, 5126, len(uv), "VEC2")
    ai = add(struct.pack("<%dH" % len(idx), *idx), 34963, 5123, len(idx), "SCALAR")
    meshes.append({"name": name, "primitives": [{"attributes": {"POSITION": ap, "NORMAL": an, "TEXCOORD_0": au}, "indices": ai, "material": m}]})
    nodes.append({"name": name, "mesh": len(meshes) - 1})
for name, p, n, m in walls:
    e1 = [p[1][i] - p[0][i] for i in range(3)]; e2 = [p[3][i] - p[0][i] for i in range(3)]
    c = [e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0]]
    idx = [0, 1, 2, 0, 2, 3] if sum(c[i]*n[i] for i in range(3)) > 0 else [0, 2, 1, 0, 3, 2]
    mesh(name, p, [n] * 4, [[0,0],[1,0],[1,1],[0,1]], idx, m)
def box(name, lo, hi, m):                                                   # an axis-aligned box, six quads facing out
    x0, y0, z0 = lo; x1, y1, z1 = hi
    faces = [([[x1,y0,z0],[x1,y0,z1],[x1,y1,z1],[x1,y1,z0]], [1,0,0]), ([[x0,y0,z1],[x0,y0,z0],[x0,y1,z0],[x0,y1,z1]], [-1,0,0]),
             ([[x0,y1,z0],[x1,y1,z0],[x1,y1,z1],[x0,y1,z1]], [0,1,0]), ([[x0,y0,z1],[x1,y0,z1],[x1,y0,z0],[x0,y0,z0]], [0,-1,0]),
             ([[x1,y0,z1],[x0,y0,z1],[x0,y1,z1],[x1,y1,z1]], [0,0,1]), ([[x0,y0,z0],[x1,y0,z0],[x1,y1,z0],[x0,y1,z0]], [0,0,-1])]
    for i, (p, n) in enumerate(faces):
        e1 = [p[1][k] - p[0][k] for k in range(3)]; e2 = [p[3][k] - p[0][k] for k in range(3)]
        c = [e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0]]
        idx = [0, 1, 2, 0, 2, 3] if sum(c[k]*n[k] for k in range(3)) > 0 else [0, 2, 1, 0, 3, 2]      # counter-clockwise seen from outside
        mesh("%s%d" % (name, i), p, [n] * 4, [[0,0],[1,0],[1,1],[0,1]], idx, m)
for j, z in enumerate((-4.0, -2.0, 0.0, 2.0, 4.0)):                          # baffles hanging from the ceiling between the lamps: each lamp lights its own stretch, and its shadow shows it
    box("baffle%d" % j, [-1.0, 1.1, z - 0.04], [0.55 if j % 2 == 0 else 1.0, 2.0, z + 0.04], 0)
    if j % 2 == 0: box("pillar%d" % j, [-0.9, 0.0, z - 0.1], [-0.7, 1.1, z + 0.1], 0)
k = 0
for row, x in enumerate((-0.5, 0.5)):
    for j in range(6):
        z = -5.0 + 2.0 * j; h = 0.12
        p = [[x-h,1.99,z-h],[x+h,1.99,z-h],[x+h,1.99,z+h],[x-h,1.99,z+h]]
        mesh("lamp%d" % k, p, [[0,-1,0]] * 4, [[0,0],[1,0],[1,1],[0,1]], [0, 2, 1, 0, 3, 2], 1 + k % 4); k += 1
gltf = {"asset": {"version": "2.0", "generator": "gpu2 tools/hall.py"}, "extensionsUsed": ["KHR_materials_emissive_strength"],
        "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
        "materials": [dict({"name": n, "pbrMetallicRoughness": {"baseColorFactor": c, "metallicFactor": mt, "roughnessFactor": r}},
                           **({"emissiveFactor": lamp_cols[int(n[4:])], "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 0.8}}} if n.startswith("lamp") else {})) for n, c, r, mt in mats],
        "accessors": accs, "bufferViews": views, "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(blob)).decode()}]}
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "hall.gltf")
json.dump(gltf, open(out, "w", newline="\n"))
print("wrote", out)
