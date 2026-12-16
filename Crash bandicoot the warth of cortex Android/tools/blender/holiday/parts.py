"""Shared decoration parts."""
import math

import bmesh
from mathutils import Vector

UP = Vector((0.0, 0.0, 1.0))
BULBS = ((1.0, 0.15, 0.12), (0.20, 1.0, 0.25), (1.0, 0.85, 0.15), (0.25, 0.45, 1.0))
BULB_NAMES = ("red", "green", "yellow", "blue")
RED = (0.85, 0.10, 0.10)


def bulb(phase):
    return "bulb_" + BULB_NAMES[phase % len(BULB_NAMES)]


def key(c):
    return "%02x%02x%02x" % tuple(round(x * 255) for x in c)


class Mesh:
    def __init__(self, names):
        self.bm = bmesh.new()
        self.mi = {n: i for i, n in enumerate(names)}

    def vco(self, co):
        return self.bm.verts.new(co)

    def face(self, vs, mat, out):
        """out: normal direction, or a 1-tuple point to face away from."""
        f = self.bm.faces.new(vs)
        f.material_index = self.mi[mat]
        f.normal_update()
        d = f.calc_center_median() - out[0] if isinstance(out, tuple) else out
        if f.normal.dot(d) < 0:
            f.normal_flip()
        return f


def drop(b, top, r, length, mat, n, axis=None):
    """axis: pointing direction, default down."""
    if axis is None:
        ax, e1, e2 = -UP, Vector((1.0, 0.0, 0.0)), Vector((0.0, 1.0, 0.0))
    else:
        ax = axis.normalized()
        e1 = ax.orthogonal().normalized()
        e2 = ax.cross(e1)
    c = top.co
    r1 = [b.vco(c + (e1 * math.cos(2 * math.pi * i / n) + e2 * math.sin(2 * math.pi * i / n)) * (r * 0.55)
                + ax * (length * 0.22)) for i in range(n)]
    r2 = [b.vco(c + (e1 * math.cos(2 * math.pi * (i + 0.5) / n) + e2 * math.sin(2 * math.pi * (i + 0.5) / n)) * r
                + ax * (length * 0.58)) for i in range(n)]
    bot = b.vco(c + ax * length)
    mid = (c + bot.co) / 2
    for i in range(n):
        j = (i + 1) % n
        for tri in ((top, r1[j], r1[i]), (r1[i], r1[j], r2[i]), (r1[j], r2[j], r2[i]), (r2[i], r2[j], bot)):
            b.face(list(tri), mat, (mid,))


def footprint(t, s, w, d, turn, split=(0.42, 0.58)):
    """12 points: corners plus ribbon splits."""
    a = math.radians(turn)
    ct, st = math.cos(a), math.sin(a)
    pts = []
    corners = ((-1, -1), (1, -1), (1, 1), (-1, 1))
    for i in range(4):
        x0, y0 = corners[i]
        x1, y1 = corners[(i + 1) % 4]
        for f in (0.0, split[0], split[1]):
            x = (x0 + (x1 - x0) * f) * w / 2
            y = (y0 + (y1 - y0) * f) * d / 2
            pts.append(Vector((t + x * ct - y * st, s + x * st + y * ct)))
    return pts


def present(b, ring, h, box, ribbon):
    ztop = max(v.co.z for v in ring) + h
    centre = sum((v.co for v in ring), Vector()) / len(ring)
    centre.z = ztop - h / 2
    top = [b.vco(Vector((v.co.x, v.co.y, ztop))) for v in ring]
    n = len(ring)
    for i in range(n):
        j = (i + 1) % n
        b.face([ring[i], ring[j], top[j], top[i]], ribbon if i % 3 == 1 else box, (centre,))
    grid = [[None] * 4 for _ in range(4)]
    for i in range(4):
        grid[0][i] = top[i]
        grid[i][3] = top[3 + i]
        grid[3][3 - i] = top[6 + i]
        grid[3 - i][0] = top[(9 + i) % n]
    span = (grid[0][3].co - grid[0][0].co).length
    for r_ in (1, 2):
        for c_ in (1, 2):
            f = (grid[0][c_].co - grid[0][0].co).length / span
            grid[r_][c_] = b.vco(grid[r_][0].co.lerp(grid[r_][3].co, f))
    for r_ in range(3):
        for c_ in range(3):
            quad = [grid[r_][c_], grid[r_][c_ + 1], grid[r_ + 1][c_ + 1], grid[r_ + 1][c_]]
            if r_ == 1 and c_ == 1:
                knot(b, quad, ribbon)
            else:
                b.face(quad, ribbon if (r_ == 1 or c_ == 1) else box, UP)


def knot(b, quad, mat):
    raised = [b.vco(v.co + UP * 0.05) for v in quad]
    centre = sum((v.co for v in raised), Vector()) / 4 - UP * 0.025
    m0 = b.vco((raised[0].co + raised[1].co) / 2)
    m1 = b.vco((raised[3].co + raised[2].co) / 2)
    b.face([quad[0], quad[1], raised[1], m0, raised[0]], mat, (centre,))
    b.face([quad[1], quad[2], raised[2], raised[1]], mat, (centre,))
    b.face([quad[2], quad[3], raised[3], m1, raised[2]], mat, (centre,))
    b.face([quad[3], quad[0], raised[0], raised[3]], mat, (centre,))
    for in0, out0, out1, in1 in ((m0, raised[0], raised[3], m1), (m0, raised[1], raised[2], m1)):
        lean = (out0.co + out1.co) / 2 - (in0.co + in1.co) / 2
        r0 = b.vco(out0.co.lerp(in0.co, 0.5) + lean * 0.9 + UP * 0.07)
        r1 = b.vco(out1.co.lerp(in1.co, 0.5) + lean * 0.9 + UP * 0.07)
        inside = (in0.co + in1.co + out0.co + out1.co) / 4
        for vs in ((in0, out0, r0), (in1, r1, out1), (out0, out1, r1, r0), (in0, r0, r1, in1)):
            b.face(list(vs), mat, (inside,))


def tube(b, path, radius, sides, taper, mat, bulbs=None, phase0=0, roll=0.0, ref=UP, bulb_axis=None):
    """bulbs = (every n-th ring, radius, length); ref must cross the path."""
    n = len(path) - 1
    a, z = path[0], path[-1]
    rings = [None] * (n + 1)
    for i in range(1, n):
        p = path[i]
        tan = (path[i + 1] - path[i - 1]).normalized()
        side = tan.cross(ref).normalized()
        up = side.cross(tan).normalized()
        dist = min(sum((path[k + 1] - path[k]).length for k in range(i)),
                   sum((path[k + 1] - path[k]).length for k in range(i, n)))
        r = radius * min(1.0, dist / taper) ** 0.6
        rings[i] = [b.vco(p + (side * math.cos(2 * math.pi * k / sides + roll)
                                + up * math.sin(2 * math.pi * k / sides + roll)) * r) for k in range(sides)]
    ends = [b.vco(a), b.vco(z)]
    for i in range(1, n - 1):
        c = (path[i] + path[i + 1]) / 2
        for k in range(sides):
            j = (k + 1) % sides
            b.face([rings[i][k], rings[i][j], rings[i + 1][j], rings[i + 1][k]], mat, (c,))
    for end, ring, c in ((ends[0], rings[1], path[1]), (ends[1], rings[n - 1], path[n - 1])):
        for k in range(sides):
            b.face([ring[k], ring[(k + 1) % sides], end], mat, (c,))
    if bulbs:
        every, r, length = bulbs
        count = 0
        for i in range(2, n - 1, every):
            if bulb_axis is None:
                drop(b, min(rings[i], key=lambda v: v.co.z), r, length, bulb(phase0 + count), 5)
            else:
                drop(b, max(rings[i], key=lambda v: v.co.dot(bulb_axis)), r, length, bulb(phase0 + count), 5,
                     bulb_axis)
            count += 1
    return ends
