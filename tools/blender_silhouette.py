#!/usr/bin/env python3
"""Pose the rigged humanoid and photograph his outline, as a billboard master.

    blender --background assets/models/host.blend --factory-startup \
        --python tools/blender_silhouette.py -- --pose phone \
        --master assets/models/masters/banker.png \
        --out assets/models/banker.png

or, which is the same thing:

    make silhouette

The banker is a silhouette on a quad, and a silhouette is an outline: where a
person's shoulder actually sits, how thick a leg is against a chest, how far an
elbow travels when a hand comes up to an ear. Drawing those by hand at 64x64 is
inventing anatomy with polygons, and it went wrong four ways in one afternoon --
a head as wide as its own shoulders, a head on a stalk, an upper arm and forearm
laid nearly parallel, and an arm leaving the body at the waist. The rig knows
all of it already.

Two files come out, and the difference between them is the whole point:

* **The master**, 512x931, at the quad's own shape. This is the one to draw on:
  a suit, a handset, a face -- whatever the outline needs. It is tall because
  the picture the television shows is tall, so a circle painted on it is a
  circle on screen.
* **The texture**, 64x64 and one-bit alpha, squashed out of the master by
  `billboard_texture.flatten()`. That squash is the quad's, applied once, in one
  place. Re-run `make billboard` after editing the master; Blender is not needed
  for that half.

One thing here is a lighting decision rather than an anatomical one: **which
side the raised arm ends up on**. The cutaway crosses the banker's office with
the window behind him and a dark wall to one side, and a silhouette says nothing
against a dark wall -- the triangle of daylight inside his elbow is the shape
the shot is built on, and it has to fall on the glass. The rig's right arm
already lands on that side; `--mirror` is there for when it does not.

Masters live in `assets/models/masters/` and not beside the textures, because
the Makefile packs every PNG in `assets/models/` into the ROM.
"""

import argparse
import math
import os
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import billboard_texture
from blender_prepare_humanoid import world_rotation, find_bone

X_AXIS = (1.0, 0.0, 0.0)
Y_AXIS = (0.0, 1.0, 0.0)
Z_AXIS = (0.0, 0.0, 1.0)

# Poses are lists of world-axis rotations per bone, in order -- see
# `world_rotation` in blender_prepare_humanoid.py for why they are not written
# as plain Euler angles.
#
# "phone" is the banker's, and the whole shot rests on one thing in it: the
# triangle of window enclosed by the raised arm. It survives the quad's 1.82x
# vertical squash only if it is tall in world space, so the elbow is held out
# and up rather than hanging at the waist -- an elbow at the waist folds the
# forearm back along the upper arm and the two read as one plank.
POSES = {
    "phone": {
        "LeftUpperArm": [(Y_AXIS, 74.0)],
        "LeftLowerArm": [(Y_AXIS, 14.0)],
        # Y on an arm is its angle in the frontal plane -- -74 is hanging
        # straight down, 0 is straight out -- and the forearm's flexion is
        # about the same axis with the *opposite* sign, because it swings back
        # up through that plane. Getting that sign wrong points the hand at the
        # floor and looks exactly like a rig that will not pose.
        "RightUpperArm": [(Y_AXIS, -55.0), (Z_AXIS, -25.0)],
        "RightLowerArm": [(Y_AXIS, 170.0)],
        "Head": [(Z_AXIS, 8.0)],
        "Chest": [(Z_AXIS, -6.0)],
    },
    "rest": {},
    "stand": {
        "LeftUpperArm": [(Y_AXIS, 74.0)],
        "LeftLowerArm": [(Y_AXIS, 14.0)],
        "RightUpperArm": [(Y_AXIS, -74.0)],
        "RightLowerArm": [(Y_AXIS, -14.0)],
    },
}


def argv_after_dashes():
    return sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []


def armature():
    for obj in bpy.context.scene.objects:
        if obj.type == "ARMATURE":
            return obj
    raise SystemExit("silhouette: this .blend has no rig to pose")


def apply_pose(rig, pose, overrides):
    # The prepared humanoids carry authored actions, and one of them is usually
    # still assigned -- which is evaluated at render time and silently replaces
    # every rotation set here. Posing a rig that has animation data does nothing
    # at all, and looks exactly like a pose that was written wrong.
    rig.animation_data_clear()
    for bone_name, steps in list(pose.items()) + list(overrides.items()):
        bone = find_bone(rig, bone_name)
        if bone is None:
            print(f"[silhouette] no bone {bone_name}; skipped")
            continue
        bone.rotation_mode = "XYZ"
        bone.rotation_euler = world_rotation(bone, steps)
        print(f"[silhouette] posed {bone.name} {steps}")
    bpy.context.view_layer.update()


def posed_bounds():
    """World-space bounds of the mesh *as posed*, not at rest."""
    depsgraph = bpy.context.evaluated_depsgraph_get()
    lo = Vector((1e9, 1e9, 1e9))
    hi = Vector((-1e9, -1e9, -1e9))
    for obj in bpy.context.scene.objects:
        if obj.type != "MESH":
            continue
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        for vertex in mesh.vertices:
            world = evaluated.matrix_world @ vertex.co
            lo = Vector((min(lo.x, world.x), min(lo.y, world.y), min(lo.z, world.z)))
            hi = Vector((max(hi.x, world.x), max(hi.y, world.y), max(hi.z, world.z)))
        evaluated.to_mesh_clear()
    return lo, hi


def add_camera(lo, hi, quad_aspect, fill, bias):
    """Frame the quad's own shape around the figure, feet near the bottom."""
    view_height = (hi.z - lo.z) / fill
    view_width = view_height * quad_aspect
    centre_x = (lo.x + hi.x) / 2 + bias * view_width
    # The figure stands on the quad rather than floating in it: the same slack
    # below the shoes as above the crown would put him in the middle of the air.
    centre_z = (lo.z + hi.z) / 2 + (view_height - (hi.z - lo.z)) * 0.15

    data = bpy.data.cameras.new("silhouette_camera")
    data.type = "ORTHO"
    data.ortho_scale = view_height  # refined in configure_render
    camera = bpy.data.objects.new("silhouette_camera", data)
    camera.location = (centre_x, lo.y - (hi - lo).length * 3.0, centre_z)
    camera.rotation_euler = (math.radians(90), 0.0, 0.0)
    bpy.context.scene.collection.objects.link(camera)
    bpy.context.scene.camera = camera

    reach = max(hi.x - centre_x, centre_x - lo.x) * 2.0
    if reach > view_width:
        print(f"[silhouette] WARNING: the pose is {reach:.2f} across and the "
              f"quad only shows {view_width:.2f} -- it will be clipped")
    return view_width, view_height


def configure_render(master_width, master_height, view_width, view_height):
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x = master_width
    scene.render.resolution_y = master_height
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.view_settings.view_transform = "Standard"

    # The master is rendered at the quad's *own* shape -- tall, square pixels,
    # nothing squashed -- because it is the file a person draws on, and drawing
    # on a pre-squashed image means drawing eggs to get circles. The squash is
    # applied once, later, by billboard_texture.flatten().
    #
    # This is also why the render is not simply forced into a square with the
    # pixel aspect: both pixel_aspect factors are clamped to a minimum of 1.0,
    # so asking for pixel_aspect_x = 0.55 silently gets you 1.0 and a square
    # frame -- which renders the figure at half the width it should be and looks
    # exactly like a model that is too thin.
    scene.render.pixel_aspect_x = 1.0
    scene.render.pixel_aspect_y = 1.0
    scene.camera.data.sensor_fit = "VERTICAL"
    scene.camera.data.ortho_scale = view_height

    shading = scene.display.shading
    shading.light = "FLAT"
    shading.color_type = "SINGLE"
    shading.single_color = (0.0, 0.0, 0.0)
    shading.show_object_outline = False
    shading.show_specular_highlight = False
    for material in bpy.data.materials:
        material.use_backface_culling = False


def dump_joints(rig, lo, hi, view_width, view_height, size, stretch):
    """Where the posed skeleton's joints land in the billboard's picture.

    The point of this is that a drawn silhouette can then hang off a real
    skeleton rather than off guesses. Coordinates come out in *picture* space --
    the 64 x 116 the television shows, not the 64 x 64 of the texture -- because
    that is the space the drawing is authored in; `_by` in
    gen_model_textures.py divides by the same stretch on the way to texels.
    """
    centre_x = (lo.x + hi.x) / 2
    centre_z = (lo.z + hi.z) / 2 + (view_height - (hi.z - lo.z)) * 0.15
    left = centre_x - view_width / 2
    top = centre_z + view_height / 2

    def project(point):
        return (round((point.x - left) / view_width * size, 1),
                round((top - point.z) / view_height * size * stretch, 1))

    print("[joints] picture-space, x of 64 and y of %.0f:" % (size * stretch))
    for bone in rig.pose.bones:
        head = project(rig.matrix_world @ bone.head)
        tail = project(rig.matrix_world @ bone.tail)
        print(f"[joints]   {bone.name:16s} head {head}  tail {tail}")


def recolour_master(master_path, colour):
    """Flatten the render to one colour, keeping its soft edge.

    The master keeps its antialiasing: it is drawn on, not sampled, and a hard
    edge at this size is only harder to paint against. `flatten()` is what
    decides which texels survive, and it does that after the box filter.
    """
    from PIL import Image
    image = Image.open(master_path).convert("RGBA")
    flat = Image.new("RGBA", image.size, tuple(colour))
    flat.putalpha(image.getchannel("A"))
    flat.save(master_path)
    return flat


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", required=True)
    parser.add_argument("--pose", default="phone", choices=sorted(POSES))
    parser.add_argument("--size", type=int, default=64)
    parser.add_argument("--master", required=True,
                        help="the tall, unsquashed PNG to write and to draw on")
    parser.add_argument("--scale", type=int, default=8,
                        help="master width as a multiple of the texture's")
    parser.add_argument("--quad", default="1.1x2.0",
                        help="the billboard's width x height in Blender units")
    parser.add_argument("--fill", type=float, default=0.93,
                        help="fraction of the quad's height the figure takes")
    parser.add_argument("--bias", type=float, default=0.0,
                        help="shift the framing sideways, in view widths")
    parser.add_argument("--threshold", type=int, default=110,
                        help="alpha at which a texel becomes opaque")
    parser.add_argument("--colour", default="16,14,20,255")
    parser.add_argument("--mirror", action="store_true",
                        help="flip left-right; which side the raised arm ends "
                             "up on is a lighting decision, not an anatomical "
                             "one -- see the note below")
    parser.add_argument("--joints", action="store_true",
                        help="also print where the posed skeleton lands in the "
                             "billboard's picture, for a drawing to hang off")
    parser.add_argument("--bone", action="append", default=[],
                        help="override one bone: Name=axis:deg[,axis:deg]")
    args = parser.parse_args(argv_after_dashes())

    quad_w, quad_h = (float(v) for v in args.quad.lower().split("x"))
    overrides = {}
    for spec in args.bone:
        name, steps = spec.split("=", 1)
        parsed = []
        for step in steps.split(","):
            axis, degrees = step.split(":")
            parsed.append(({"x": X_AXIS, "y": Y_AXIS, "z": Z_AXIS}[axis.lower()],
                           float(degrees)))
        overrides[name] = parsed

    rig = armature()
    apply_pose(rig, POSES[args.pose], overrides)
    lo, hi = posed_bounds()
    view_width, view_height = add_camera(lo, hi, quad_w / quad_h, args.fill,
                                         args.bias)

    if args.joints:
        dump_joints(rig, lo, hi, view_width, view_height, args.size,
                    quad_h / quad_w)

    colour = [int(c) for c in args.colour.split(",")]
    master_width, master_height = billboard_texture.master_size(
        args.size, quad_w, quad_h, args.scale)
    configure_render(master_width, master_height, view_width, view_height)

    master_path = os.path.abspath(args.master)
    os.makedirs(os.path.dirname(master_path), exist_ok=True)
    bpy.context.scene.render.filepath = master_path
    bpy.ops.render.render(write_still=True)
    master = recolour_master(master_path, colour)
    print(f"    [SILHOUETTE] {args.master}  {master_width}x{master_height}")

    # The rig's render is one flat matte by construction, so its colour is
    # stamped rather than quantised; a master somebody has painted keeps its own.
    flat = billboard_texture.flatten(master, args.size, args.threshold,
                                     args.mirror, colour)
    flat.save(os.path.abspath(args.out))
    covered = flat.getchannel("A").histogram()[255]
    print(f"    [BILLBOARD] {args.out}  {covered} of {args.size ** 2} texels")


main()
