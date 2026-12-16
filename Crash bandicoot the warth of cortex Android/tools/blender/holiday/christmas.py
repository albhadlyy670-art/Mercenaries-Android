"""blender -b warp_room.blend --python tools/blender/holiday/christmas.py -- --disc DISC [--glb OUT]
    [--renders DIR] [--steps garlands,presents,tv] [--views arms,...] [--save OUT.blend]"""
import argparse
import os
import sys
import tempfile

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import christmas_garland_texture  # noqa: E402
import christmas_garlands  # noqa: E402
import christmas_presents  # noqa: E402
import christmas_tv  # noqa: E402
import export  # noqa: E402
import hub  # noqa: E402
import verify  # noqa: E402

STEPS = ("garlands", "presents", "tv")
TV = hub.Frame(0.0)
FIRE = hub.Frame(180.0)


def build(steps, disc):
    texture = christmas_garland_texture.image("holiday_garland", tempfile.gettempdir())
    ter = os.path.join(disc, "LEVELS", "B", "HUB", "HUB.TER")
    for step in steps:
        if step == "garlands":
            christmas_garlands.run(texture)
        elif step == "presents":
            christmas_presents.run(ter)
        elif step == "tv":
            christmas_tv.run(texture)


class Views:
    def __init__(self, out):
        self.out = out
        scene = bpy.context.scene
        for ob in bpy.data.objects:
            if ob.type == "MESH" and min((ob.matrix_world @ Vector(c)).z for c in ob.bound_box) > hub.SKY:
                ob.hide_render = True
        scene.render.engine = "BLENDER_EEVEE"
        scene.render.resolution_x, scene.render.resolution_y = 1600, 900
        self.cam = bpy.data.objects.new("view_cam", bpy.data.cameras.new("view_cam"))
        scene.collection.objects.link(self.cam)
        scene.camera = self.cam
        self.cam.data.clip_start, self.cam.data.clip_end = 0.02, 400.0

    def look(self, name, loc, target, lens):
        scene = bpy.context.scene
        self.cam.location = loc
        self.cam.rotation_euler = (target - loc).to_track_quat("-Z", "Y").to_euler()
        self.cam.data.lens = lens
        scene.render.filepath = os.path.join(self.out, name + ".png")
        bpy.ops.render.render(write_still=True)

    def arms(self):
        for arm, yaw in hub.ARMS.items():
            g = hub.Frame(yaw)
            self.look(f"arm_{arm}", g.p(-1.0, 0.0, 10.3), g.p(7.0, 0.0, 9.3), 18)

    def anchors(self):
        for arm, g, a in christmas_garlands.ANCHORS:
            t, s, z = g.local(a)
            self.look(f"anchor_{arm}_{'L' if s < 0 else 'R'}", g.p(t - 0.75, s * 0.35, z + 0.30), a, 30)

    def presents(self):
        done = set()
        for arm, side, g, c in christmas_presents.PLACED:
            if (arm, side) in done:
                continue
            done.add((arm, side))
            name = f"presents_{arm}_{'L' if side < 0 else 'R'}"
            self.look(name, g.p(c.x - 1.6, c.y * 0.25, c.z + 1.0), g.p(c.x, c.y, c.z + 0.15), 28)
            self.look(name + "_low", g.p(c.x - 0.9, c.y * 0.55, c.z + 0.12), g.p(c.x, c.y, c.z + 0.05), 30)

    def tv(self):
        self.look("tv_front", TV.p(0.3, 0.0, 10.0), TV.p(5.3, 0.0, 10.0), 22)
        self.look("tv_game", TV.p(-1.0, 0.0, 10.3), TV.p(5.3, 0.0, 9.9), 18)
        self.look("tv_side", TV.p(4.2, -3.4, 11.4), TV.p(5.35, 0.0, 11.0), 26)
        for n, s in (("L", -1), ("R", 1)):
            self.look(f"tv_angle_{n}", TV.p(1.2, s * 3.0, 9.9), TV.p(5.2, s * 0.4, 10.1), 24)

    def tv_close(self):
        for i, p in enumerate(christmas_tv.PINS):
            self.look(f"tv_pin{i}", p + TV.u * -0.9 + Vector((0, 0, -0.25)) + TV.v * 0.15, p, 35)
            self.look(f"tv_pin{i}_side", p + TV.u * -0.35 + TV.v * 0.6 + Vector((0, 0, 0.05)), p, 35)

    def overview(self):
        self.look("overview", FIRE.p(-6.0, 0.0, 17.0), FIRE.p(6.0, 0.0, 8.5), 18)


VIEWS = ("arms", "anchors", "presents", "tv", "tv_close", "overview")


def main():
    ap = argparse.ArgumentParser(prog="christmas.py")
    ap.add_argument("--disc", required=True)
    ap.add_argument("--glb")
    ap.add_argument("--renders")
    ap.add_argument("--steps", default=",".join(STEPS))
    ap.add_argument("--views", default=",".join(VIEWS))
    ap.add_argument("--save")
    args = ap.parse_args(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    steps = [s for s in args.steps.split(",") if s]
    unknown = [s for s in steps if s not in STEPS] + \
        [v for v in args.views.split(",") if v and v not in VIEWS]
    if unknown:
        print("CHRISTMAS unknown steps or views:", ", ".join(unknown))
        return
    build(steps, args.disc)
    ok = verify.run()
    if args.save:
        bpy.ops.wm.save_as_mainfile(filepath=args.save, copy=True)
    if args.glb:
        if ok:
            export.run(args.glb)
        else:
            print("CHRISTMAS not exported: the checks failed")
    if args.renders:
        os.makedirs(args.renders, exist_ok=True)
        views = Views(args.renders)
        for v in args.views.split(","):
            if v:
                getattr(views, v)()


main()
