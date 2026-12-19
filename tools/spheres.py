#!/usr/bin/env python3
# tools/spheres.py: writes assets/spheres.gltf, a Cornell-style room (open front, light in the ceiling, 2 x 2 x 2 units) with three spheres:
# gold metal (rough 0.15), steel metal (rough 0.45) and blue plastic (rough 0.1). The test for the indirect specular: a metal sphere shows
# the room (red and green walls) and, outside the probe volume, the sky.  python tools/spheres.py   (stdlib only; use `model assets/spheres.gltf`)
import base64, json, math, os, struct

def quad(p, n): return p, n
walls = [("floor", [[-1,0,-1],[1,0,-1],[1,0,1],[-1,0,1]], [0,1,0], 0), ("ceiling", [[-1,2,-1],[1,2,-1],[1,2,1],[-1,2,1]], [0,-1,0], 0),
         ("back", [[-1,0,-1],[1,0,-1],[1,2,-1],[-1,2,-1]], [0,0,1], 0), ("left", [[-1,0,-1],[-1,0,1],[-1,2,1],[-1,2,-1]], [1,0,0], 1),
         ("right", [[1,0,-1],[1,0,1],[1,2,1],[1,2,-1]], [-1,0,0], 2), ("light", [[-0.25,1.99,-0.25],[0.25,1.99,-0.25],[0.25,1.99,0.25],[-0.25,1.99,0.25]], [0,-1,0], 3)]
mats = [("white", [0.73,0.73,0.73,1], 0.9, 0.0), ("red", [0.65,0.05,0.05,1], 0.9, 0.0), ("green", [0.12,0.45,0.15,1], 0.9, 0.0), ("light", [0,0,0,1], 0.9, 0.0),
        ("gold", [1.0,0.78,0.34,1], 0.15, 1.0), ("steel", [0.9,0.9,0.92,1], 0.45, 1.0), ("plastic", [0.1,0.2,0.8,1], 0.1, 0.0)]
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
def sphere(name, cx, cz, r, m, nu=32, nv=16):
    pos, nor, uv, idx = [], [], [], []
    for j in range(nv + 1):
        t = math.pi * j / nv
        for i in range(nu + 1):
            s = 2 * math.pi * i / nu
            n = [math.sin(t) * math.cos(s), math.cos(t), math.sin(t) * math.sin(s)]
            pos.append([cx + r * n[0], r + r * n[1], cz + r * n[2]]); nor.append(n); uv.append([i / nu, j / nv])
    for j in range(nv):
        for i in range(nu):
            a = j * (nu + 1) + i; b = a + nu + 1
            idx += [a, a + 1, b, a + 1, b + 1, b]                      # counter-clockwise seen from outside (checked below)
    # winding check on one triangle: the geometric normal must point the way the vertex normal does
    p0, p1, p2 = pos[idx[3]], pos[idx[4]], pos[idx[5]]
    e1 = [p1[i] - p0[i] for i in range(3)]; e2 = [p2[i] - p0[i] for i in range(3)]
    c = [e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0]]
    if sum(c[i]*nor[idx[3]][i] for i in range(3)) < 0:
        idx = [idx[k + o] for k in range(0, len(idx), 3) for o in (0, 2, 1)]
    mesh(name, pos, nor, uv, idx, m)
sphere("gold", -0.55, 0.1, 0.3, 4); sphere("steel", 0.05, -0.15, 0.35, 5); sphere("plastic", 0.62, 0.2, 0.25, 6)
gltf = {"asset": {"version": "2.0", "generator": "gpu2 tools/spheres.py"}, "extensionsUsed": ["KHR_materials_emissive_strength"],
        "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
        "materials": [dict({"name": n, "pbrMetallicRoughness": {"baseColorFactor": c, "metallicFactor": mt, "roughnessFactor": r}},
                           **({"emissiveFactor": [1.0, 0.85, 0.6], "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 14.0}}} if n == "light" else {})) for n, c, r, mt in mats],
        "accessors": accs, "bufferViews": views, "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(blob)).decode()}]}
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "spheres.gltf")
json.dump(gltf, open(out, "w", newline="\n"))
print(out, os.path.getsize(out), "bytes")
