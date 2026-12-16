"""TV swags over the frame top and down its sides, bows at the pins."""
import math

import bmesh
from mathutils import Vector

import hub
from parts import BULB_NAMES, BULBS, RED, UP, Mesh, tube

STEP = "tv"
TV = hub.Frame(0.0)
EDGE = ((5.194, -1.730, 11.432), (5.194, 1.733, 11.432))   # retail vertices
FOOT = ((5.197, -1.733, 8.705), (5.197, 1.733, 8.705))     # lower outer corners
LOW = 9.45              # lower bow height
SWAGS = 3
SAG = 0.15
RADIUS = 0.06
CLEAR = 0.02            # swag to frame gap
KNOT = 0.05             # half knot size
SIDES = 6
SEG = 0.10
TAPER = 0.16
BULB = (3, 0.04, 0.10)
SIDE_BULB = Vector((0.0, 0.0, -0.5)) - TV.u * 0.866    # forward and down
GARLAND = (1.0, 1.0, 1.0)
NAMES = ["garland", "bow"] + [f"bulb_{n}" for n in BULB_NAMES]
PINS = []


def swag_path(a, b, sag=SAG):
    fwd = -TV.u
    span = (b - a).length
    n = max(6, round(span / SEG))
    pts = []
    for i in range(n + 1):
        f = i / n
        d = min(f, 1 - f) * span
        p = a.lerp(b, f) - UP * (sag * 4 * f * (1 - f))
        p += fwd * ((RADIUS + CLEAR - KNOT) * min(1.0, d / TAPER) ** 0.6)
        pts.append(p)
    return pts


def bow(b, pin, tails=True):
    """Knot corners by name: back, front, l, r, up, down."""
    f, s = -TV.u, TV.v
    k = KNOT
    c = pin.co + f * k
    knot = {"back": pin, "front": b.vco(c + f * k), "l": b.vco(c - s * k), "r": b.vco(c + s * k),
            "up": b.vco(c + UP * k), "down": b.vco(c - UP * k)}
    for a_ in ("back", "front"):
        for p_, q_ in (("l", "up"), ("up", "r"), ("r", "down"), ("down", "l")):
            b.face([knot[a_], knot[p_], knot[q_]], "bow", (c,))
    apex = knot["up"]
    for sign in (-1, 1):
        out = apex.co + s * (sign * 0.15) + UP * 0.03
        ends = []
        for dz in (0.06, -0.035):
            ends.append([b.vco(out + UP * dz - f * 0.012), b.vco(out + UP * dz + f * 0.03)])
        (top_b, top_f), (bot_b, bot_f) = ends
        mid = (apex.co + out) / 2
        b.face([apex, top_f, bot_f], "bow", (mid,))
        b.face([apex, bot_b, top_b], "bow", (mid,))
        b.face([top_b, top_f, apex], "bow", (mid,))
        b.face([bot_f, bot_b, apex], "bow", (mid,))
        b.face([top_b, bot_b, bot_f, top_f], "bow", (mid,))
        if not tails:
            continue
        root = knot["down"]
        tip = root.co + s * (sign * 0.06) - UP * 0.15
        t1 = b.vco(tip + s * (sign * 0.025) - f * 0.01)
        t2 = b.vco(tip - s * (sign * 0.025) - f * 0.01)
        t3 = b.vco(tip + f * 0.02)
        tc = (root.co + tip) / 2
        for tri in ((root, t1, t2), (root, t2, t3), (root, t3, t1), (t1, t3, t2)):
            b.face(list(tri), "bow", (tc,))
    return knot


def garland(b, a, z, phase, sag=SAG, **kw):
    ends = tube(b, swag_path(a.co.copy(), z.co.copy(), sag), RADIUS, SIDES, TAPER, "garland", BULB, phase,
                roll=math.pi / 6, **kw)
    ends[0].co = a.co
    ends[1].co = z.co


def build(b):
    a = hub.snap(TV.p(*EDGE[0]), 0.006)
    z = hub.snap(TV.p(*EDGE[1]), 0.006)
    pins = [a.lerp(z, i / SWAGS) for i in range(SWAGS + 1)]
    pins[0], pins[-1] = a, z
    PINS[:] = pins
    knots = [bow(b, b.vco(p), tails=0 < i < SWAGS) for i, p in enumerate(pins)]
    for i in range(SWAGS):
        garland(b, knots[i]["r"], knots[i + 1]["l"], i)
    for n, (top, corner, foot) in enumerate(((knots[0], a, FOOT[0]), (knots[-1], z, FOOT[1]))):
        foot = hub.snap(TV.p(*foot), 0.01)
        if not hub.retail_edge(corner, foot):
            raise ValueError(f"no retail side edge from {tuple(corner)} to {tuple(foot)}")
        pin = corner.lerp(foot, (corner.z - LOW) / (corner.z - foot.z))
        PINS.append(pin)
        low = bow(b, b.vco(pin))
        garland(b, top["down"], low["up"], SWAGS + n, sag=0.0, ref=-TV.u, bulb_axis=SIDE_BULB)
    return (a + z) / 2


def run(texture):
    hub.clear_step(STEP)
    mats = [hub.texture_material("holiday_garland", texture), hub.plain_material("holiday_bow")] + \
        [hub.plain_material(f"holiday_bulb_{n}") for n in BULB_NAMES]
    b = Mesh(NAMES)
    pivot = build(b)
    bmesh.ops.remove_doubles(b.bm, verts=b.bm.verts, dist=1e-5)
    ob = hub.make_object("tv_garland", b.bm, mats, STEP, pivot)
    colours = {"holiday_garland": GARLAND, "holiday_bow": RED}
    colours.update({f"holiday_bulb_{n}": c for n, c in zip(BULB_NAMES, BULBS)})
    hub.shade(ob, colours, uv_scale={"holiday_garland": 2.5})
    return [ob]
