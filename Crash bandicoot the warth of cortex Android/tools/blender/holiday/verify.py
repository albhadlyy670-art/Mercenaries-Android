"""Decorations vs the retail hub: open edges on solid geometry, no cuts, near misses."""
import bmesh
import bpy
from mathutils.bvhtree import BVHTree

import hub

TOUCH = 0.002
NEAR = 0.02


def ours(ob):
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bm.transform(ob.matrix_world)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bm.faces.ensure_lookup_table()
    bm.verts.ensure_lookup_table()
    return bm


def run():
    bpy.context.view_layer.update()
    tree, rtris, owner = hub.retail_bvh()
    rest = hub.retail_bvh(solid=True)[0]    # no cut-out cards
    ok = True
    for ob in [o for o in bpy.data.objects if hub.TAG in o]:
        bm = ours(ob)
        open_edges = [e for e in bm.edges if len(e.link_faces) == 1]
        multi = [e for e in bm.edges if len(e.link_faces) > 2]
        loose = [v for v in bm.verts if not v.link_faces]
        junction = set()
        far = []
        for e in open_edges:
            for v in e.verts:
                hit = rest.find_nearest(v.co)
                d = (hit[0] - v.co).length if hit[0] else 99.0
                if d <= TOUCH:
                    junction.add(v.index)
                else:
                    far.append((round(d, 4), tuple(round(c, 3) for c in v.co)))
        tris = [[v.co.copy() for v in f.verts] for f in bm.faces]
        cuts = {}
        for a, r in BVHTree.FromBMesh(bm).overlap(tree):
            if hub.tri_cut(tris[a], rtris[r]):
                cuts.setdefault(owner[r], []).append(a)
        mine = BVHTree.FromBMesh(bm)
        selfcut = 0
        for a, c in mine.overlap(mine):
            if a < c and hub.tri_cut(tris[a], tris[c]):
                selfcut += 1
        # nothing floats
        on_retail = set()
        for v in bm.verts:
            hit = rest.find_nearest(v.co, TOUCH)
            if hit[0] is not None:
                on_retail.add(v.index)
        seen, parts, floating = set(), 0, []
        for v0 in bm.verts:
            if v0.index in seen:
                continue
            parts += 1
            stack, comp = [v0], []
            seen.add(v0.index)
            while stack:
                v = stack.pop()
                comp.append(v)
                for e in v.link_edges:
                    w = e.other_vert(v)
                    if w.index not in seen:
                        seen.add(w.index)
                        stack.append(w)
            if not any(v.index in on_retail for v in comp):
                floating.append(tuple(round(c, 2) for c in comp[0].co))
        near = []
        for v in bm.verts:
            if v.index in junction:
                continue
            hit = tree.find_nearest(v.co, NEAR)
            if hit[0] is not None:
                d = (hit[0] - v.co).length
                if d > TOUCH:
                    near.append((round(d, 4), owner[hit[2]], tuple(round(c, 3) for c in v.co)))
        near.sort()
        print(f"VERIFY {ob.name}: faces {len(bm.faces)} open edges {len(open_edges)} (junction verts {len(junction)}, "
              f"off retail {len(far)}) non-manifold {len(multi)} loose {len(loose)} self-cuts {selfcut} "
              f"parts {parts} floating {len(floating)} verts on retail {len(on_retail)}")
        for co in floating[:12]:
            print(f"VERIFY   floating part at {co}")
        for d, co in sorted(far)[:12]:
            print(f"VERIFY   open edge off retail by {d} at {co}")
        for name, faces in sorted(cuts.items()):
            print(f"VERIFY   cuts {name}: {len(faces)} triangles")
        for d, name, co in near[:12]:
            print(f"VERIFY   near {name}: {d} at {co}")
        ok &= not far and not cuts and not multi and not loose and not selfcut and not floating
        bm.free()
    print("VERIFY RESULT", "OK" if ok else "PROBLEMS")
    return ok
