"""python -m wrathsdk.assets.scene DISC/LEVELS/B/HUB/HUB.GSC warp_room.glb --screens=78-83
blender -b --factory-startup --python tools/blender/warp_room.py -- warp_room.glb warp_room.blend"""
import math
import sys

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector


def world_vert_sum():
    s = np.zeros(3)
    for ob in bpy.data.objects:
        if ob.type != "MESH":
            continue
        co = np.empty(len(ob.data.vertices) * 3)
        ob.data.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        m = np.array(ob.matrix_world)
        s += (co @ m[:3, :3].T + m[:3, 3]).sum(axis=0)
    return s


def main():
    glb, out = sys.argv[sys.argv.index("--") + 1:][:2]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=glb)
    before = world_vert_sum()
    root = bpy.data.objects["world"]
    S = Matrix.Diagonal((1.0, -1.0, 1.0, 1.0))
    for ob in list(root.children):
        mw = ob.matrix_world.copy()
        ob.parent = None
        ob.matrix_world = mw @ S
    for me in bpy.data.meshes:
        me.transform(S)
        bm = bmesh.new()
        bm.from_mesh(me)
        bmesh.ops.reverse_faces(bm, faces=bm.faces[:])
        bm.to_mesh(me)
        bm.free()
    bpy.data.objects.remove(root)
    after = world_vert_sum()
    neg = sum(1 for ob in bpy.data.objects if ob.matrix_world.determinant() < 0)
    print("CHECK vertex sum before", before.round(3), "after", after.round(3), "negative-det objects", neg)

    scene = bpy.context.scene
    coll = bpy.data.collections.new("Warp Room")
    scene.collection.children.link(coll)
    for ob in list(scene.collection.objects):
        coll.objects.link(ob)
        scene.collection.objects.unlink(ob)
    scene.world = bpy.data.worlds.new("World")
    scene.world.color = (0.02, 0.02, 0.03)
    scene.render.engine = "BLENDER_EEVEE"
    scene.view_settings.view_transform = "Standard"
    scene.render.resolution_x, scene.render.resolution_y = 1280, 720
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type != "VIEW_3D":
                continue
            sp = area.spaces.active
            sp.shading.type = "MATERIAL"
            sp.clip_start, sp.clip_end = 0.05, 2000.0
            r3d = sp.region_3d
            r3d.view_location = Vector((0.0, 0.0, 3.0))
            r3d.view_distance = 60.0
            r3d.view_rotation = Matrix.Rotation(math.radians(62), 4, "X").to_quaternion()
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=out, compress=True)
    print("SAVED", out, len(bpy.data.objects), "objects")


main()
