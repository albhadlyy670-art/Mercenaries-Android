"""python tools/scene_mesh.py IN.glb OUT.nws (NWS1, gameplay/nwscene.h)"""
import json
import struct
import sys
from pathlib import Path

COMPONENT = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
MATERIAL_NAME = 16
OBJECT_NAME = 32


def read_glb(data):
    magic, version, length = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF" or version != 2:
        raise ValueError("not a glTF 2 binary")
    gltf, binary, at = None, b"", 12
    while at < length:
        size, kind = struct.unpack_from("<I4s", data, at)
        chunk = data[at + 8:at + 8 + size]
        if kind == b"JSON":
            gltf = json.loads(chunk)
        elif kind == b"BIN\0":
            binary = chunk
        at += 8 + size
    return gltf, binary


def view_bytes(gltf, binary, index):
    view = gltf["bufferViews"][index]
    at = view.get("byteOffset", 0)
    return binary[at:at + view["byteLength"]]


def accessor(gltf, binary, index):
    acc = gltf["accessors"][index]
    view = gltf["bufferViews"][acc["bufferView"]]
    fmt = COMPONENT[acc["componentType"]]
    width = WIDTH[acc["type"]]
    item = struct.calcsize("<" + fmt)
    stride = view.get("byteStride", item * width)
    base = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    out = []
    for i in range(acc["count"]):
        vals = struct.unpack_from("<" + fmt * width, binary, base + i * stride)
        if acc.get("normalized"):
            top = float((1 << (8 * item)) - 1) if fmt in "BHI" else float((1 << (8 * item - 1)) - 1)
            vals = tuple(x / top for x in vals)
        out.append(vals)
    return out


def srgb(c):
    return 12.92 * c if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055


def local_matrix(node):
    if "matrix" in node:
        return list(node["matrix"])
    t = node.get("translation", [0, 0, 0])
    x, y, z, w = node.get("rotation", [0, 0, 0, 1])
    s = node.get("scale", [1, 1, 1])
    r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [r[0][0] * s[0], r[1][0] * s[0], r[2][0] * s[0], 0.0,
            r[0][1] * s[1], r[1][1] * s[1], r[2][1] * s[1], 0.0,
            r[0][2] * s[2], r[1][2] * s[2], r[2][2] * s[2], 0.0,
            t[0], t[1], t[2], 1.0]


def multiply(a, b):
    return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4)]


def images(gltf, binary):
    out = []
    for img in gltf.get("images", []):
        if img.get("mimeType") != "image/png" or "bufferView" not in img:
            raise ValueError(f"image {img.get('name')}: only PNG inside the file")
        out.append(view_bytes(gltf, binary, img["bufferView"]))
    return out


def materials(gltf):
    out = []
    for m in gltf.get("materials", []):
        name = m.get("name", "")
        if not name or len(name.encode()) > MATERIAL_NAME:
            raise ValueError(f"material name {name!r}: 1 to {MATERIAL_NAME} bytes")
        tex = m.get("pbrMetallicRoughness", {}).get("baseColorTexture")
        out.append((name, gltf["textures"][tex["index"]]["source"] if tex else -1))
    return out


def meshes(gltf, binary):
    out = []
    for mesh in gltf.get("meshes", []):
        parts = []
        for prim in mesh["primitives"]:
            if prim.get("mode", 4) != 4 or "material" not in prim:
                raise ValueError(f"mesh {mesh.get('name')}: only triangle lists with a material")
            att = prim["attributes"]
            pos = accessor(gltf, binary, att["POSITION"])
            nrm = accessor(gltf, binary, att["NORMAL"]) if "NORMAL" in att else None
            tex = accessor(gltf, binary, att["TEXCOORD_0"]) if "TEXCOORD_0" in att else None
            col = accessor(gltf, binary, att["COLOR_0"]) if "COLOR_0" in att else None
            idx = [i[0] for i in accessor(gltf, binary, prim["indices"])] if "indices" in prim else \
                list(range(len(pos)))
            verts = []
            for i, p in enumerate(pos):
                c = (list(col[i]) + [1.0])[:4] if col else [1.0, 1.0, 1.0, 1.0]
                rgba = [max(0, min(255, round(x * 255))) for x in (srgb(c[0]), srgb(c[1]), srgb(c[2]), c[3])]
                verts.append((p, nrm[i] if nrm else (0.0, 1.0, 0.0), tex[i] if tex else (0.0, 0.0), rgba))
            parts.append((prim["material"], verts, idx))
        out.append(parts)
    return out


def objects(gltf):
    out = []

    def walk(index, parent):
        node = gltf["nodes"][index]
        m = multiply(parent, local_matrix(node))
        if "mesh" in node:
            name = node.get("name", "")
            if not name or len(name.encode()) > OBJECT_NAME:
                raise ValueError(f"object name {name!r}: 1 to {OBJECT_NAME} bytes")
            out.append((name, node["mesh"], m))
        for child in node.get("children", []):
            walk(child, m)
    identity = [1.0 if r == c else 0.0 for c in range(4) for r in range(4)]
    scene = gltf["scenes"][gltf.get("scene", 0)]
    for index in scene["nodes"]:
        walk(index, identity)
    names = [o[0] for o in out]
    if len(set(names)) != len(names):
        raise ValueError("object names repeat")
    return out


def write(dst, imgs, mats, mshs, objs):
    out = bytearray(b"NWS1" + struct.pack("<I", len(imgs)))
    for png in imgs:
        out += struct.pack("<I", len(png)) + png + b"\0" * (-len(png) % 4)
    out += struct.pack("<I", len(mats))
    for name, image in mats:
        out += name.encode().ljust(MATERIAL_NAME, b"\0") + struct.pack("<i", image)
    out += struct.pack("<I", len(mshs))
    for parts in mshs:
        out += struct.pack("<I", len(parts))
        for material, verts, idx in parts:
            out += struct.pack("<III", material, len(verts), len(idx) // 3)
            for p, n, uv, rgba in verts:
                out += struct.pack("<3f3f2f4B", *p, *n, *uv, *rgba)
            out += struct.pack(f"<{len(idx)}I", *idx)
    out += struct.pack("<I", len(objs))
    for name, mesh, m in objs:
        # column-major glTF = numtx rows
        out += name.encode().ljust(OBJECT_NAME, b"\0") + struct.pack("<I16f", mesh, *m)
    Path(dst).write_bytes(bytes(out))


def convert(src, dst):
    gltf, binary = read_glb(Path(src).read_bytes())
    write(dst, images(gltf, binary), materials(gltf), meshes(gltf, binary), objects(gltf))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    convert(sys.argv[1], sys.argv[2])
