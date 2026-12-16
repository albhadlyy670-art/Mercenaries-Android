"""Fir garlands with bulbs across each arm, ends on retail pillar vertices."""
from mathutils import Vector

import hub
from parts import BULB_NAMES, BULBS, Mesh, tube

STEP = "garlands"
GATE = (6.33, 1.50)     # pillar centre (t, |s|)
SEARCH = 1.1
RADIUS = 0.075
SIDES = 6
SEG = 0.14
SAG = 0.55
TAPER = 0.22
BULB = (3, 0.045, 0.12)  # every n-th ring, radius, length
GARLAND = (1.0, 1.0, 1.0)
ANCHORS = []            # for the review close-ups
NAMES = ["garland"] + [f"bulb_{n}" for n in BULB_NAMES]


def candidates(g, side):
    """Inner top corner first."""
    kd, pts = hub.hub_index()
    centre = g.p(GATE[0], side * GATE[1], 0.0)
    cand = []
    for co, i, d in kd.find_range(Vector((centre.x, centre.y, 11.0)), 3.0):
        q = Vector(co)
        if (q.to_2d() - centre.to_2d()).length <= SEARCH and q.z >= 9.5:
            cand.append((q, pts[i][1]))
    if not cand:
        raise ValueError(f"no pillar near {g.yaw} {side}")
    top = max(q.z for q, _ in cand)
    seen, uniq = set(), []
    for q, o in cand:
        k = (round(q.x, 3), round(q.y, 3), round(q.z, 3))
        if q.z > top - 0.8 and k not in seen:
            seen.add(k)
            uniq.append((q, o))
    uniq.sort(key=lambda c: -(c[0].z - 0.8 * abs(g.local(c[0])[1])))
    return uniq[:45]


def curve(a, b):
    n = max(6, round((b - a).length / SEG))
    pts = []
    for i in range(n + 1):
        f = i / n
        p = a.lerp(b, f)
        p.z -= SAG * 4 * f * (1 - f)
        pts.append(p)
    return pts


def garland(bld, a, b, phase0):
    return tube(bld, curve(a, b), RADIUS, SIDES, TAPER, "garland", BULB, phase0)


def blocked(a, b, phase0=0):
    tmp = Mesh(NAMES)
    garland(tmp, a, b, phase0)
    hit = hub.cuts_retail(hub.triangles(tmp.bm))
    tmp.bm.free()
    return bool(hit)


def anchors(g, phase0):
    left, right = candidates(g, -1), candidates(g, 1)
    pairs = []
    for qa, oa in left:
        for qb, ob in right:
            la, lb = g.local(qa), g.local(qb)
            score = (qa.z + qb.z) / 2 - 0.5 * abs(qa.z - qb.z) - 0.4 * (abs(la[1]) + abs(lb[1])) \
                - 0.5 * abs(la[0] - lb[0])
            pairs.append((score, qa, oa, qb, ob))
    pairs.sort(key=lambda p: -p[0])
    for n, (score, qa, oa, qb, ob) in enumerate(pairs[:400]):
        if not blocked(qa, qb, phase0):
            return qa, oa, qb, ob, n
    raise ValueError(f"no free garland at {g.yaw}")


def run(texture):
    hub.clear_step(STEP)
    ANCHORS.clear()
    mats = [hub.texture_material("holiday_garland", texture)] + \
        [hub.plain_material(f"holiday_bulb_{n}") for n in BULB_NAMES]
    colours = {"holiday_garland": GARLAND}
    colours.update({f"holiday_bulb_{n}": c for n, c in zip(BULB_NAMES, BULBS)})
    out = []
    for k, (arm, yaw) in enumerate(hub.ARMS.items()):
        g = hub.Frame(yaw)
        a, oa, b, ob_, tried = anchors(g, k)
        bld = Mesh(NAMES)
        garland(bld, a, b, k)
        ob = hub.make_object(f"garland_{arm}", bld.bm, mats, STEP, (a + b) / 2)
        hub.shade(ob, colours, uv_scale={"holiday_garland": 2.5})
        out.append(ob)
        ANCHORS.extend(((arm, g, a), (arm, g, b)))
        print("GARLAND", arm, f"pair#{tried}", oa, tuple(round(x, 3) for x in g.local(a)), ob_,
              tuple(round(x, 3) for x in g.local(b)))
    return out
