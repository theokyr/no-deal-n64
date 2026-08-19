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
"""

import argparse
import os
import sys

import bpy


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
    obj.scale = (obj.scale.x * factor, obj.scale.y * factor, obj.scale.z * factor)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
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


def simplify_material(obj, texture_size, out_dir, name):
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

    scaled = base_colour_node.image.copy()
    scaled.name = f"{name}_scratch"
    scaled.scale(texture_size, texture_size)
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

    return tex_path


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

    if args.keep_rig:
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
    simplify_material(body, args.texture_size, args.out_dir, args.name)

    purge_orphans()

    os.makedirs(args.out_dir, exist_ok=True)
    blend_path = os.path.abspath(os.path.join(args.out_dir, f"{args.name}.blend"))
    bpy.ops.wm.save_as_mainfile(filepath=blend_path)

    print(f"[prepare] wrote {blend_path}")
    print(f"[prepare] RESULT name={args.name} tris={final_tris} "
          f"texture={args.texture_size}x{args.texture_size}")


if __name__ == "__main__":
    main()
