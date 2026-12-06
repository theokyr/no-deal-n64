#!/usr/bin/env python3
"""Generate the 2D UI sprites that are drawn over the set.

    python3 tools/gen_ui_sprites.py --out assets

Right now that is one file: `assets/buttons.png`, the controller glyph atlas
that `src/ui/prompt.c` draws a button prompt out of. Every prompt in this game
used to be prose -- "A  OPEN     Z  BOARD" -- which is legible and is not what a
console game looks like.

Two constraints, both from the RDP:

* **64x32, and that size is a decision.** `assets/*.png` is converted by the
  Makefile with `mksprite --format AUTO`, so the format is chosen for us. The
  worst case AUTO can pick for this image is RGBA16, which at 64x32 is exactly
  4096 bytes -- the RDP's entire texture memory, and therefore still uploadable
  in one go. A 64x64 atlas would not be, and would need a Makefile rule of its
  own to force CI4.
* **Alpha is one bit.** The glyphs are drawn with `rdpq_mode_alphacompare(1)`
  and no blending, so a texel is opaque or it is gone. Everything here is drawn
  with hard edges for that reason.

The atlas is a grid of 12x12 cells, five per row. `UI_GLYPH_*` in
`src/ui/prompt.h` has to agree with the size, the stride and the order, and
says so.
"""

import argparse
import os
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_model_textures import quantise  # noqa: E402

# The atlas geometry. src/ui/prompt.h repeats these three numbers.
CELL = 12
COLUMNS = 5
WIDTH, HEIGHT = 64, 32

CLEAR = (0, 0, 0, 0)

# The controller's own colours, because that is the whole point of a glyph: a
# player recognises the blue one and the green one before they read anything.
A_DARK = (30, 52, 148, 255)
A_LIGHT = (72, 108, 224, 255)
B_DARK = (26, 108, 60, 255)
B_LIGHT = (66, 186, 106, 255)
START_DARK = (128, 32, 34, 255)
START_LIGHT = (208, 62, 58, 255)
C_YELLOW = (236, 198, 54, 255)
TRIGGER_DARK = (74, 78, 92, 255)
TRIGGER_LIGHT = (168, 174, 190, 255)
DPAD_DARK = (52, 55, 68, 255)
DPAD_LIGHT = (122, 128, 146, 255)
INK_LIGHT = (245, 246, 250, 255)
INK_DARK = (24, 26, 36, 255)

# 3x5 letters. The seven-segment shapes the case-number atlas uses need five
# pixels of width to read, and a glyph that has to sit inside a ten-pixel
# button has three -- so these are hand-set bitmaps instead.
LETTERS = {
    "A": ("010", "101", "111", "101", "101"),
    "B": ("110", "101", "110", "101", "110"),
    "Z": ("111", "001", "010", "100", "111"),
    "L": ("100", "100", "100", "100", "111"),
    "R": ("110", "101", "110", "101", "101"),
}


def draw_letter(draw, char, x, y, colour):
    for row, bits in enumerate(LETTERS[char]):
        for column, bit in enumerate(bits):
            if bit == "1":
                draw.point((x + column, y + row), fill=colour)


def face_button(draw, ox, oy, dark, light, letter, ink):
    """A round face button: a dark rim, a lit face, and a three-pixel letter.

    There is deliberately no highlight on the dome. One was drawn first, and at
    this size the only place it fits is across the top of the letter -- so the
    A came out with a bar through it and read as a different glyph entirely.
    The rim is what gives the circle its edge against a lit set; the letter is
    what carries the meaning, and it gets the whole face to itself.
    """
    draw.ellipse([ox + 0, oy + 0, ox + 11, oy + 11], fill=dark)
    draw.ellipse([ox + 1, oy + 1, ox + 10, oy + 10], fill=light)
    if letter:
        draw_letter(draw, letter, ox + 4, oy + 4, ink)


def start_button(draw, ox, oy):
    """Start is small and red on the real controller, and stays small here.

    No glyph on it: the word beside it is the label, and every mark that fits
    inside a six-pixel face reads as something else -- a bar across it makes a
    "no entry" sign.
    """
    draw.ellipse([ox + 2, oy + 2, ox + 9, oy + 9], fill=START_DARK)
    draw.ellipse([ox + 3, oy + 3, ox + 8, oy + 8], fill=START_LIGHT)


def trigger_button(draw, ox, oy, letter):
    """Z, L and R: a shoulder, wider than it is tall, with a letter on it."""
    draw.rectangle([ox + 0, oy + 2, ox + 11, oy + 9], fill=TRIGGER_DARK)
    draw.rectangle([ox + 1, oy + 3, ox + 10, oy + 8], fill=TRIGGER_LIGHT)
    draw_letter(draw, letter, ox + 4, oy + 3, INK_DARK)


def dpad(draw, ox, oy):
    draw.rectangle([ox + 4, oy + 0, ox + 7, oy + 11], fill=DPAD_DARK)
    draw.rectangle([ox + 0, oy + 4, ox + 11, oy + 7], fill=DPAD_DARK)
    draw.rectangle([ox + 5, oy + 1, ox + 6, oy + 10], fill=DPAD_LIGHT)
    draw.rectangle([ox + 1, oy + 5, ox + 10, oy + 6], fill=DPAD_LIGHT)


def c_cluster(draw, ox, oy):
    """The four C buttons, in the diamond they sit in on the controller."""
    for box in (
        [ox + 4, oy + 0, ox + 7, oy + 3],
        [ox + 4, oy + 8, ox + 7, oy + 11],
        [ox + 0, oy + 4, ox + 3, oy + 7],
        [ox + 8, oy + 4, ox + 11, oy + 7],
    ):
        draw.ellipse(box, fill=C_YELLOW)


def analog_stick(draw, ox, oy):
    draw.ellipse([ox + 0, oy + 2, ox + 11, oy + 11], fill=DPAD_DARK)
    draw.ellipse([ox + 2, oy + 0, ox + 9, oy + 7], fill=TRIGGER_LIGHT)
    draw.ellipse([ox + 4, oy + 2, ox + 7, oy + 5], fill=DPAD_LIGHT)


# In atlas order. src/ui/prompt.h's UiButton enum is this list.
GLYPHS = [
    ("a", lambda d, x, y: face_button(d, x, y, A_DARK, A_LIGHT, "A", INK_LIGHT)),
    ("b", lambda d, x, y: face_button(d, x, y, B_DARK, B_LIGHT, "B", INK_LIGHT)),
    ("start", start_button),
    ("z", lambda d, x, y: trigger_button(d, x, y, "Z")),
    ("dpad", dpad),
    ("c", c_cluster),
    ("l", lambda d, x, y: trigger_button(d, x, y, "L")),
    ("r", lambda d, x, y: trigger_button(d, x, y, "R")),
    ("stick", analog_stick),
]


def buttons():
    image = Image.new("RGBA", (WIDTH, HEIGHT), CLEAR)
    draw = ImageDraw.Draw(image)
    for index, (_, painter) in enumerate(GLYPHS):
        painter(draw, (index % COLUMNS) * CELL, (index // COLUMNS) * CELL)
    return image


BUILDERS = {"buttons": buttons}


def main():
    parser = argparse.ArgumentParser(prog="gen_ui_sprites")
    parser.add_argument("--out", default="assets", help="output directory")
    parser.add_argument("--only", nargs="*", help="only these sprite names")
    args = parser.parse_args()

    os.makedirs(args.out, exist_ok=True)
    for name in args.only or sorted(BUILDERS):
        if name not in BUILDERS:
            raise SystemExit(f"unknown sprite {name!r}; known: {', '.join(sorted(BUILDERS))}")
        path = os.path.join(args.out, name + ".png")
        quantise(BUILDERS[name]()).save(path)
        print(f"[ui] {path}")


if __name__ == "__main__":
    main()
