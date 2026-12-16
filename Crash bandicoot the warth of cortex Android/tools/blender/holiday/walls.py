"""Wall splines (type 2) of a .TER file, as ReadTerrain reads them."""
import struct

from mathutils import Vector

WALL = 2
MAGIC = 0x12345678
ENTRY = 0x34


def wall_splines(path):
    data = open(path, "rb").read()
    table = 2 * struct.unpack_from("<i", data, 0)[0]
    pos = 4
    walls = []
    for i in range(struct.unpack_from("<i", data, table)[0]):
        e = table + 4 + i * ENTRY
        offset = struct.unpack_from("<i", data, e)[0]
        kind = struct.unpack_from("<h", data, e + 16)[0]
        if kind == WALL and struct.unpack_from("<I", data, pos)[0] == MAGIC:
            n = struct.unpack_from("<H", data, pos + 4)[0]
            walls.append([tuple(round(v, 4) for v in struct.unpack_from("<3f", data, pos + 8 + k * 12))
                          for k in range(n)])
        pos += 2 * offset
    return walls


def segments(path):
    """Blender (x, y) = game (x, z)."""
    out = []
    for pts in wall_splines(path):
        for a, b in zip(pts, pts[1:]):
            out.append((Vector((a[0], a[2])), Vector((b[0], b[2]))))
    return out
