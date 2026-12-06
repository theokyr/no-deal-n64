"""Build a first-pass .blend for every model in the asset inventory.

    blender --background --factory-startup \
            --python tools/blender_build_assets.py -- --out assets/models

This is a bootstrap, not a build step. It writes `assets/models/<name>.blend`
from scratch, so **running it discards any hand-authoring in those files** --
which is why `make assets` does not call it and `make blends` warns first. The
intended workflow after this script has run once is:

    edit the .blend in Blender  ->  make models  ->  make

An artist replacing a placeholder therefore never has to touch Python, the
Makefile, or the C. The two things a .blend must keep for the pipeline to work
are documented in `docs/authoring.md`, and both are set up here:

  1. every material carries an `f3d_mat` custom property (see
     `tools/blender_f3d.py`) naming its texture and render state, and
  2. anything animated is animated by an armature -- Tiny3D's converter only
     reads animation channels that target a bone, and silently drops the rest.

Geometry is authored with explicit vertex and UV lists rather than with
Blender's primitive operators and unwrapping, because several of these assets
address a specific rectangle of a shared texture atlas (a trash item, a button
label, a case number) and an automatic unwrap would not land on it.
"""

import argparse
import math
import os
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import blender_f3d as f3d  # noqa: E402

TEXTURE_SIZE = 64

# Blender units are metres-ish: the host is 1.8 tall. Tiny3D multiplies by 64
# to get its own integer world units, so nothing here may exceed +/-512.
HOST_HEIGHT = 1.8


# --- Blender plumbing ------------------------------------------------------

def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def uv(px, py):
    """Texture pixel -> Blender UV. Blender's V axis runs the other way."""
    return (px / TEXTURE_SIZE, 1.0 - py / TEXTURE_SIZE)


class Geometry:
    """Accumulates vertices, triangles and per-corner UVs for one mesh."""

    def __init__(self):
        self.verts = []
        self.faces = []
        self.uvs = []  # one (u, v) per face corner, flattened per face

    def add_face(self, points, uv_points):
        base = len(self.verts)
        self.verts.extend(points)
        self.faces.append(tuple(range(base, base + len(points))))
        self.uvs.append(list(uv_points))

    def quad(self, p0, p1, p2, p3, rect):
        """A quad with the texture rect (x, y, w, h) mapped corner to corner."""
        x, y, w, h = rect
        self.add_face(
            [p0, p1, p2, p3],
            [uv(x, y + h), uv(x + w, y + h), uv(x + w, y), uv(x, y)],
        )

    def box(self, centre, size, rect, skip_bottom=False, skip=()):
        """An axis-aligned box, every face sharing the same texture rect.

        `skip` names faces to leave out ("top", "bottom", "front", "back",
        "left", "right"). Faces no camera can see are the cheapest triangles to
        remove, and an open face is how a container gets an inside.
        """
        cx, cy, cz = centre
        sx, sy, sz = (s / 2.0 for s in size)
        x0, x1 = cx - sx, cx + sx
        y0, y1 = cy - sy, cy + sy
        z0, z1 = cz - sz, cz + sz
        corners = {
            "top": ((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)),
            "bottom": ((x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0)),
            "front": ((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)),
            "back": ((x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1)),
            "left": ((x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1)),
            "right": ((x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)),
        }
        for name, points in corners.items():
            if skip_bottom and name == "bottom":
                continue
            if name in skip:
                continue
            self.quad(*points, rect)
        return self

    def prism(self, centre, size, rect):
        """A flat box, used for the extruded trash props."""
        return self.box(centre, size, rect)


def make_object(name, geometry, material):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(geometry.verts, [], geometry.faces)
    mesh.update()

    layer = mesh.uv_layers.new(name="UVMap")
    index = 0
    for face_uvs in geometry.uvs:
        for point in face_uvs:
            layer.data[index].uv = point
            index += 1

    # Everything is flat-shaded: the RDP has one normal per vertex and low-poly
    # props look better faceted than smoothed.
    mesh.shade_flat()

    obj = bpy.data.objects.new(name, mesh)
    obj.data.materials.append(material)
    bpy.context.scene.collection.objects.link(obj)

    triangulate(obj)
    return obj


def triangulate(obj):
    modifier = obj.modifiers.new("Triangulate", "TRIANGULATE")
    modifier.min_vertices = 4
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier=modifier.name)


def make_material(name, texture_dir, **kwargs):
    """A material with both an `f3d_mat` property and a visible texture node.

    The custom property is what the converter reads; the node tree exists only
    so the .blend looks right in Blender's viewport when an artist opens it.
    """
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    f3d.apply(material, **kwargs)

    texture = kwargs.get("texture")
    if texture:
        path = os.path.join(texture_dir, texture)
        if os.path.exists(path):
            image = bpy.data.images.load(path, check_existing=True)
            tree = material.node_tree
            node = tree.nodes.new("ShaderNodeTexImage")
            node.image = image
            node.interpolation = "Closest"
            node.location = (-320, 300)
            bsdf = tree.nodes.get("Principled BSDF")
            if bsdf:
                tree.links.new(node.outputs["Color"], bsdf.inputs["Base Color"])
                if "Alpha" in bsdf.inputs:
                    tree.links.new(node.outputs["Alpha"], bsdf.inputs["Alpha"])
    return material


# --- Rigs and animation ----------------------------------------------------

def make_armature(name, bones):
    """`bones` is a list of (name, head, tail, parent-or-None), roots first."""
    data = bpy.data.armatures.new(name)
    obj = bpy.data.objects.new(name, data)
    bpy.context.scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode="EDIT")
    created = {}
    for bone_name, head, tail, parent in bones:
        bone = data.edit_bones.new(bone_name)
        bone.head = head
        bone.tail = tail
        if parent:
            bone.parent = created[parent]
        created[bone_name] = bone
    bpy.ops.object.mode_set(mode="OBJECT")
    return obj


def bind(mesh_obj, armature_obj, assign):
    """Weight every vertex to exactly one bone.

    `assign` maps a vertex coordinate to a bone name. One influence per vertex
    is all either N64 pipeline supports, and leaving a vertex unweighted is
    worse than picking the wrong bone: the glTF exporter invents a
    `neutral_bone` for it, which Tiny3D's bone parser loops forever on.
    """
    groups = {}
    for index, vertex in enumerate(mesh_obj.data.vertices):
        bone_name = assign(Vector(vertex.co))
        if bone_name not in groups:
            groups[bone_name] = mesh_obj.vertex_groups.new(name=bone_name)
        groups[bone_name].add([index], 1.0, "REPLACE")

    mesh_obj.parent = armature_obj
    modifier = mesh_obj.modifiers.new("Armature", "ARMATURE")
    modifier.object = armature_obj


def make_action(armature_obj, name, tracks, length):
    """Create one named action. Tiny3D looks animations up by this name.

    `tracks` maps a bone name to a list of
    (frame, location, rotation_euler_degrees, scale) tuples; any of the three
    may be None to leave that channel alone.
    """
    if armature_obj.animation_data is None:
        armature_obj.animation_data_create()

    action = bpy.data.actions.new(name)
    # Without a fake user Blender drops an action the moment it is not the
    # active one, and the glTF exporter then has nothing to export.
    action.use_fake_user = True
    armature_obj.animation_data.action = action

    for bone_name, keys in tracks.items():
        pose_bone = armature_obj.pose.bones[bone_name]
        pose_bone.rotation_mode = "XYZ"
        for frame, location, rotation, scale in keys:
            if location is not None:
                pose_bone.location = location
                pose_bone.keyframe_insert("location", frame=frame)
            if rotation is not None:
                pose_bone.rotation_euler = [math.radians(a) for a in rotation]
                pose_bone.keyframe_insert("rotation_euler", frame=frame)
            if scale is not None:
                pose_bone.scale = scale
                pose_bone.keyframe_insert("scale", frame=frame)

    bpy.context.scene.frame_end = max(bpy.context.scene.frame_end, length)
    return action


def save(out_dir, name):
    os.makedirs(out_dir, exist_ok=True)
    path = os.path.abspath(os.path.join(out_dir, f"{name}.blend"))
    bpy.ops.wm.save_as_mainfile(filepath=path)
    print(f"[assets] wrote {path}")


# --- Revolved shapes -------------------------------------------------------

def add_revolved(geometry, profile, segments, rect, centre=(0.0, 0.0)):
    """Sweep a (radius, z) profile around the Z axis.

    Used for the two domed buttons, which are the only curved things in the
    game. `profile` runs bottom to top; a zero radius at either end closes the
    shape with a fan instead of a band.
    """
    cx, cy = centre
    x, y, w, h = rect

    def point(radius, z, index):
        angle = 2.0 * math.pi * index / segments
        return (cx + math.cos(angle) * radius, cy + math.sin(angle) * radius, z)

    for (r0, z0), (r1, z1) in zip(profile, profile[1:]):
        for i in range(segments):
            j = (i + 1) % segments
            u0 = x + w * i / segments
            u1 = x + w * (i + 1) / segments
            if r0 == 0.0:
                geometry.add_face(
                    [point(r1, z1, i), point(r1, z1, j), (cx, cy, z0)],
                    [uv(u0, y), uv(u1, y), uv((u0 + u1) / 2, y + h)])
            elif r1 == 0.0:
                geometry.add_face(
                    [point(r0, z0, i), point(r0, z0, j), (cx, cy, z1)],
                    [uv(u0, y + h), uv(u1, y + h), uv((u0 + u1) / 2, y)])
            else:
                geometry.quad(point(r0, z0, i), point(r0, z0, j),
                              point(r1, z1, j), point(r1, z1, i),
                              (u0, y, u1 - u0, h))


# --- The assets ------------------------------------------------------------
# Every builder takes the texture directory and leaves one finished scene
# behind. Sizes are in Blender units, i.e. roughly metres against a 1.8 unit
# host. Flat pieces are authored double-sided (`cull_back=False`) so that a
# winding mistake shows up as a visible surface rather than an invisible one;
# closed solids cull, because on a 60-odd triangle prop that is free RSP time.


# How many times the wall texture repeats across a wall.
WALL_REPEATS = 4


def build_studio(textures):
    """Floor, back wall and both side walls. Audience and lights are painted on."""
    floor = Geometry()
    floor.quad((-6, -6, 0), (6, -6, 0), (6, 6, 0), (-6, 6, 0), (0, 0, 64, 64))
    make_object("floor", floor,
                make_material("studio_floor", textures, texture="studio_floor.png",
                              cull_back=False))

    # The wall texture repeats sideways. Drawn once across twelve units, a head
    # in the crowd is nearly two units wide -- as wide as the host is tall --
    # and the audience reads as a row of boulders. Four repeats put a head at
    # about thirty centimetres, which is a head.
    #
    # The texture was already drawn to tile: its rows of heads run from x = -2
    # to x = 66 so that the half at one edge completes the half at the other.
    # Only the UVs and the wrap mode were missing.
    #
    # S wraps and T does not. Wrapping T as well would blend the stage lights
    # along the top edge into the back row of the crowd along the bottom one.
    walls = Geometry()
    top = 4.5
    repeat = 64 * WALL_REPEATS
    walls.quad((-6, 5, 0), (6, 5, 0), (6, 5, top), (-6, 5, top), (0, 0, repeat, 64))
    walls.quad((-6, -5, 0), (-6, 5, 0), (-6, 5, top), (-6, -5, top), (0, 0, repeat, 64))
    walls.quad((6, 5, 0), (6, -5, 0), (6, -5, top), (6, 5, top), (0, 0, repeat, 64))
    make_object("walls", walls,
                make_material("studio_wall", textures, texture="studio_wall.png",
                              cull_back=False, clamp_s=False))


def build_valueboard(textures):
    """One flanking panel. The values themselves are screen-space text."""
    geometry = Geometry()
    geometry.quad((-0.6, 0, 0), (0.6, 0, 0), (0.6, 0, 3.2), (-0.6, 0, 3.2),
                  (0, 0, 64, 64))
    make_object("valueboard", geometry,
                make_material("valueboard", textures, texture="valueboard.png",
                              cull_back=False))


# The briefcase stands on end, its big face towards the camera, the way the
# show displays them. Lying flat it is edge-on from every camera in section 5
# of the design and there is nowhere legible to put the number.
CASE_WIDTH, CASE_THICKNESS, CASE_HEIGHT = 0.45, 0.11, 0.34


def _case_body(geometry, height):
    """A five-sided box plus a flat handle plate: twelve triangles.

    Twenty-six of these are on screen at once, so the case is the one asset
    where triangle count is worth being mean about -- every face costs 52
    triangles across the grid. The bottom is omitted because no camera in
    section 5 of the design ever looks under a case.
    """
    geometry.box((0, 0, height / 2), (CASE_WIDTH, CASE_THICKNESS, height),
                 (0, 32, 64, 32), skip_bottom=True)
    # Handle, standing proud of the top edge.
    front = -CASE_THICKNESS / 2 - 0.006
    geometry.quad((-0.075, front, height + 0.005), (0.075, front, height + 0.005),
                  (0.075, front, height + 0.075), (-0.075, front, height + 0.075),
                  (0, 24, 64, 16))


def build_case_closed(textures):
    geometry = Geometry()
    _case_body(geometry, CASE_HEIGHT)
    make_object("case_closed", geometry,
                make_material("case", textures, texture="case.png"))


def build_case_open(textures):
    """The reveal pose: lying flat with the lid hinged back.

    A case only ever opens in close-up, on the table, so this one is authored
    lying down -- the opposite of the grid pose, and the reason the two are
    separate files rather than one model with a lid bone.
    """
    geometry = Geometry()
    geometry.box((0, 0, CASE_THICKNESS / 2),
                 (CASE_WIDTH, CASE_HEIGHT, CASE_THICKNESS),
                 (0, 32, 64, 32), skip_bottom=True)
    make_object("case_open", geometry,
                make_material("case", textures, texture="case.png"))

    lid = Geometry()
    lid.box((0, 0, 0.02), (CASE_WIDTH, CASE_HEIGHT, 0.04), (0, 0, 64, 32))
    lid_obj = make_object("case_lid", lid,
                          make_material("case_lid", textures, texture="case.png"))
    lid_obj.location = (0, CASE_HEIGHT / 2, CASE_THICKNESS)
    lid_obj.rotation_euler = (math.radians(-105), 0, 0)


def build_case_reveal(textures):
    """The case that opens, hinged on a lid bone.

    It is a separate model from `case_closed` rather than an animation on it,
    because a Tiny3D pose lives in the model's skeleton and every copy of a
    model shares it -- posing a lid on `case_closed` would open all twenty-six
    at once. So the grid draws the cheap static case, and the one case being
    opened is drawn as this instead, in the same place.

    Two things about the construction are load-bearing.

    **The lid shares no plane with the body.** It is a separate slab standing
    just proud of the front, and the body is open at the front behind it. Built
    the obvious way -- front half of a box for the lid, back half for the body
    -- the two halves meet at y = 0, and every vertex on that plane is as much
    lid as body. `bind` has to pick one, so half the lid ends up weighted to
    the root bone, and the lid then stretches open instead of swinging: it
    reads as the whole case deforming into an open shape rather than as a lid
    coming off. The gap here is 0.003, which is a fifth of a scene unit and
    invisible, and it makes the weighting unambiguous.

    **It hinges at the bottom and falls towards the viewer.** Two earlier
    versions did not read at all. Hinged at the top it swings up into the
    camera, which is almost pure foreshortening -- the lid changes size rather
    than visibly moving. Hinged at the left it swings into the assistant, who
    stands on that side, and ends edge-on to the camera: a one-pixel sliver
    behind a person. Falling forward from the bottom edge, the whole face of
    the lid rotates through the frame in full view of a camera that is above
    and in front, which is the only one of the three that looks like a case
    being opened.
    """
    half = CASE_THICKNESS / 2.0
    lid_back = -(half + 0.003)
    lid_front = -(half + 0.015)
    lid_mid = (lid_front + lid_back) / 2.0

    # A pose rotation is expressed in the bone's own frame, where Y runs along
    # the bone. So the bone is laid along the hinge -- the bottom front edge,
    # pointing +X -- and a rotation about its local Y is then a rotation about
    # world X, which is the lid falling forward.
    armature = make_armature("case_reveal_rig", [
        ("root", (0, 0, 0), (0, 0, 0.1), None),
        ("lid", (0, lid_mid, 0), (0.1, lid_mid, 0), "root"),
    ])

    geometry = Geometry()
    # The case, open at the front so there is an inside for a prize to be in.
    geometry.box((0, 0, CASE_HEIGHT / 2), (CASE_WIDTH, CASE_THICKNESS, CASE_HEIGHT),
                 (0, 32, 64, 32), skip=("front", "bottom"))
    geometry.box((0, lid_mid, CASE_HEIGHT / 2),
                 (CASE_WIDTH, lid_back - lid_front, CASE_HEIGHT), (0, 32, 64, 32))
    # The handle stays on the body. Put it on the lid and it ends up lying on
    # the floor of an open case, which is not where a handle goes.
    handle = -0.02
    geometry.quad((-0.075, handle, CASE_HEIGHT + 0.005), (0.075, handle, CASE_HEIGHT + 0.005),
                  (0.075, handle, CASE_HEIGHT + 0.075), (-0.075, handle, CASE_HEIGHT + 0.075),
                  (0, 24, 64, 16))

    case = make_object("case_reveal", geometry,
                       make_material("case", textures, texture="case.png"))
    # Unambiguous: nothing in the body reaches past -half, and nothing in the
    # lid comes back to it.
    bind(case, armature, lambda co: "lid" if co.y < -(half + 0.001) else "root")

    # Closed is the rest pose, so there is no "Closed" action. The catch lets
    # go, the lid swings, and it settles -- a lid that opens at a constant rate
    # reads as a hatch rather than as a latch.
    make_action(armature, "Open", {
        "lid": [
            (1, None, (0, 0, 0), None),
            (7, None, (0, 12, 0), None),
            (26, None, (0, 104, 0), None),
            (32, None, (0, 95, 0), None),
            (38, None, (0, 99, 0), None),
        ]}, 38)


# The value board's atlas geometry, the other half of the agreement with
# `SCENE_VALUE_*` in src/scene/scene.h and `valuenums` in
# tools/gen_model_textures.py.
#
# The anchor is the *spare* twenty-fourth cell, at the largest offset in both
# axes -- not the last one used. A tile window can only move backwards through
# a texture, so an anchor that is merely last in reading order cannot reach the
# cells in the column to its right.
VALUE_ANCHOR_X, VALUE_ANCHOR_Y = 31, 55
VALUE_CELL_W, VALUE_CELL_H = 31, 5


def build_valueslot(textures):
    """One entry on a value board: a quad, drawn twenty-six times.

    Which amount it shows is a tile window; whether it is still in play is a
    primitive colour set per copy. So the whole ladder is one mesh, one texture
    and fifty-two triangles.
    """
    geometry = Geometry()
    geometry.quad((-0.46, 0, -0.075), (0.46, 0, -0.075),
                  (0.46, 0, 0.075), (-0.46, 0, 0.075),
                  (VALUE_ANCHOR_X, VALUE_ANCHOR_Y, VALUE_CELL_W, VALUE_CELL_H))
    make_object("valueslot", geometry,
                make_material("valueslot", textures, texture="valuenums.png",
                              combiner=f3d.COMBINER_TEX_PRIM,
                              layer=f3d.LAYER_CUTOUT, cull_back=False,
                              clamp=True, prim_color=(1.0, 1.0, 1.0, 1.0)))


def build_popburst(textures):
    """The flash behind a revealed prize: one quad, spun and scaled from C.

    It is a billboard rather than a particle system because a particle system
    is a per-frame cost and this is two triangles that only exist for about a
    second. Unshaded, so it stays the same brightness wherever the set lighting
    puts it, and cutout so the corners of the quad are not a black square.
    """
    geometry = Geometry()
    geometry.quad((-0.5, 0, -0.5), (0.5, 0, -0.5), (0.5, 0, 0.5), (-0.5, 0, 0.5),
                  (0, 0, 64, 64))
    make_object("popburst", geometry,
                make_material("popburst", textures, texture="popburst.png",
                              layer=f3d.LAYER_CUTOUT, shaded=False,
                              cull_back=False, clamp=True))


# The atlas cell these UVs are authored on. It is the LAST cell, not the first:
# the RDP samples a texture at (S - tile origin), so a window can only ever
# move backwards through an atlas. `SCENE_NUMBER_ANCHOR_*` in src/scene/scene.h
# is the same pair of numbers and explains the consequence.
NUMBER_ANCHOR_X, NUMBER_ANCHOR_Y = 48, 50
BUTTON_ANCHOR_X = 32


def build_casenumber(textures):
    """One quad, UV-mapped to the last cell of the number atlas.

    Every case draws this same two-triangle model; which of the 26 numbers
    appears is chosen at draw time by moving the RDP's tile window, so there is
    exactly one mesh and one texture for all of them. `scene_number_window()`
    is the other half.
    """
    geometry = Geometry()
    geometry.quad((-0.115, 0, -0.096), (0.115, 0, -0.096),
                  (0.115, 0, 0.096), (-0.115, 0, 0.096),
                  (NUMBER_ANCHOR_X, NUMBER_ANCHOR_Y, 12, 10))
    make_object("casenumber", geometry,
                make_material("casenumber", textures, texture="casenums.png",
                              layer=f3d.LAYER_CUTOUT, cull_back=False,
                              clamp=True))


def build_table(textures):
    geometry = Geometry()
    geometry.box((0, 0, 0.75), (2.0, 1.0, 0.09), (0, 0, 64, 32))
    # A modesty panel instead of legs: two fewer boxes, and the cameras that
    # show the table never see under it.
    geometry.box((0, 0.42, 0.36), (1.9, 0.08, 0.70), (0, 32, 64, 32))
    make_object("table", geometry,
                make_material("table", textures, texture="table.png"))


def build_phone(textures):
    """Base plus handset, with the handset on its own bone so it can ring."""
    armature = make_armature("phone_rig", [
        ("root", (0, 0, 0), (0, 0, 0.1), None),
        ("handset", (0, 0, 0.08), (0, 0, 0.16), "root"),
    ])

    geometry = Geometry()
    geometry.box((0, 0, 0.025), (0.30, 0.22, 0.05), (0, 32, 64, 32))   # base
    geometry.box((0, 0, 0.10), (0.28, 0.07, 0.06), (0, 0, 64, 32))     # handset bar
    geometry.box((-0.11, 0, 0.085), (0.07, 0.07, 0.05), (0, 0, 64, 32))
    geometry.box((0.11, 0, 0.085), (0.07, 0.07, 0.05), (0, 0, 64, 32))

    phone = make_object("phone", geometry,
                        make_material("phone", textures, texture="phone.png"))
    bind(phone, armature, lambda co: "handset" if co.z > 0.055 else "root")

    # There is no "Idle" action: a prop at rest is the armature's rest pose,
    # and a single-keyframe action has zero duration, which the converter drops
    # anyway. Not playing an animation is the idle state.
    # Ringing: a fast rock and hop, the way a prop telephone does it on TV.
    make_action(armature, "Ring", {
        "handset": [
            (1, (0, 0, 0.0), (0, 0, 0), None),
            (4, (0, 0, 0.02), (0, 6, 0), None),
            (8, (0, 0, 0.0), (0, -6, 0), None),
            (12, (0, 0, 0.02), (0, 5, 0), None),
            (16, (0, 0, 0.0), (0, 0, 0), None),
        ]}, 16)


def build_button(textures):
    """One dome. Drawn twice -- the second instance shifts the tile window
    across to the NO DEAL half of the texture."""
    armature = make_armature("button_rig", [
        ("root", (0, 0, 0), (0, 0, 0.05), None),
        ("dome", (0, 0, 0.03), (0, 0, 0.12), "root"),
    ])

    geometry = Geometry()
    # Base disc, then the dome itself: a three-band profile is enough curvature
    # at the ~34 pixels this is ever drawn at.
    add_revolved(geometry, [(0.0, 0.0), (0.12, 0.02)], 6,
                 (BUTTON_ANCHOR_X, 44, 32, 20))
    add_revolved(geometry, [(0.12, 0.02), (0.09, 0.06), (0.0, 0.10)], 6,
                 (BUTTON_ANCHOR_X, 0, 32, 44))

    button = make_object("button", geometry,
                         make_material("button", textures, texture="button.png"))
    bind(button, armature, lambda co: "dome" if co.z > 0.031 else "root")

    # As with the phone, the unpressed state is the rest pose, not an action.
    make_action(armature, "Press", {
        "dome": [
            (1, (0, 0, 0), None, None),
            (3, (0, 0, -0.025), None, None),
            (10, (0, 0, -0.025), None, None),
            (14, (0, 0, 0), None, None),
        ]}, 14)


def build_bankeroffice(textures):
    """Backdrop and desk, sited behind the studio wall so the cutaway is a
    camera move rather than a scene change."""
    backdrop = Geometry()
    backdrop.quad((-3, 0, 0), (3, 0, 0), (3, 0, 3.2), (-3, 0, 3.2), (0, 0, 64, 64))
    make_object("office_backdrop", backdrop,
                make_material("bankeroffice", textures, texture="bankeroffice.png",
                              shaded=False, cull_back=False))

    desk = Geometry()
    desk.box((0, -1.0, 0.37), (2.4, 0.9, 0.74), (0, 0, 64, 32))
    make_object("office_desk", desk,
                make_material("office_desk", textures, texture="table.png"))


def build_banker(textures):
    """A silhouette on a quad. Cheapest asset in the game, and the one the
    tone of the whole cutaway rests on."""
    armature = make_armature("banker_rig", [
        ("root", (0, 0, 0), (0, 0, 0.2), None),
        ("body", (0, 0, 0.2), (0, 0, 2.0), "root"),
    ])

    geometry = Geometry()
    geometry.quad((-0.55, 0, 0), (0.55, 0, 0), (0.55, 0, 2.0), (-0.55, 0, 2.0),
                  (0, 0, 64, 64))
    banker = make_object("banker", geometry,
                         make_material("banker", textures, texture="banker.png",
                                       layer=f3d.LAYER_CUTOUT, cull_back=False,
                                       shaded=False))
    bind(banker, armature, lambda co: "body" if co.z > 0.2 else "root")

    make_action(armature, "Idle", {
        "body": [
            (1, None, (0, 0, 0), None),
            (30, None, (0, 2.5, 0), None),
            (60, None, (0, 0, 0), None),
        ]}, 60)


CASH_BRICK = (0.30, 0.16, 0.05)


def _cash_stack(name, arrangement, textures):
    geometry = Geometry()
    for position in arrangement:
        geometry.box(position, CASH_BRICK, (0, 0, 64, 64), skip_bottom=True)
    make_object(name, geometry, make_material("cash", textures, texture="cash.png"))


def build_cash_s(textures):
    _cash_stack("cash_s", [(0, 0, 0.025)], textures)


def build_cash_m(textures):
    _cash_stack("cash_m", [
        (-0.16, 0, 0.025), (0.16, 0, 0.025),
        (-0.16, 0, 0.075), (0.16, 0, 0.075),
    ], textures)


def build_cash_l(textures):
    positions = []
    for layer in range(3):
        for column in range(2):
            for row in range(2):
                positions.append((-0.16 + column * 0.32, -0.09 + row * 0.18,
                                  0.025 + layer * 0.05))
    _cash_stack("cash_l", positions, textures)


# The five joke prizes share one texture; see TRASH_CELLS in
# tools/gen_model_textures.py for the layout these rects come from.
TRASH_BILLBOARDS = {
    "trash_duck": ((0, 0, 32, 32), 0.34, 0.34),
    "trash_apple": ((32, 0, 32, 32), 0.30, 0.30),
    "trash_banana": ((0, 32, 32, 32), 0.34, 0.34),
}
TRASH_PRISMS = {
    "trash_spoon": ((32, 32, 16, 32), 0.09, 0.34),
    "trash_pencil": ((48, 32, 16, 32), 0.07, 0.36),
}


def _build_trash_billboard(name, textures):
    rect, width, height = TRASH_BILLBOARDS[name]
    geometry = Geometry()
    geometry.quad((-width / 2, 0, 0), (width / 2, 0, 0),
                  (width / 2, 0, height), (-width / 2, 0, height), rect)
    make_object(name, geometry,
                make_material(name, textures, texture="trash.png",
                              layer=f3d.LAYER_CUTOUT, cull_back=False, shaded=False))


def _build_trash_prism(name, textures):
    rect, width, height = TRASH_PRISMS[name]
    geometry = Geometry()
    geometry.prism((0, 0, height / 2), (width, width * 0.6, height), rect)
    make_object(name, geometry,
                make_material(name, textures, texture="trash.png",
                              layer=f3d.LAYER_CUTOUT))


BUILDERS = {
    "studio": build_studio,
    "valueboard": build_valueboard,
    "case_closed": build_case_closed,
    "case_open": build_case_open,
    "case_reveal": build_case_reveal,
    "valueslot": build_valueslot,
    "popburst": build_popburst,
    "casenumber": build_casenumber,
    "table": build_table,
    "phone": build_phone,
    "button": build_button,
    "bankeroffice": build_bankeroffice,
    "banker": build_banker,
    "cash_s": build_cash_s,
    "cash_m": build_cash_m,
    "cash_l": build_cash_l,
}
for _name in TRASH_BILLBOARDS:
    BUILDERS[_name] = (lambda n: lambda t: _build_trash_billboard(n, t))(_name)
for _name in TRASH_PRISMS:
    BUILDERS[_name] = (lambda n: lambda t: _build_trash_prism(n, t))(_name)


def parse_args(argv):
    argv = argv[argv.index("--") + 1:] if "--" in argv else []
    parser = argparse.ArgumentParser(prog="blender_build_assets")
    parser.add_argument("--out", default="assets/models",
                        help="where the .blend files go")
    parser.add_argument("--textures", default=None,
                        help="where the .png textures are (default: same as --out)")
    parser.add_argument("--only", nargs="*", help="build only these assets")
    return parser.parse_args(argv)


def main():
    args = parse_args(sys.argv)
    textures = os.path.abspath(args.textures or args.out)

    names = args.only or sorted(BUILDERS)
    for name in names:
        if name not in BUILDERS:
            raise SystemExit(f"unknown asset {name!r}; known: {', '.join(sorted(BUILDERS))}")
        reset()
        BUILDERS[name](textures)
        save(args.out, name)

    print(f"[assets] built {len(names)} asset(s)")


if __name__ == "__main__":
    main()
