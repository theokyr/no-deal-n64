"""Paint a character texture from the mesh itself, inside Blender.

The source humanoids are nude base meshes with a 1024x1024 flesh-tone skin.
Downscaled to the 64x64 the RDP can hold, that is one uniform peach rectangle:
technically a working texture, and useless -- a game-show host has to read as a
man in a suit at fifty pixels tall, and no amount of resampling gets clothing
out of a texture that never had any.

So this paints one instead. For every triangle of the mesh it takes the
position in space, decides what part of a dressed person is there, and fills
the triangle's own UV footprint with that colour. The result lines up with
whatever UV layout the source came with, because it *is* that layout -- no
unwrapping, no guessing where the sleeves are in texture space.

It is deliberately blunt: flat regions with hard edges, which is what survives
a 64x64 CI4 texture and a CRT anyway. An artist replacing this only has to
overwrite the PNG.

Pure Python and Blender's own image API: Blender ships no PIL, and 64x64 is
four thousand pixels, so a hand-written triangle rasteriser costs nothing.
"""

import os

import bpy

# Colours are 0-255 sRGB, converted on the way into Blender's float buffer.
SKIN = (214, 158, 124)
SKIN_DARK = (186, 130, 100)

COSTUMES = {
    # The host: charcoal suit, white shirt, red tie. The tie is the only thing
    # in the palette that exists purely to be recognisable at a distance.
    "host": {
        "hair": (52, 38, 30),
        "head": SKIN,
        "collar": (232, 232, 238),
        "tie": (176, 44, 44),
        "torso": (48, 46, 62),
        "arm": (48, 46, 62),
        "hand": SKIN,
        "legs": (38, 36, 50),
        "shoes": (22, 20, 26),
    },
    # A show model: red dress, bare arms.
    "model": {
        "hair": (40, 28, 22),
        "head": SKIN,
        "collar": (188, 44, 60),
        "tie": (188, 44, 60),
        "torso": (188, 44, 60),
        "arm": SKIN_DARK,
        "hand": SKIN,
        "legs": (196, 60, 74),
        "shoes": (28, 24, 30),
    },
}


def classify(position, height):
    """Which part of a dressed person is at this point.

    `position` is in the mesh's own space with the feet at z = 0, and the
    character is in a T-pose, so |x| separates arm from torso cleanly and z
    does everything else.
    """
    x, y, z = position
    t = z / height if height > 0 else 0.0

    if abs(x) > 0.30 * height / 1.8:
        # Out along the arms.
        return "hand" if abs(x) > 0.55 * height / 1.8 else "arm"

    if t > 0.93:
        return "hair"
    if t > 0.86:
        return "head"
    if t > 0.80:
        return "collar"
    if t > 0.62:
        # The tie: a narrow strip down the front of the chest. y is negative
        # towards the character's front.
        return "tie" if (y < 0.0 and abs(x) < 0.035 * height / 1.8) else "torso"
    if t > 0.06:
        return "legs"
    return "shoes"


def _fill_triangle(pixels, size, uvs, colour):
    """Rasterise one UV triangle. Half-open, no anti-aliasing, no z."""
    points = [(u * size, v * size) for u, v in uvs]
    min_x = max(0, int(min(p[0] for p in points)) - 1)
    max_x = min(size - 1, int(max(p[0] for p in points)) + 1)
    min_y = max(0, int(min(p[1] for p in points)) - 1)
    max_y = min(size - 1, int(max(p[1] for p in points)) + 1)

    (x0, y0), (x1, y1), (x2, y2) = points
    area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
    if abs(area) < 1e-9:
        return

    for py in range(min_y, max_y + 1):
        for px in range(min_x, max_x + 1):
            cx, cy = px + 0.5, py + 0.5
            w0 = ((x1 - x0) * (cy - y0) - (cx - x0) * (y1 - y0)) / area
            w1 = ((cx - x0) * (y2 - y0) - (x2 - x0) * (cy - y0)) / area
            # A one-pixel outward tolerance: the alternative is hairline seams
            # between triangles, which at 64x64 are a quarter of a limb wide.
            if w0 < -0.35 or w1 < -0.35 or (w0 + w1) > 1.35:
                continue
            pixels[py * size + px] = colour


def _dilate(pixels, size, passes=2):
    """Bleed colour into unpainted texels.

    The RDP samples with a half-texel offset and mipless point filtering, and
    an unpainted texel next to a limb shows up as a hole in it. Growing the
    painted area outwards is cheaper and more reliable than trying to make the
    rasteriser watertight.
    """
    for _ in range(passes):
        changed = []
        for y in range(size):
            for x in range(size):
                if pixels[y * size + x] is not None:
                    continue
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = x + dx, y + dy
                    if 0 <= nx < size and 0 <= ny < size:
                        neighbour = pixels[ny * size + nx]
                        if neighbour is not None:
                            changed.append((y * size + x, neighbour))
                            break
        if not changed:
            break
        for index, colour in changed:
            pixels[index] = colour


def bake(obj, costume_name, size, out_path):
    """Paint `obj`'s texture and write it to `out_path`."""
    costume = COSTUMES.get(costume_name)
    if costume is None:
        raise SystemExit(f"unknown costume {costume_name!r}; "
                         f"known: {', '.join(sorted(COSTUMES))}")

    mesh = obj.data
    mesh.calc_loop_triangles()
    uv_layer = mesh.uv_layers.active
    if uv_layer is None:
        raise SystemExit("mesh has no UV layer to paint into")

    height = obj.dimensions.z
    pixels = [None] * (size * size)

    for triangle in mesh.loop_triangles:
        centroid = [0.0, 0.0, 0.0]
        for vertex_index in triangle.vertices:
            co = mesh.vertices[vertex_index].co
            centroid[0] += co.x / 3.0
            centroid[1] += co.y / 3.0
            centroid[2] += co.z / 3.0
        colour = costume[classify(centroid, height)]
        uvs = [tuple(uv_layer.data[loop].uv) for loop in triangle.loops]
        _fill_triangle(pixels, size, uvs, colour)

    _dilate(pixels, size)

    image = bpy.data.images.new(f"{costume_name}_baked", size, size, alpha=False)
    flat = []
    for index in range(size * size):
        colour = pixels[index] or (0, 0, 0)
        flat.extend([colour[0] / 255.0, colour[1] / 255.0, colour[2] / 255.0, 1.0])
    image.pixels[:] = flat

    image.filepath_raw = out_path
    image.file_format = "PNG"
    # Blender writes float buffers through the scene's colour management, and
    # the default view transform would lift every one of these colours. The
    # texture is already sRGB bytes; keep it that way.
    scene = bpy.context.scene
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_depth = "8"
    scene.view_settings.view_transform = "Standard"
    image.save()
    print(f"[costume] painted {out_path} ({costume_name}, {size}x{size})")
    return image
