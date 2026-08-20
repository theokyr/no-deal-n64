#!/usr/bin/env python3
"""Render a model's .blend flat, from the front, so the art can be checked
before the ROM is built.

    blender --background assets/models/banker.blend --factory-startup \
        --python tools/blender_preview_model.py -- --out /tmp/banker.png

or, which is the same thing:

    make preview MODEL=banker

This exists because of the billboards. A texture drawn on a square 64x64 grid
is not what the television shows: `banker.png` is stretched across a quad 1.1
Blender units wide and 2.0 tall, so a texel there is 1.8 times taller than it
is wide and everything round on it comes out an egg. Looking at the PNG proves
nothing about the picture, and looking at a frame of the ROM costs a build and
a run of the emulator. This is the cheap check in between: the *quad*, with the
texture on it, at the aspect the game will draw it -- so a shape that is wrong
in the picture is wrong here too, in the same way.

Workbench is deliberate. The materials these assets use are unlit cutouts
(`shaded=False`, `LAYER_CUTOUT`), and a lit render would shade a silhouette
into something the N64 will never draw. Workbench's flat texture mode is the
closest thing Blender has to what the RDP does with these.
"""

import argparse
import math
import os
import sys

import bpy
from mathutils import Vector


def argv_after_dashes():
    return sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []


def mesh_objects():
    return [o for o in bpy.context.scene.objects if o.type == "MESH"]


def bounds(objects):
    """World-space min/max over every mesh corner in the scene."""
    corners = [o.matrix_world @ Vector(c) for o in objects for c in o.bound_box]
    if not corners:
        raise SystemExit("preview: the .blend has no mesh to look at")
    lo = Vector((min(c.x for c in corners), min(c.y for c in corners),
                 min(c.z for c in corners)))
    hi = Vector((max(c.x for c in corners), max(c.y for c in corners),
                 max(c.z for c in corners)))
    return lo, hi


def add_camera(lo, hi, yaw_degrees, margin, width, height):
    """An orthographic camera on the outside of the model, level with it.

    Orthographic on purpose: perspective would put a vanishing point through
    the art and make a straight edge look tapered, which is exactly the kind of
    thing this render is supposed to be trusted about.
    """
    centre = (lo + hi) / 2
    radius = (hi - lo).length
    yaw = math.radians(yaw_degrees)

    # yaw 0 looks along +Y, i.e. at the front of a quad built in the XZ plane,
    # which is how every billboard in assets/models is drawn.
    direction = Vector((math.sin(yaw), math.cos(yaw), 0.0))
    data = bpy.data.cameras.new("preview_camera")
    data.type = "ORTHO"
    camera = bpy.data.objects.new("preview_camera", data)
    camera.location = centre - direction * radius * 2.0
    camera.rotation_euler = (math.radians(90), 0.0, math.radians(-yaw_degrees))
    bpy.context.scene.collection.objects.link(camera)
    bpy.context.scene.camera = camera

    # `ortho_scale` is the span of the *longer* image axis, so fitting is not
    # simply the larger extent: a tall model in a tall frame is bounded by its
    # height, the same model in a wide one by its width.
    across = abs((hi - lo).x * math.cos(yaw)) + abs((hi - lo).y * math.sin(yaw))
    longest = max(width, height)
    data.ortho_scale = margin * max(across * longest / width,
                                    (hi - lo).z * longest / height)
    return camera


def configure_render(width, height, background):
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x = width
    scene.render.resolution_y = height
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = "PNG"
    scene.render.film_transparent = False
    scene.view_settings.view_transform = "Standard"

    shading = scene.display.shading
    shading.light = "FLAT"
    shading.color_type = "TEXTURE"
    shading.show_object_outline = False
    shading.show_specular_highlight = False
    shading.background_type = "VIEWPORT"
    shading.background_color = background

    # Cutouts, the same way the RDP does them: a texel is opaque or it is gone.
    for material in bpy.data.materials:
        if hasattr(material, "blend_method"):
            material.blend_method = "CLIP"
        material.use_backface_culling = False


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", required=True, help="PNG to write")
    parser.add_argument("--width", type=int, default=360)
    parser.add_argument("--height", type=int, default=640)
    parser.add_argument("--yaw", type=float, default=0.0,
                        help="degrees around Z; 0 is the front of a billboard")
    parser.add_argument("--margin", type=float, default=1.06)
    parser.add_argument("--background", default="0.36,0.38,0.45",
                        help="viewport colour behind the model, r,g,b in 0..1")
    args = parser.parse_args(argv_after_dashes())

    colour = tuple(float(c) for c in args.background.split(","))
    lo, hi = bounds(mesh_objects())
    add_camera(lo, hi, args.yaw, args.margin, args.width, args.height)
    configure_render(args.width, args.height, colour)

    bpy.context.scene.render.filepath = os.path.abspath(args.out)
    bpy.ops.render.render(write_still=True)
    print(f"    [PREVIEW] {args.out}")


main()
