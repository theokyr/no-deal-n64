"""Export a .blend to glTF for Tiny3D's gltf_to_t3d importer.

Run headless, once per source file:

    blender --background <file.blend> --factory-startup \
            --python tools/blender_export_gltf.py -- --out build/gltf

Everything here exists because of a constraint on the N64 side; see the
comments. The settings are not stylistic preferences and changing them tends to
produce a model that converts "successfully" and renders as garbage.

We export .glb (one file) but deliberately leave the textures out of it. The
converter reads each material's `f3d_mat` custom property (written by
`tools/blender_f3d.py`), finds the PNG it names next to the .glb on disk, and
records a `rom:/<name>.sprite` path that Tiny3D resolves at load time. So the
image never needs to travel inside the .glb, and embedding it would roughly
double the size of every committed build input for nothing.

A material without `f3d_mat` is a hard error in the converter, not a warning,
so this script checks for it up front where the message can name the material.
"""

import argparse
import os
import sys

import bpy

# Tiny3D stores vertex positions as int16 after multiplying by its --base-scale
# (default 64; see structs.h, `int16_t pos[3]; // 16.0 fixed point`). So usable
# coordinates are +/-32767/64 = +/-512 Blender units, at a resolution of 1/64 of
# a unit. A model authored at world scale converts without complaint and then
# renders as noise, which is the easiest way to lose an afternoon; a model
# authored tiny snaps visibly to the grid. Both are checked below.
T3D_BASE_SCALE = 64.0
POSITION_LIMIT = 32767.0 / T3D_BASE_SCALE
POSITION_RESOLUTION = 1.0 / T3D_BASE_SCALE


def parse_args(argv):
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    else:
        argv = []

    parser = argparse.ArgumentParser(prog="blender_export_gltf")
    parser.add_argument("--out", required=True, help="output directory")
    parser.add_argument("--name", default=None,
                        help="output basename (defaults to the .blend name)")
    parser.add_argument("--collection", default=None,
                        help="export only objects in this collection")
    parser.add_argument("--no-check", action="store_true",
                        help="skip the coordinate-range check")
    parser.add_argument("--format", choices=("glb", "separate"), default="glb",
                        help="glb (default, one file) or separate .gltf/.bin/.png")
    return parser.parse_args(argv)


def check_position_range():
    """Warn loudly if any vertex is outside the representable range."""
    worst = 0.0
    for obj in bpy.context.scene.objects:
        if obj.type != "MESH" or not obj.visible_get():
            continue
        # Bounding box in world space is enough; we only need the magnitude.
        for corner in obj.bound_box:
            world = obj.matrix_world @ type(obj.location)(corner)
            worst = max(worst, abs(world.x), abs(world.y), abs(world.z))

    print(f"[export] furthest vertex from origin: {worst:.3f} units")
    if worst > POSITION_LIMIT:
        print(f"[export] ERROR: geometry exceeds +/-{POSITION_LIMIT} units and "
              f"will be mangled by position quantisation. Scale the scene down.",
              file=sys.stderr)
        return False
    if worst < POSITION_RESOLUTION * 8:
        print(f"[export] WARNING: geometry is tiny ({worst:.3f} units). With a "
              f"{POSITION_RESOLUTION} unit grid this will visibly snap; scale up.",
              file=sys.stderr)
    return True


def check_materials():
    """Every material in the export must carry `f3d_mat`.

    The converter's own diagnostic for a missing one is a C++ exception with no
    material name in it, which is a poor way to find out that a newly added
    object still has Blender's default grey.
    """
    missing = []
    for obj in bpy.context.scene.objects:
        if obj.type != "MESH":
            continue
        if not obj.data.materials:
            missing.append(f"{obj.name} (no material at all)")
            continue
        for material in obj.data.materials:
            if material is None:
                missing.append(f"{obj.name} (empty material slot)")
            elif "f3d_mat" not in material:
                missing.append(f"{obj.name} -> {material.name}")

    if missing:
        print("[export] ERROR: these materials have no f3d_mat custom property:",
              file=sys.stderr)
        for entry in missing:
            print(f"[export]   {entry}", file=sys.stderr)
        print("[export] Add one with tools/blender_f3d.py, or see docs/authoring.md.",
              file=sys.stderr)
        return False
    return True


def select_collection(name):
    bpy.ops.object.select_all(action="DESELECT")
    collection = bpy.data.collections.get(name)
    if collection is None:
        print(f"[export] ERROR: no collection named {name!r}", file=sys.stderr)
        return False
    for obj in collection.all_objects:
        obj.select_set(True)
    return True


def main():
    args = parse_args(sys.argv)

    blend_path = bpy.data.filepath
    name = args.name or os.path.splitext(os.path.basename(blend_path))[0]
    os.makedirs(args.out, exist_ok=True)
    extension = ".glb" if args.format == "glb" else ".gltf"
    out_path = os.path.join(args.out, name + extension)

    if not args.no_check:
        if not check_position_range():
            sys.exit(1)
        if not check_materials():
            sys.exit(1)

    use_selection = False
    if args.collection:
        if not select_collection(args.collection):
            sys.exit(1)
        use_selection = True

    bpy.ops.export_scene.gltf(
        filepath=out_path,
        export_format="GLB" if args.format == "glb" else "GLTF_SEPARATE",
        # Textures are read from the PNG beside the .glb, not from inside it.
        export_image_format="NONE",
        # The N64 tools expect Y up.
        export_yup=True,
        # Bake modifiers (Triangulate, Decimate) into the exported mesh.
        export_apply=True,
        # Rigid skinning only: one bone influence per vertex. More than one
        # weight above 0.1 is a hard error in mkmodel.
        export_skins=True,
        export_influence_nb=1,
        # Dropped by the converters, so do not waste file size on them.
        export_tangents=False,
        export_morph=False,
        # How the f3d_mat render state travels. Non-negotiable: without it the
        # converter has no material data and refuses the file.
        export_extras=True,
        export_cameras=False,
        export_lights=False,
        # Sample animation rather than exporting raw f-curves, so the converter
        # sees plain keyframes.
        export_force_sampling=True,
        export_animation_mode="ACTIONS",
        use_selection=use_selection,
    )

    print(f"[export] wrote {out_path}")


if __name__ == "__main__":
    main()
