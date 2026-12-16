"""Tileable fir texture of the garlands, deterministic."""
import math
import random
import struct
import zlib

SIZE = 64
SEED = 1225
BACK = (58, 120, 47)
DARK, LIGHT = (68, 132, 55), (120, 184, 90)
STROKES = 300
LENGTH = (5, 10)


def pixels():
    rnd = random.Random(SEED)
    img = [[list(BACK) for _ in range(SIZE)] for _ in range(SIZE)]
    for _ in range(STROKES):
        x, y = rnd.uniform(0, SIZE), rnd.uniform(0, SIZE)
        a = rnd.choice((math.radians(45), math.radians(135))) + rnd.uniform(-0.35, 0.35)
        length = rnd.uniform(*LENGTH)
        f = rnd.random()
        col = [round(DARK[k] + (LIGHT[k] - DARK[k]) * f) for k in range(3)]
        steps = max(1, round(length * 2))
        for i in range(steps + 1):
            px = int(x + math.cos(a) * length * i / steps) % SIZE
            py = int(y + math.sin(a) * length * i / steps) % SIZE
            tip = 1.0 + 0.25 * (i / steps)
            img[py][px] = [min(255, round(c * tip)) for c in col]
    return img


def png():
    rows = b"".join(b"\0" + bytes(c for px in row for c in (*px, 255)) for row in pixels())

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def image(name, folder):
    """Written to folder first: Blender loads images from files."""
    import os

    import bpy
    img = bpy.data.images.get(name)
    if img:
        return img
    path = os.path.join(folder, name + ".png")
    with open(path, "wb") as fh:
        fh.write(png())
    img = bpy.data.images.load(path)
    img.name = name
    img.pack()
    return img
