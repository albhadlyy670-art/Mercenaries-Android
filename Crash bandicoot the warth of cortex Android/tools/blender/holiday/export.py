"""Decorations -> glb in game axes (mirrored in y: +Y-up export writes x, z, -y)."""
import math

import bmesh
import bpy
from mathutils import Matrix

import hub

S = Matrix.Scale(-1.0, 4, (0.0, 1.0, 0.0))


def export_name(name):
    base = name[len("holiday_"):] if name.startswith("holiday_") else name
    return base if base == "garland" or base.startswith("bulb_") else "plain"


def garland_image():
    m = bpy.data.materials.get("holiday_garland")
    for n in (m.node_tree.nodes if m else []):
        if n.type == "TEX_IMAGE" and n.image:
            return n.image
    return None


def export_material(name, image):
    m = bpy.data.materials.new(name)
    if m.name != name:
        raise ValueError(f"the scene already has a material {name}")
    m.use_nodes = True
    if name == "garland":
        nt = m.node_tree
        bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = image
        tex.interpolation = "Closest"
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    return m


def export_mesh(src, mats):
    """Garland UVs moved near 0 per face: the game stores 4.12 fixed point."""
    names = [export_name(m.name) for m in src.materials]
    used = sorted(set(names))
    bm = bmesh.new()
    bm.from_mesh(src)
    bm.transform(S)
    bmesh.ops.reverse_faces(bm, faces=bm.faces)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    uv = bm.loops.layers.uv.get("UVMap") or bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        kind = names[f.material_index]
        f.material_index = used.index(kind)
        if kind != "garland":
            for l in f.loops:
                l[uv].uv = (0.0, 0.0)
            continue
        du = math.floor(min(l[uv].uv.x for l in f.loops))
        dv = math.floor(min(l[uv].uv.y for l in f.loops))
        for l in f.loops:
            l[uv].uv = (l[uv].uv.x - du, l[uv].uv.y - dv)
    me = bpy.data.meshes.new(src.name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = False
    for kind in used:
        me.materials.append(mats[kind])
    me.color_attributes.active_color = me.color_attributes["Color"]
    me.color_attributes.render_color_index = me.color_attributes.active_color_index
    return me


def run(path):
    bpy.context.view_layer.update()
    objs = sorted((o for o in bpy.data.objects if hub.TAG in o), key=lambda o: o.name)
    image = garland_image()
    kinds = sorted({export_name(m.name) for o in objs for m in o.data.materials})
    mats = {k: export_material(k, image) for k in kinds}
    meshes, copies, names = {}, [], {}
    for ob in objs:
        names[ob] = ob.name
        ob.name = ob.name + ".design"
    for ob in objs:
        if ob.data not in meshes:
            meshes[ob.data] = export_mesh(ob.data, mats)
        cp = bpy.data.objects.new(names[ob], meshes[ob.data])
        cp.matrix_world = S @ ob.matrix_world @ S
        bpy.context.scene.collection.objects.link(cp)
        copies.append(cp)
    bpy.ops.object.select_all(action="DESELECT")
    for cp in copies:
        cp.select_set(True)
    bpy.context.view_layer.objects.active = copies[0]
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_yup=True,
                              export_vertex_color="NAME", export_vertex_color_name="Color",
                              export_all_vertex_colors=False, export_normals=True,
                              export_texcoords=True, export_materials="EXPORT", export_apply=False)
    counts = {}
    for me in meshes.values():
        for p in me.polygons:
            k = me.materials[p.material_index].name
            counts[k] = counts.get(k, 0) + 1
    print("EXPORT", path, len(copies), "objects", len(meshes), "meshes", dict(sorted(counts.items())))
    for cp in copies:
        bpy.data.objects.remove(cp)
    for me in meshes.values():
        bpy.data.meshes.remove(me)
    for m in mats.values():
        bpy.data.materials.remove(m)
    for ob, name in names.items():
        ob.name = name
