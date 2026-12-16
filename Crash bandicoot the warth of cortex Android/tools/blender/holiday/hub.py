"""Retail hub helpers. Game (x, y, z) = Blender (x, z, y); arm frame: t outward, s to the right."""
import math

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector, kdtree
from mathutils.bvhtree import BVHTree
from mathutils.geometry import intersect_ray_tri, intersect_tri_tri_2d

TAG = "holiday_step"
COLL = "Holiday"
ARMS = {"earth": 60.0, "water": 120.0, "fire": 180.0, "air": -120.0, "space": -60.0}
SKY = 25.0              # above: sky
SKY_OBJECTS = ("obj004", "obj014", "sky_")   # sky parts below SKY
TOUCH = 0.002
CUTOUT = 0.3            # transparent share of a card texture


class Frame:
    def __init__(self, yaw):
        a = math.radians(yaw)
        self.yaw = yaw
        self.u = Vector((math.sin(a), math.cos(a), 0.0))
        self.v = Vector((math.cos(a), -math.sin(a), 0.0))

    def p(self, t, s, z):
        return self.u * t + self.v * s + Vector((0.0, 0.0, z))

    def local(self, q):
        return (q.dot(self.u), q.dot(self.v), q.z)


def hub_objects():
    return [o for o in bpy.data.objects if o.type == "MESH" and TAG not in o and not o.name.startswith("view_cam")]


_cutout = None


def cutout_objects():
    """Cut-out cards (vines, glows): nothing may rest on them."""
    global _cutout
    if _cutout is None:
        cards = set()
        for img in bpy.data.images:
            if img.size[0] and img.channels == 4:
                px = np.array(img.pixels[:], dtype=np.float32).reshape(-1, 4)
                if (px[:, 3] < 0.5).mean() > CUTOUT:
                    cards.add(img.name)
        _cutout = set()
        for ob in hub_objects():
            for m in ob.data.materials:
                if m and m.use_nodes and any(n.type == "TEX_IMAGE" and n.image and n.image.name in cards
                                             for n in m.node_tree.nodes):
                    _cutout.add(ob.name)
    return _cutout


def solid_objects():
    cards = cutout_objects()
    return [o for o in hub_objects() if o.name not in cards]


_kd = None
_verts = None


def hub_index():
    global _kd, _verts
    if _kd is None:
        pts = []
        for ob in solid_objects():
            mw = ob.matrix_world
            for v in ob.data.vertices:
                w = mw @ v.co
                if w.z < SKY:
                    pts.append((w, ob.name))
        _kd = kdtree.KDTree(len(pts))
        for i, (w, _) in enumerate(pts):
            _kd.insert(w, i)
        _kd.balance()
        _verts = pts
    return _kd, _verts


def snap(q, tol):
    """Raises when no retail vertex lies within tol."""
    kd, _ = hub_index()
    co, _, d = kd.find(q)
    if co is None or d > tol:
        raise ValueError(f"no retail vertex within {tol} of {tuple(round(c, 3) for c in q)}")
    return Vector(co)


def collection():
    c = bpy.data.collections.get(COLL)
    if c is None:
        c = bpy.data.collections.new(COLL)
        bpy.context.scene.collection.children.link(c)
    return c


def clear_step(step):
    for ob in [o for o in bpy.data.objects if o.get(TAG) == step]:
        me = ob.data
        bpy.data.objects.remove(ob)
        if me and me.users == 0:
            bpy.data.meshes.remove(me)


def texture_material(name, image):
    m = bpy.data.materials.get(name)
    if m:
        return m
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    em = nt.nodes.new("ShaderNodeEmission")
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = image
    tex.interpolation = "Closest"
    at = nt.nodes.new("ShaderNodeAttribute")
    at.attribute_name = "Color"
    mix = nt.nodes.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    mix.blend_type = "MULTIPLY"
    mix.inputs["Factor"].default_value = 1.0
    nt.links.new(tex.outputs["Color"], mix.inputs[6])
    nt.links.new(at.outputs["Color"], mix.inputs[7])
    nt.links.new(mix.outputs[2], em.inputs["Color"])
    nt.links.new(em.outputs[0], out.inputs["Surface"])
    return m


def plain_material(name):
    m = bpy.data.materials.get(name)
    if m:
        return m
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    em = nt.nodes.new("ShaderNodeEmission")
    at = nt.nodes.new("ShaderNodeAttribute")
    at.attribute_name = "Color"
    nt.links.new(at.outputs["Color"], em.inputs["Color"])
    nt.links.new(em.outputs[0], out.inputs["Surface"])
    return m


def linear(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def make_object(name, bm, mats, step, pivot):
    bm.transform(Matrix.Translation(-pivot))
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for m in mats:
        me.materials.append(m)
    ob = bpy.data.objects.new(name, me)
    ob.location = pivot
    ob[TAG] = step
    collection().objects.link(ob)
    for p in me.polygons:
        p.use_smooth = False
    return ob


LIGHT = Vector((0.35, -0.45, 0.82)).normalized()


def shade(ob, colours, uv_scale=None, ambient=0.62, diffuse=0.45):
    """Light baked as ambient + diffuse * max(0, n.L); colours in sRGB."""
    me = ob.data
    attr = me.color_attributes.get("Color") or me.color_attributes.new("Color", "BYTE_COLOR", "CORNER")
    uv = me.uv_layers.get("UVMap") or me.uv_layers.new(name="UVMap")
    names = [m.name for m in me.materials]
    for poly in me.polygons:
        n = poly.normal
        lit = ambient + diffuse * max(0.0, n.dot(LIGHT))
        kind = names[poly.material_index]
        base = colours[kind]
        for li in poly.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co + ob.location
            attr.data[li].color = (*(min(1.0, linear(min(1.0, x * lit))) for x in base), 1.0)
            k = (uv_scale or {}).get(kind)
            if k:
                ax = max(range(3), key=lambda i: abs(n[i]))
                a, b = [co[i] for i in range(3) if i != ax]
                uv.data[li].uv = (a * k, b * k)
    me.color_attributes.active_color = attr


_retail = {}
_edges = None


def retail_bvh(solid=False):
    """solid: without cut-out cards."""
    if solid not in _retail:
        bm = bmesh.new()
        owner = []
        for ob in (solid_objects() if solid else hub_objects()):
            lo = min((ob.matrix_world @ Vector(c)).z for c in ob.bound_box)
            if lo > SKY or ob.name.startswith(SKY_OBJECTS):
                continue
            tmp = bmesh.new()
            tmp.from_mesh(ob.data)
            tmp.transform(ob.matrix_world)
            bmesh.ops.triangulate(tmp, faces=tmp.faces)
            me = bpy.data.meshes.new("_tmp")
            tmp.to_mesh(me)
            tmp.free()
            n0 = len(bm.faces)
            bm.from_mesh(me)
            bpy.data.meshes.remove(me)
            owner.extend([ob.name] * (len(bm.faces) - n0))
        bm.faces.ensure_lookup_table()
        tris = [[v.co.copy() for v in f.verts] for f in bm.faces]
        _retail[solid] = (BVHTree.FromBMesh(bm), tris, owner)
        bm.free()
    return _retail[solid]


def _key(co):
    return (round(co.x, 3), round(co.y, 3), round(co.z, 3))


def retail_edge(p, q):
    """To the millimetre."""
    global _edges
    if _edges is None:
        _edges = set()
        for ob in hub_objects():
            mw = ob.matrix_world
            ws = [mw @ v.co for v in ob.data.vertices]
            for e in ob.data.edges:
                a, b = _key(ws[e.vertices[0]]), _key(ws[e.vertices[1]])
                _edges.add((a, b))
                _edges.add((b, a))
    return (_key(p), _key(q)) in _edges


def _seg_tri(p, q, tri):
    d = q - p
    n = d.length
    if n < 1e-9:
        return None
    x = intersect_ray_tri(tri[0], tri[1], tri[2], d / n, p, True)
    if x is None or (x - p).length > n + 1e-7:
        return None
    return x


def _near_border(x, tri, tol):
    for i in range(3):
        a, b = tri[i], tri[(i + 1) % 3]
        ab = b - a
        f = max(0.0, min(1.0, (x - a).dot(ab) / max(ab.length_squared, 1e-18)))
        if (a + ab * f - x).length <= tol:
            return True
    return False


def tri_cut(A, B, tol=TOUCH):
    """Touching in a point or along an edge is not cutting."""
    n = (A[1] - A[0]).cross(A[2] - A[0])
    if n.length < 1e-12 or (B[1] - B[0]).cross(B[2] - B[0]).length < 1e-12:
        return False
    n.normalize()
    if all(abs((v - A[0]).dot(n)) <= tol for v in B):
        c = (A[0] + A[1] + A[2]) / 3
        shrunk = [v + (c - v).normalized() * min(tol * 2, (c - v).length * 0.5) for v in A]
        e1 = (A[1] - A[0]).normalized()
        e2 = n.cross(e1)

        def flat(v):
            return Vector(((v - A[0]).dot(e1), (v - A[0]).dot(e2)))
        return intersect_tri_tri_2d(*[flat(v) for v in shrunk], *[flat(v) for v in B])
    pts = []
    for T, U in ((A, B), (B, A)):
        for i in range(3):
            x = _seg_tri(T[i], T[(i + 1) % 3], U)
            if x is not None:
                pts.append(x)
    if len(pts) < 2:
        return False
    p, q = max(((u, w) for u in pts for w in pts), key=lambda uw: (uw[0] - uw[1]).length)
    if (p - q).length <= tol:
        return False
    return any(not _near_border(m, A, tol) and not _near_border(m, B, tol)
               for m in (p.lerp(q, f) for f in (0.2, 0.5, 0.8)))


def triangles(bm):
    tmp = bm.copy()
    bmesh.ops.triangulate(tmp, faces=tmp.faces)
    out = [[v.co.copy() for v in f.verts] for f in tmp.faces]
    tmp.free()
    return out


def cuts_retail(tris_ours):
    """{retail owner: [our triangle indices]}"""
    tree, rtris, owner = retail_bvh()
    verts, polys = [], []
    for t in tris_ours:
        polys.append((len(verts), len(verts) + 1, len(verts) + 2))
        verts.extend(t)
    mine = BVHTree.FromPolygons(verts, polys, all_triangles=True)
    out = {}
    for a, r in mine.overlap(tree):
        if tri_cut(tris_ours[a], rtris[r]):
            out.setdefault(owner[r], []).append(a)
    return out
