"""Presents on the curb at the gate pillars, outside the HUB.TER walls."""
from mathutils import Vector

import hub
import walls
from parts import Mesh, footprint, key, present

STEP = "presents"
CURB = (8.35, 8.41)     # curb top height
FLAT = 0.004            # bottom ring height tolerance
WALL_MARGIN = 0.04
GAP = 0.04
SEARCH = 0.36
RED, GOLD, BLUE, WHITE = (0.80, 0.10, 0.10), (0.95, 0.80, 0.25), (0.15, 0.35, 0.85), (0.95, 0.95, 0.95)
GREEN, PURPLE, YELLOW = (0.15, 0.60, 0.20), (0.60, 0.20, 0.70), (0.95, 0.75, 0.20)
# (arm, side): (t, |s|, width, depth, height, turn, box, ribbon)
SETS = {
    ("earth", -1): [(4.95, 2.0, 0.40, 0.36, 0.34, 12, RED, GOLD), (4.48, 2.0, 0.30, 0.30, 0.42, -8, BLUE, WHITE)],
    ("earth", 1): [(4.90, 2.0, 0.38, 0.38, 0.30, -10, GREEN, RED), (4.48, 2.0, 0.28, 0.28, 0.24, 15, YELLOW, RED)],
    ("water", -1): [(4.90, 2.0, 0.36, 0.36, 0.40, 8, PURPLE, GOLD), (4.48, 2.0, 0.32, 0.28, 0.26, -14, RED, WHITE)],
    ("water", 1): [(4.90, 2.0, 0.40, 0.34, 0.30, -6, BLUE, WHITE), (4.48, 2.0, 0.28, 0.28, 0.38, 10, GREEN, RED)],
    ("fire", -1): [(4.98, 2.0, 0.40, 0.36, 0.34, -12, WHITE, RED), (4.48, 2.0, 0.30, 0.30, 0.26, 6, RED, GOLD)],
    ("fire", 1): [(4.98, 2.0, 0.36, 0.36, 0.42, 9, YELLOW, RED), (4.48, 2.0, 0.32, 0.30, 0.28, -12, PURPLE, GOLD)],
    ("air", -1): [(4.90, 2.0, 0.40, 0.36, 0.32, 10, GREEN, RED), (4.48, 2.0, 0.30, 0.30, 0.40, -10, RED, GOLD)],
    ("space", 1): [(4.98, 2.0, 0.38, 0.36, 0.36, -8, RED, WHITE), (4.48, 2.0, 0.30, 0.28, 0.26, 12, BLUE, GOLD)],
}
PLACED = []             # for the review close-ups


def walkable(q, segs):
    """Positive on the walkable side."""
    best, sign = 1e9, 0.0
    for a, b in segs:
        ab = b - a
        f = max(0.0, min(1.0, (q - a).dot(ab) / max(ab.length_squared, 1e-12)))
        c = a + ab * f
        d = (q - c).length
        if d < best:
            n = Vector((ab.y, -ab.x)).normalized()
            best, sign = d, (q - c).dot(n)
    return sign


def ground(p2, z_from):
    """(z, flat) below the point."""
    tree = hub.retail_bvh(solid=True)[0]
    hit = tree.ray_cast(Vector((p2.x, p2.y, z_from)), Vector((0.0, 0.0, -1.0)), z_from - 7.0)
    if hit[0] is None:
        return None, False
    return hit[0].z, abs(hit[1].z) > 0.98


def samples(ring2):
    out = []
    for i in range(len(ring2)):
        a, b = ring2[i], ring2[(i + 1) % len(ring2)]
        n = max(1, round((b - a).length / 0.04))
        out.extend(a.lerp(b, k / n) for k in range(n))
    return out


def inside(p, poly):
    c = False
    for i in range(len(poly)):
        a, b = poly[i], poly[(i + 1) % len(poly)]
        if (a.y > p.y) != (b.y > p.y) and p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x:
            c = not c
    return c


def poly_gap(a, b):
    if any(inside(p, b) for p in a) or any(inside(p, a) for p in b):
        return 0.0
    best = 1e9
    for P, Q in ((a, b), (b, a)):
        for p in P:
            for i in range(len(Q)):
                u, v = Q[i], Q[(i + 1) % len(Q)]
                uv = v - u
                f = max(0.0, min(1.0, (p - u).dot(uv) / max(uv.length_squared, 1e-12)))
                best = min(best, (u + uv * f - p).length)
    return best


def try_place(g, t, s, spec, segs, placed):
    _, _, w, d, h, turn, col, rib = spec
    ring_ts = footprint(t, s, w, d, turn)
    ring2 = [g.p(p.x, p.y, 0.0).to_2d() for p in ring_ts]
    zs = []
    for q in samples(ring2):
        z, flat = ground(q, CURB[1] + h + 0.20)
        if z is None or not flat or not CURB[0] <= z <= CURB[1]:
            return None
        zs.append(z)
    if max(zs) - min(zs) > FLAT:
        return None
    if any(walkable(q, segs) > -WALL_MARGIN for q in ring2):
        return None
    if any(poly_gap(ring2, other) < GAP for other in placed):
        return None
    ring3 = [Vector((q.x, q.y, ground(q, CURB[1] + 0.05)[0])) for q in ring2]
    names = ["box_" + key(col), "ribbon_" + key(rib)]
    tmp = Mesh(names)
    present(tmp, [tmp.vco(v) for v in ring3], h, *names)
    hit = hub.cuts_retail(hub.triangles(tmp.bm))
    tmp.bm.free()
    if hit:
        return None
    return ring2, ring3


def place(g, side, spec, segs, placed):
    """(t, s, rings, spec); shrinks when nothing fits."""
    for scale in (1.0, 0.85, 0.72):
        sp = spec[:2] + tuple(round(x * scale, 3) for x in spec[2:5]) + spec[5:]
        got = place_sized(g, side, sp, segs, placed)
        if got:
            return got + (sp,)
    return None


def place_sized(g, side, spec, segs, placed):
    t0, s0 = spec[0], side * spec[1]
    cands = []
    n = round(SEARCH / 0.02)
    for i in range(-n, n + 1):
        for j in range(-n, n + 1):
            dt, ds = i * 0.02, j * 0.02
            if dt * dt + ds * ds <= SEARCH * SEARCH:
                cands.append((dt * dt + ds * ds, t0 + dt, s0 + ds))
    cands.sort()
    for _, t, s in cands:
        got = try_place(g, t, s, spec, segs, placed)
        if got:
            return t, s, got
    return None


def run(ter):
    hub.clear_step(STEP)
    PLACED.clear()
    segs = walls.segments(ter)
    out = []
    for (arm, side), specs in SETS.items():
        g = hub.Frame(hub.ARMS[arm])
        placed = []
        for spec in specs:
            got = place(g, side, spec, segs, placed)
            if got is None:
                print("PRESENT none fits", arm, side, spec[:6])
                continue
            t, s, (ring2, ring3), spec = got
            placed.append(ring2)
            box, ribbon = "box_" + key(spec[6]), "ribbon_" + key(spec[7])
            b = Mesh([box, ribbon])
            present(b, [b.vco(v) for v in ring3], spec[4], box, ribbon)
            pivot = sum(ring3, Vector()) / len(ring3)
            pivot.z = min(v.z for v in ring3)
            name = f"present_{arm}_{'l' if side < 0 else 'r'}{len(placed)}"
            ob = hub.make_object(name, b.bm, [hub.plain_material("holiday_" + box),
                                              hub.plain_material("holiday_" + ribbon)], STEP, pivot)
            hub.shade(ob, {"holiday_" + box: spec[6], "holiday_" + ribbon: spec[7]})
            out.append(ob)
            PLACED.append((arm, side, g, Vector((t, s, ring3[0].z))))
            print("PRESENT", name, "at t %.2f s %.2f z %.3f" % (t, s, ring3[0].z), "size", spec[2:5])
    return out
