"""Condition a mid-poly PSX-style humanoid for the N64 and save it as a .blend.

The source characters live outside this repo (they come from another project and
each .blend is ~53 MB, mostly rig-control widgets and 1024x1024 16-bit
textures). This script imports one, throws away everything the N64 cannot use,
decimates the mesh to a triangle budget, and writes a small .blend plus a
downscaled base-colour texture into assets/models/. Those outputs are what gets
committed; the sources stay where they are.

    blender --background --factory-startup \
            --python tools/blender_prepare_humanoid.py -- \
            --source /path/to/psx_humanoid_male.glb \
            --name host --tris 320 --texture-size 64

What gets discarded, and why:
  * 27 `cs_*` rig-control widget meshes -- authoring aids, not geometry.
  * Normal and roughness maps -- the RDP has no use for either.
  * Smooth skin weights -- the N64 model pipeline accepts one bone influence per
    vertex ("rigid" skinning), so weights are collapsed to the dominant bone.

What gets added:
  * An `f3d_mat` custom property (see `tools/blender_f3d.py`), without which
    Tiny3D's converter refuses the material outright.
  * With `--poses`, a small set of named actions on the rig. The source
    characters ship with no animation data of any kind -- zero glTF animations,
    zero Blender actions -- so every frame of movement in this game has to be
    authored here or by hand afterwards.
"""

import argparse
import math
import os
import sys

import bpy
import mathutils

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import blender_costume
import blender_f3d as f3d


def parse_args(argv):
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    else:
        argv = []

    parser = argparse.ArgumentParser(prog="blender_prepare_humanoid")
    parser.add_argument("--source", required=True, help="source .glb or .blend")
    parser.add_argument("--name", required=True, help="output basename, e.g. 'host'")
    parser.add_argument("--out-dir", default="assets/models",
                        help="where to write the .blend and texture")
    parser.add_argument("--tris", type=int, default=320,
                        help="target triangle count after decimation")
    parser.add_argument("--texture-size", type=int, default=64,
                        help="square size for the base-colour texture")
    parser.add_argument("--height", type=float, default=1.8,
                        help="height in Blender units to scale the character to")
    parser.add_argument("--keep-rig", action="store_true",
                        help="keep the armature (rigid-skinned) instead of "
                             "flattening to a static pose")
    parser.add_argument("--costume", default=None,
                        help="paint the texture from the mesh instead of "
                             "downscaling the source skin (host, model)")
    parser.add_argument("--poses", action="store_true",
                        help="author the standard action set on the rig "
                             "(implies --keep-rig)")
    return parser.parse_args(argv)


def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def import_source(path):
    ext = os.path.splitext(path)[1].lower()
    if ext == ".glb" or ext == ".gltf":
        bpy.ops.import_scene.gltf(filepath=path)
    elif ext == ".blend":
        # Append every mesh object from the file.
        with bpy.data.libraries.load(path) as (src, dst):
            dst.objects = src.objects
        for obj in dst.objects:
            if obj is not None:
                bpy.context.scene.collection.objects.link(obj)
    else:
        print(f"[prepare] ERROR: unsupported source {ext!r}", file=sys.stderr)
        sys.exit(1)


def find_character_mesh():
    """The character is the mesh with the most vertices.

    The rig widgets (`cs_*`) are numerous but tiny, so 'largest mesh' picks the
    body reliably without hardcoding a name that differs between the male and
    female source files.
    """
    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    if not meshes:
        print("[prepare] ERROR: no mesh objects in source", file=sys.stderr)
        sys.exit(1)
    meshes.sort(key=lambda o: len(o.data.vertices), reverse=True)
    return meshes[0]


def discard_everything_else(keep):
    # Names, not `is`: see the note in simplify_material.
    keep_name = keep.name
    parent_name = keep.parent.name if keep.parent else None
    for obj in list(bpy.context.scene.objects):
        if obj.name == keep_name:
            continue
        if obj.type == "ARMATURE" and obj.name == parent_name:
            continue  # decided later, by --keep-rig
        bpy.data.objects.remove(obj, do_unlink=True)


def triangle_count(obj):
    mesh = obj.data
    mesh.calc_loop_triangles()
    return len(mesh.loop_triangles)


def decimate_to(obj, target_tris):
    """Triangulate, then collapse-decimate down to the target."""
    bpy.context.view_layer.objects.active = obj

    tri = obj.modifiers.new("Triangulate", "TRIANGULATE")
    tri.min_vertices = 4
    bpy.ops.object.modifier_apply(modifier=tri.name)

    before = triangle_count(obj)
    if before <= target_tris:
        print(f"[prepare] {before} tris already within budget of {target_tris}")
        return before

    dec = obj.modifiers.new("Decimate", "DECIMATE")
    dec.decimate_type = "COLLAPSE"
    dec.ratio = target_tris / float(before)
    bpy.ops.object.modifier_apply(modifier=dec.name)

    after = triangle_count(obj)
    print(f"[prepare] decimated {before} -> {after} tris "
          f"(target {target_tris}, ratio {dec.ratio:.3f})")
    return after


def scale_to_height(obj, height):
    """Scale so the character is `height` Blender units tall.

    Tiny3D multiplies Blender units by its --base-scale (64) and stores the
    result as int16, so one unit resolves to 1/64 and the whole scene has to fit
    in +/-512 units. Roughly-metres authoring is therefore right: a 1.8 unit
    human quantises to ~2.8 cm steps, which is what the PSX-era look wants
    anyway, and leaves plenty of room for a set built around it.
    """
    dims = obj.dimensions
    tallest = max(dims.x, dims.y, dims.z)
    if tallest <= 0:
        return
    factor = height / tallest

    # Scale the armature as well when there is one. Applying a scale to the
    # mesh alone leaves the bones at the old size, and the armature modifier
    # then deforms the mesh by the ratio between them -- which is invisible
    # here (the source is already close to 1.8 units) and catastrophic for any
    # source that is not.
    targets = [obj]
    if obj.parent is not None and obj.parent.type == "ARMATURE":
        targets.append(obj.parent)

    bpy.ops.object.select_all(action="DESELECT")
    for target in targets:
        target.scale = tuple(component * factor for component in target.scale)
        target.select_set(True)
    bpy.context.view_layer.objects.active = targets[-1]
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    bpy.ops.object.select_all(action="DESELECT")
    print(f"[prepare] scaled by {factor:.4f} to {height} units tall")


def make_rigid_weights(obj):
    """Keep only the single strongest bone influence per vertex."""
    if not obj.vertex_groups:
        return
    for vert in obj.data.vertices:
        if len(vert.groups) <= 1:
            continue
        strongest = max(vert.groups, key=lambda g: g.weight)
        for group in list(vert.groups):
            vg = obj.vertex_groups[group.group]
            if group.group == strongest.group:
                vg.add([vert.index], 1.0, "REPLACE")
            else:
                vg.remove([vert.index])
    print("[prepare] collapsed skin weights to one influence per vertex")


def simplify_material(obj, texture_size, out_dir, name, costume=None):
    """Reduce to a single base-colour texture, downscaled and saved as PNG.

    The downscaled image is assigned back to the material, and every other
    texture is deleted. Without the reassignment the glTF keeps pointing at the
    1024x1024 original and the asset tools happily convert that instead.
    """
    base_colour_node = None
    material = None
    for slot in obj.material_slots:
        mat = slot.material
        if not mat or not mat.use_nodes:
            continue
        for node in mat.node_tree.nodes:
            if node.type != "TEX_IMAGE" or node.image is None:
                continue
            label = (node.image.name or "").lower()
            # Normal/roughness/metallic maps are unusable on the RDP.
            if "normal" in label or "rough" in label or "metal" in label:
                continue
            base_colour_node = node
            material = mat
            break
        if base_colour_node:
            break

    if base_colour_node is None:
        print("[prepare] WARNING: no base-colour texture found", file=sys.stderr)
        return None

    os.makedirs(out_dir, exist_ok=True)
    tex_path = os.path.abspath(os.path.join(out_dir, f"{name}.png"))

    if costume:
        # Paint a texture rather than resample the source. See
        # tools/blender_costume.py for why a downscaled nude base-mesh skin is
        # not usable as a character texture.
        blender_costume.bake(obj, costume, texture_size, tex_path)

    scaled = base_colour_node.image.copy()
    scaled.name = f"{name}_scratch"
    scaled.scale(texture_size, texture_size)
    if not costume:
        scaled.filepath_raw = tex_path
        scaled.file_format = "PNG"
        bpy.context.scene.render.image_settings.file_format = "PNG"
        bpy.context.scene.render.image_settings.color_depth = "8"
        scaled.save()
        print(f"[prepare] wrote {tex_path} at {texture_size}x{texture_size}")

    # Re-load the file we just wrote rather than reusing the scaled datablock.
    # image.pack() re-packs the ORIGINAL source data, not the scaled buffer, so
    # packing here would embed the 1024x1024 16-bit original and produce a 5 MB
    # .blend and a 5 MB glTF texture. Loading from disk gives us exactly the
    # downscaled 8-bit file, and leaving it unpacked keeps the .blend small --
    # the PNG sits next to the .blend and both are committed.
    bpy.data.images.remove(scaled)
    small = bpy.data.images.load(tex_path, check_existing=False)
    small.name = f"{name}_basecolor"
    # Relative path, so the .blend still resolves the texture after a clone.
    small.filepath = bpy.path.relpath(tex_path) if bpy.data.filepath else f"//{name}.png"

    # Point the material at the small texture, and strip every other texture
    # node so the exporter emits exactly one image.
    #
    # Compare by NAME, not with `is`. bpy collections return a fresh Python
    # wrapper on every access, so `node is base_colour_node` is False even for
    # the same node -- which silently deletes the node this function exists to
    # keep. The same applies to the image loop below.
    keep_node_name = base_colour_node.name
    base_colour_node.image = small
    keep_image_name = small.name

    for node in list(material.node_tree.nodes):
        if node.type == "TEX_IMAGE" and node.name != keep_node_name:
            material.node_tree.nodes.remove(node)

    # Drop the leftover 1024x1024 originals; they are why an unpurged .blend is
    # tens of megabytes.
    for image in list(bpy.data.images):
        if image.name != keep_image_name:
            bpy.data.images.remove(image)

    # The render state Tiny3D's converter reads. Without it the converter
    # hard-errors on the material; with --ignore-materials instead, the UVs
    # this function exists to preserve would all collapse to zero.
    f3d.apply(material, texture=os.path.basename(tex_path),
              texture_size=(texture_size, texture_size))

    return tex_path




# --- Poses -----------------------------------------------------------------
# The source rig uses the common humanoid bone names (Hips, Spine, Chest,
# UpperChest, Neck, Head, {Left,Right}{Shoulder,UpperArm,LowerArm,Hand}) and
# rests in a T-pose, arms straight out along X.


def world_rotation(pose_bone, steps):
    """Euler for rotating a bone about *world* axes, in bone-local space.

    Pose rotations are expressed in the bone's own rest frame, and for an arm
    that frame is rotated ninety degrees from the world -- so "lower the arm"
    is not a rotation about any one local axis and is miserable to author by
    guessing numbers. `steps` is a list of (world axis, degrees) applied in
    order; this converts the result into what Blender wants.
    """
    basis = pose_bone.bone.matrix_local.to_3x3()
    inverse = basis.inverted()
    total = mathutils.Quaternion((1.0, 0.0, 0.0, 0.0))
    for axis, degrees in steps:
        local_axis = inverse @ mathutils.Vector(axis)
        total = mathutils.Quaternion(local_axis.normalized(),
                                     math.radians(degrees)) @ total
    return total.to_euler("XYZ")


# The two source characters were rigged by different tools, so the same joint
# has two names. Poses are written against the humanoid convention and the
# other is resolved through this table; an unknown rig simply warns per bone.
BONE_ALIASES = {
    "Hips": ("root.x", "hips"),
    "Spine": ("spine_02.x", "spine_01.x", "spine"),
    "Chest": ("spine_03.x", "chest"),
    "Head": ("head.x", "head"),
    "LeftShoulder": ("shoulder.l",),
    "RightShoulder": ("shoulder.r",),
    "LeftUpperArm": ("arm_stretch.l", "upperarm.l"),
    "RightUpperArm": ("arm_stretch.r", "upperarm.r"),
    "LeftLowerArm": ("forearm_stretch.l", "lowerarm.l"),
    "RightLowerArm": ("forearm_stretch.r", "lowerarm.r"),
    "LeftHand": ("hand.l",),
    "RightHand": ("hand.r",),
}


def find_bone(armature, name):
    for candidate in (name,) + BONE_ALIASES.get(name, ()):
        pose_bone = armature.pose.bones.get(candidate)
        if pose_bone is not None:
            return pose_bone
    return None


X_AXIS = (1.0, 0.0, 0.0)
Y_AXIS = (0.0, 1.0, 0.0)
Z_AXIS = (0.0, 0.0, 1.0)

# Bringing a T-pose down to an A-pose: the arms point along opposite ends of
# X, so the same downward swing is a rotation of opposite sign for each side.
ARMS_DOWN = {
    "LeftUpperArm": [(Y_AXIS, 72.0)],
    "RightUpperArm": [(Y_AXIS, -72.0)],
    "LeftLowerArm": [(Y_AXIS, 12.0)],
    "RightLowerArm": [(Y_AXIS, -12.0)],
}

# Right arm out and slightly up, presenting the board.
PRESENT = {
    "LeftUpperArm": [(Y_AXIS, 72.0)],
    "LeftLowerArm": [(Y_AXIS, 12.0)],
    "RightUpperArm": [(Y_AXIS, -18.0), (Z_AXIS, -25.0)],
    "RightLowerArm": [(Y_AXIS, -10.0), (Z_AXIS, -20.0)],
    "Spine": [(Z_AXIS, -8.0)],
}

# Both hands in front of the chest.
CLAP_OPEN = {
    "LeftUpperArm": [(Y_AXIS, 62.0), (Z_AXIS, -50.0)],
    "RightUpperArm": [(Y_AXIS, -62.0), (Z_AXIS, 50.0)],
    "LeftLowerArm": [(Y_AXIS, 20.0), (Z_AXIS, -55.0)],
    "RightLowerArm": [(Y_AXIS, -20.0), (Z_AXIS, 55.0)],
}
CLAP_SHUT = {
    "LeftUpperArm": [(Y_AXIS, 62.0), (Z_AXIS, -68.0)],
    "RightUpperArm": [(Y_AXIS, -62.0), (Z_AXIS, 68.0)],
    "LeftLowerArm": [(Y_AXIS, 20.0), (Z_AXIS, -80.0)],
    "RightLowerArm": [(Y_AXIS, -20.0), (Z_AXIS, 80.0)],
}


# Opening a case: both hands up and forward at chest height, as if lifting a
# lid off something in front of you, then held while the case swings open.
REVEAL_REACH = {
    "LeftUpperArm": [(Y_AXIS, 40.0), (Z_AXIS, -30.0)],
    "RightUpperArm": [(Y_AXIS, -40.0), (Z_AXIS, 30.0)],
    "LeftLowerArm": [(Y_AXIS, 16.0), (Z_AXIS, -46.0)],
    "RightLowerArm": [(Y_AXIS, -16.0), (Z_AXIS, 46.0)],
    "Spine": [(X_AXIS, -6.0)],
}
REVEAL_LIFT = {
    "LeftUpperArm": [(Y_AXIS, 20.0), (Z_AXIS, -34.0)],
    "RightUpperArm": [(Y_AXIS, -20.0), (Z_AXIS, 34.0)],
    "LeftLowerArm": [(Y_AXIS, 10.0), (Z_AXIS, -30.0)],
    "RightLowerArm": [(Y_AXIS, -10.0), (Z_AXIS, 30.0)],
    "Spine": [(X_AXIS, 2.0)],
}


def key_pose(armature, pose, frame):
    for bone_name, steps in pose.items():
        pose_bone = find_bone(armature, bone_name)
        if pose_bone is None:
            print(f"[prepare] WARNING: no bone {bone_name!r} to pose",
                  file=sys.stderr)
            continue
        pose_bone.rotation_mode = "XYZ"
        pose_bone.rotation_euler = world_rotation(pose_bone, steps)
        pose_bone.keyframe_insert("rotation_euler", frame=frame)


def new_action(armature, name):
    if armature.animation_data is None:
        armature.animation_data_create()
    action = bpy.data.actions.new(name)
    # Blender frees an action as soon as it stops being the active one, and the
    # glTF exporter then finds nothing to export.
    action.use_fake_user = True
    armature.animation_data.action = action
    return action


def author_poses(armature):
    """Three actions, hard-switched rather than blended.

    Deliberately keyframe-poor: a handful of poses per character was the plan
    in docs/v2-presentation.md section 7, and it is the cheapest thing that
    still reads as a person on a CRT.
    """
    # Idle: A-pose with a slow breath, so the character is never quite still.
    new_action(armature, "Idle")
    key_pose(armature, ARMS_DOWN, 1)
    key_pose(armature, {"Spine": [(X_AXIS, -2.0)], "Head": [(X_AXIS, 2.0)]}, 1)
    key_pose(armature, ARMS_DOWN, 45)
    key_pose(armature, {"Spine": [(X_AXIS, 2.0)], "Head": [(X_AXIS, -2.0)]}, 45)
    key_pose(armature, ARMS_DOWN, 90)
    key_pose(armature, {"Spine": [(X_AXIS, -2.0)], "Head": [(X_AXIS, 2.0)]}, 90)

    # Present: swing into the gesture and hold it.
    new_action(armature, "Present")
    key_pose(armature, ARMS_DOWN, 1)
    key_pose(armature, PRESENT, 14)
    key_pose(armature, PRESENT, 40)

    # Clap: four beats, looping.
    new_action(armature, "Clap")
    for index, frame in enumerate((1, 7, 13, 19, 25)):
        key_pose(armature, CLAP_SHUT if index % 2 else CLAP_OPEN, frame)

    # Reveal: reach for the case, lift, hold. Timed against the lid's own
    # action so the hands arrive before it moves -- see build_case_reveal in
    # tools/blender_build_assets.py.
    new_action(armature, "Reveal")
    key_pose(armature, ARMS_DOWN, 1)
    key_pose(armature, REVEAL_REACH, 12)
    key_pose(armature, REVEAL_LIFT, 24)
    key_pose(armature, REVEAL_LIFT, 60)

    bpy.context.scene.frame_end = 90
    print("[prepare] authored actions: Idle, Present, Clap, Reveal")


def purge_orphans():
    """Repeatedly purge unused datablocks until the file stops shrinking."""
    for _ in range(8):
        removed = bpy.ops.outliner.orphans_purge(
            do_local_ids=True, do_linked_ids=True, do_recursive=True)
        if removed != {"FINISHED"}:
            break


def main():
    args = parse_args(sys.argv)

    if not os.path.exists(args.source):
        print(f"[prepare] ERROR: source not found: {args.source}", file=sys.stderr)
        sys.exit(1)

    reset_scene()
    import_source(args.source)

    body = find_character_mesh()
    body.name = args.name
    print(f"[prepare] character mesh: {body.name} "
          f"({len(body.data.vertices)} verts, {triangle_count(body)} tris)")

    discard_everything_else(body)

    keep_rig = args.keep_rig or args.poses
    if keep_rig:
        make_rigid_weights(body)
    else:
        # A static mesh: drop the armature modifier and the groups entirely.
        for mod in list(body.modifiers):
            if mod.type == "ARMATURE":
                body.modifiers.remove(mod)
        body.vertex_groups.clear()
        if body.parent is not None:
            body.parent = None
        for obj in list(bpy.context.scene.objects):
            if obj.type == "ARMATURE":
                bpy.data.objects.remove(obj, do_unlink=True)
        print("[prepare] dropped the rig (static mesh)")

    final_tris = decimate_to(body, args.tris)
    scale_to_height(body, args.height)
    simplify_material(body, args.texture_size, args.out_dir, args.name,
                      costume=args.costume)

    if args.poses:
        if body.parent is None or body.parent.type != "ARMATURE":
            print("[prepare] ERROR: --poses needs a rig, none survived",
                  file=sys.stderr)
            sys.exit(1)
        author_poses(body.parent)

    purge_orphans()

    os.makedirs(args.out_dir, exist_ok=True)
    blend_path = os.path.abspath(os.path.join(args.out_dir, f"{args.name}.blend"))
    bpy.ops.wm.save_as_mainfile(filepath=blend_path)

    print(f"[prepare] wrote {blend_path}")
    print(f"[prepare] RESULT name={args.name} tris={final_tris} "
          f"texture={args.texture_size}x{args.texture_size}")


if __name__ == "__main__":
    main()
