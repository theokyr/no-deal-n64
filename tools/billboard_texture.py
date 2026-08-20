#!/usr/bin/env python3
"""Turn a high-resolution billboard master into the 64x64 texture the ROM loads.

    python3 tools/billboard_texture.py \
        --master assets/models/masters/banker.png \
        --out assets/models/banker.png

or, which is the same thing:

    make billboard

A billboard's master is drawn at the shape the *television* shows, not at the
shape of the file. `banker.png` is 64x64 and its quad is 1.1 Blender units wide
and 2.0 tall, so a texel on it is 1.82 times taller than it is wide: draw a
circle on the square file and the quad hands you an egg. The master is therefore
tall -- 512 by 931 for that quad -- and everything on it is at the proportions
it will be seen at. This is the step that squashes it, and it is the only place
the stretch is applied.

Masters live in `assets/models/masters/` rather than beside the textures because
the Makefile packs every PNG in `assets/models/` into the ROM. A 512x931 image
in that directory becomes a sprite nobody asked for.

Nothing here needs Blender. Edit the master in any paint program, run this, and
build.
"""

import argparse
import os

from PIL import Image, ImageChops

# The studio's black, matching gen_model_textures.py -- these silhouettes are
# meant to look like they came off the same set as everything else.
DEFAULT_COLOUR = (16, 14, 20, 255)


MAX_COLOURS = 16


def _downsample(master, size):
    """Box-filter to `size` x `size` with the alpha carried through the colour.

    Resizing an RGBA image averages colour and alpha separately, so every texel
    on an edge is mixed with whatever RGB happens to sit under the transparent
    part of the master -- which is usually white, and which arrives as a pale
    fringe all the way round the figure. Multiplying by alpha first and dividing
    it back out afterwards averages only the colour that was actually there.
    """
    red, green, blue, alpha = master.convert("RGBA").split()
    premultiplied = Image.merge("RGBA", (ImageChops.multiply(red, alpha),
                                         ImageChops.multiply(green, alpha),
                                         ImageChops.multiply(blue, alpha),
                                         alpha))

    small = premultiplied.resize((size, size), Image.BOX)
    out = Image.new("RGBA", (size, size))
    source, target = small.load(), out.load()
    for y in range(size):
        for x in range(size):
            r, g, b, a = source[x, y]
            target[x, y] = (0, 0, 0, 0) if a == 0 else (
                min(255, r * 255 // a), min(255, g * 255 // a),
                min(255, b * 255 // a), a)
    return out


def flatten(master, size, threshold, mirror=False, colour=None):
    """Box-filter a master down to `size` x `size` and harden its alpha.

    Downsampling first and thresholding afterwards is deliberate. The RDP has no
    blending on these -- the CI4 palette is RGBA16, so a texel is opaque or it
    is gone -- and `mksprite` would make that choice for us at whatever cutoff
    it likes. Making it here, after a box filter that knows how much of each
    texel the figure actually covers, is the difference between a clean outline
    and a ragged one.

    Colour is kept and quantised to fifteen entries plus transparency, so that
    `mksprite --format CI4` has nothing left to decide and its conversion is
    lossless. Pass `colour` to throw the artwork's colour away and stamp one
    flat value instead -- which is what a bare silhouette wants, and nothing
    else does.
    """
    if mirror:
        master = master.transpose(Image.FLIP_LEFT_RIGHT)
    small = _downsample(master, size)
    alpha = small.getchannel("A").point(lambda a: 255 if a >= threshold else 0)

    if colour is not None:
        flat = Image.new("RGBA", (size, size), tuple(colour))
        flat.putalpha(alpha)
        return flat

    # Quantise the colour channels only. PIL's quantiser ignores alpha, so a
    # cutout round-trips through it with its transparent region turned into
    # whatever colour was nearest; the original alpha goes back on afterwards as
    # a hard mask. Same treatment as every texture in gen_model_textures.py.
    quantised = small.convert("RGB").quantize(colors=MAX_COLOURS - 1,
                                              method=Image.MEDIANCUT)
    out = quantised.convert("RGBA")
    out.putalpha(alpha)
    return out


def master_size(size, quad_width, quad_height, scale):
    """The master's pixel dimensions for a quad of that shape."""
    width = size * scale
    return width, round(width * quad_height / quad_width)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--master", required=True, help="the tall source PNG")
    parser.add_argument("--out", required=True, help="the 64x64 texture")
    parser.add_argument("--size", type=int, default=64)
    parser.add_argument("--threshold", type=int, default=110,
                        help="alpha at which a texel becomes opaque")
    parser.add_argument("--flat", action="store_true",
                        help="discard the master's colour and stamp --colour "
                             "instead; for a bare silhouette, nothing else")
    parser.add_argument("--colour", default="16,14,20,255")
    parser.add_argument("--mirror", action="store_true")
    parser.add_argument("--quad", default="1.1x2.0",
                        help="the billboard's width x height in Blender units")
    args = parser.parse_args()

    master = Image.open(args.master)
    quad_w, quad_h = (float(v) for v in args.quad.lower().split("x"))
    expected = round(master.width * quad_h / quad_w)
    if abs(master.height - expected) > 2:
        print(f"[billboard] WARNING: {os.path.basename(args.master)} is "
              f"{master.width}x{master.height}, but a {args.quad} quad wants "
              f"{master.width}x{expected}. It will be squashed to fit, and "
              f"whatever is drawn on it will not come out the shape it looks.")

    colour = [int(c) for c in args.colour.split(",")] if args.flat else None
    flat = flatten(master, args.size, args.threshold, args.mirror, colour)
    flat.save(args.out)
    covered = flat.getchannel("A").histogram()[255]
    print(f"    [BILLBOARD] {args.out}  {covered} of {args.size ** 2} texels")


if __name__ == "__main__":
    main()
