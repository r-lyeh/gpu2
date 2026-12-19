# tools/quad.py: writes assets/quad_one.gltf and assets/quad_two.gltf, a 10 x 10 m quad whose front face looks away from the "box" anchor
# (one-sided and doubleSided): the test for back-face culling and the doubleSided flag. stdlib only.
import base64, json, struct
pos = [(-5, 0, 0), (5, 0, 0), (5, 10, 0), (-5, 10, 0)]
nrm = [(0, 0, -1)] * 4
uv = [(0, 1), (1, 1), (1, 0), (0, 0)]
idx = [0, 2, 1, 0, 3, 2]                                   # clockwise seen from +z: the front looks toward -z
blob = b"".join(struct.pack("<3f", *p) for p in pos) + b"".join(struct.pack("<3f", *n) for n in nrm) + b"".join(struct.pack("<2f", *t) for t in uv) + struct.pack("<6H", *idx) + b"\0\0"
def make(path, two):
    g = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": "quad"}],
         "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0}]}],
         "materials": [{"name": "paper", "doubleSided": two, "pbrMetallicRoughness": {"baseColorFactor": [0.9, 0.2, 0.2, 1], "metallicFactor": 0, "roughnessFactor": 0.8}}],
         "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(blob).decode()}],
         "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 48}, {"buffer": 0, "byteOffset": 48, "byteLength": 48}, {"buffer": 0, "byteOffset": 96, "byteLength": 32}, {"buffer": 0, "byteOffset": 128, "byteLength": 12}],
         "accessors": [{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [-5, 0, 0], "max": [5, 10, 0]},
                       {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC3"},
                       {"bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC2"},
                       {"bufferView": 3, "componentType": 5123, "count": 6, "type": "SCALAR"}]}
    json.dump(g, open(path, "w"))
make("assets/quad_one.gltf", False)
make("assets/quad_two.gltf", True)
