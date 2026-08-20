#!/usr/bin/env python3
"""Generate the placeholder base-colour textures for every 3D asset.

These are deliberately crude: flat blocks of colour, a couple of highlights,
and legible shapes at 64x64. They exist so the whole pipeline -- Blender ->
glTF -> .t3dm -> ROM -- can be exercised and looked at before an artist gets
involved. Replacing one is a matter of overwriting the PNG and running
`make assets`; nothing else knows or cares what is inside it.

    python3 tools/gen_model_textures.py --out assets/models

Two constraints shape all of them:

* **16 colours, 64x64.** Model textures are converted with `mksprite --format
  CI4`, which is 4 bits per texel: 64x64 is 2 KB, exactly half of the RDP's
  texture memory, and the palette costs another 2 KB. Anything larger does not
  fit alongside a second texture. Every image here is quantised to 16 colours
  before it is written so that conversion is lossless.
* **Alpha is one bit.** The CI4 palette is stored as RGBA16, so a texel is
  either opaque or invisible. Billboards are drawn with the RDP's alpha-compare
  (a "cutout" material), never with blending, so there is nothing in between.
"""

import argparse
import math
import os

from PIL import Image, ImageDraw

SIZE = 64
MAX_COLOURS = 16

# One studio palette, so every asset looks like it came from the same set.
BLACK = (16, 14, 20, 255)
NAVY = (28, 30, 66, 255)
BLUE = (54, 62, 128, 255)
CYAN = (96, 176, 220, 255)
WHITE = (238, 240, 248, 255)
GREY = (128, 130, 142, 255)
DARKGREY = (72, 74, 86, 255)
SILVER = (176, 180, 194, 255)
GOLD = (226, 180, 62, 255)
AMBER = (168, 118, 30, 255)
RED = (196, 52, 52, 255)
DARKRED = (120, 28, 32, 255)
GREEN = (58, 158, 78, 255)
DARKGREEN = (30, 96, 52, 255)
BROWN = (110, 74, 44, 255)
DARKBROWN = (72, 46, 26, 255)
CLEAR = (0, 0, 0, 0)


def new_image(background=BLACK):
    return Image.new("RGBA", (SIZE, SIZE), background)


def quantise(image):
    """Reduce to 16 colours while keeping fully transparent texels transparent.

    PIL's quantiser ignores alpha, so a cutout texture round-trips through it
    with its transparent region turned into whatever colour was nearest. We
    therefore quantise the colour channels only and re-apply the original alpha
    as a hard mask afterwards.
    """
    alpha = image.getchannel("A").point(lambda a: 255 if a >= 128 else 0)
    rgb = image.convert("RGB").quantize(colors=MAX_COLOURS - 1, method=Image.MEDIANCUT)
    out = rgb.convert("RGBA")
    out.putalpha(alpha)
    return out


def save(image, out_dir, name):
    path = os.path.join(out_dir, name + ".png")
    quantise(image).save(path)
    print(f"[textures] {path}")
    return path


# --- Tiny bitmap digits ----------------------------------------------------
# Case numbers are baked into a texture atlas rather than drawn with a font,
# so we need glyphs that survive being 5 pixels wide. A seven-segment layout is
# the only thing that reliably does: PIL's default font is 6x11 and turns to
# mush at this size, and shipping a TTF here would mean a second font in the
# repo purely for one texture.
#
# Segments, in a 5x9 cell: top, top-left, top-right, middle, bottom-left,
# bottom-right, bottom.
_SEGMENTS = {
    "0": "1110111", "1": "0010010", "2": "1011101", "3": "1011011",
    "4": "0111010", "5": "1101011", "6": "1101111", "7": "1010010",
    "8": "1111111", "9": "1111011",
}
DIGIT_W, DIGIT_H = 5, 9


def draw_digit(draw, char, x, y, colour):
    segments = _SEGMENTS[char]
    x1, y1 = x + DIGIT_W - 1, y + DIGIT_H - 1
    ym = y + DIGIT_H // 2
    if segments[0] == "1": draw.line([(x, y), (x1, y)], fill=colour)
    if segments[1] == "1": draw.line([(x, y), (x, ym)], fill=colour)
    if segments[2] == "1": draw.line([(x1, y), (x1, ym)], fill=colour)
    if segments[3] == "1": draw.line([(x, ym), (x1, ym)], fill=colour)
    if segments[4] == "1": draw.line([(x, ym), (x, y1)], fill=colour)
    if segments[5] == "1": draw.line([(x1, ym), (x1, y1)], fill=colour)
    if segments[6] == "1": draw.line([(x, y1), (x1, y1)], fill=colour)


# The number plate. Dark enough to carry a one-pixel stroke against the light
# grey of a case, warm enough not to read as a hole in it.
BURST_INNER = (255, 236, 150, 255)
BURST_OUTER = (255, 176, 40, 255)

NUMBER_PLATE = (26, 30, 54, 255)
NUMBER_INK = (255, 214, 92, 255)

# The atlas geometry. `src/scene/scene.h` has to agree with these three numbers
# and says so; they are what turns a case number into a tile window.
NUM_CELL_W, NUM_CELL_H = 12, 10
NUM_COLUMNS = 5


def case_numbers():
    """1..26 pre-rendered into a 5x6 grid of 12x10 cells.

    One texture and one tile-window change per case, instead of 26 textures or
    26 sets of UVs. See docs/v2-presentation.md section 6.

    Each cell is a filled dark plate with the number on it, not bare glyphs on
    transparency. White seven-segment strokes one pixel wide, drawn straight
    onto the light grey of the case, are close to invisible even in a close-up
    -- the number reads as a smudge rather than as a number. A plate also makes
    bilinear filtering harmless: neighbouring cells bleed the same dark colour
    across a cell edge instead of bleeding a neighbour's digits.
    """
    image = new_image(CLEAR)
    draw = ImageDraw.Draw(image)
    for number in range(1, 27):
        index = number - 1
        cx = (index % NUM_COLUMNS) * NUM_CELL_W
        cy = (index // NUM_COLUMNS) * NUM_CELL_H
        draw.rectangle([cx, cy, cx + NUM_CELL_W - 1, cy + NUM_CELL_H - 1],
                       fill=NUMBER_PLATE)
        text = str(number)
        if len(text) == 1:
            draw_digit(draw, text, cx + 4, cy + 1, NUMBER_INK)
        else:
            draw_digit(draw, text[0], cx + 1, cy + 1, NUMBER_INK)
            draw_digit(draw, text[1], cx + 7, cy + 1, NUMBER_INK)
    return image


def popburst():
    """A radial starburst: the flash behind a revealed prize.

    Drawn as spokes from the centre rather than as a filled shape, so that
    scaling it up in C makes it read as a burst expanding rather than as a
    blob getting bigger. The alpha is one bit -- there is no blending on the
    RDP without sorting triangles, which we do not do -- so it is built out of
    hard edges on purpose.
    """
    image = new_image(CLEAR)
    draw = ImageDraw.Draw(image)
    centre = 32.0
    spokes = 16
    for i in range(spokes):
        angle = (2.0 * math.pi * i) / spokes
        # Alternating long and short spokes, which is what stops a sixteen-arm
        # star from reading as a circle.
        length = 30.0 if i % 2 == 0 else 19.0
        width = 4.5 if i % 2 == 0 else 2.5
        dx, dy = math.cos(angle), math.sin(angle)
        # A triangle per spoke: wide at the hub, a point at the tip.
        draw.polygon(
            [
                (centre + dx * length, centre + dy * length),
                (centre - dy * width, centre + dx * width),
                (centre + dy * width, centre - dx * width),
            ],
            fill=BURST_OUTER,
        )
    draw.ellipse([centre - 9, centre - 9, centre + 9, centre + 9], fill=BURST_INNER)
    draw.ellipse([centre - 5, centre - 5, centre + 5, centre + 5], fill=WHITE)
    return image


# The value board's atlas. Two columns of 31x5, twelve rows: twenty-three cells
# used of twenty-four, and the spare one at the bottom right is where the quad's
# UVs are authored. That is not an accident -- a tile window can only move
# *backwards* through a texture, so the anchor has to be the cell with the
# largest offsets in both axes, not the last one in reading order.
#
# `SCENE_VALUE_*` in src/scene/scene.h is the other half of this and has to
# agree with all five numbers.
VALUE_CELL_W, VALUE_CELL_H = 31, 5
VALUE_COLUMNS = 2
VALUE_ANCHOR_X, VALUE_ANCHOR_Y = 31, 55

# 3x5 glyphs for the two letters seven segments cannot make. The board says
# $750K, and a K drawn as a digit is worse than no board at all.
_LETTERS = {
    "K": ((1, 0, 1), (1, 1, 0), (1, 1, 0), (1, 0, 1), (1, 0, 1)),
    "M": ((1, 1, 1), (1, 1, 1), (1, 0, 1), (1, 0, 1), (1, 0, 1)),
    "-": ((0, 0, 0), (0, 0, 0), (1, 1, 1), (0, 0, 0), (0, 0, 0)),
}

# The dollar sign is drawn rather than segmented, because it is the one glyph
# on the board a player has to recognise instantly and a seven-segment "S" with
# a line through it does not read as money.
_DOLLAR = ((0, 1, 0), (1, 1, 1), (0, 1, 0), (1, 1, 1), (0, 1, 0))


def _draw_bitmap(draw, rows, x, y, colour):
    for dy, row in enumerate(rows):
        for dx, on in enumerate(row):
            if on:
                draw.point((x + dx, y + dy), fill=colour)


# Seven-segment digits at 3x5, the size the value cells have room for. The case
# numbers use a taller 5x9 version of the same idea.
_SMALL_SEGMENTS = {
    "0": ((1, 1, 1), (1, 0, 1), (1, 0, 1), (1, 0, 1), (1, 1, 1)),
    "1": ((0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1)),
    "2": ((1, 1, 1), (0, 0, 1), (1, 1, 1), (1, 0, 0), (1, 1, 1)),
    "3": ((1, 1, 1), (0, 0, 1), (1, 1, 1), (0, 0, 1), (1, 1, 1)),
    "4": ((1, 0, 1), (1, 0, 1), (1, 1, 1), (0, 0, 1), (0, 0, 1)),
    "5": ((1, 1, 1), (1, 0, 0), (1, 1, 1), (0, 0, 1), (1, 1, 1)),
    "6": ((1, 1, 1), (1, 0, 0), (1, 1, 1), (1, 0, 1), (1, 1, 1)),
    "7": ((1, 1, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1)),
    "8": ((1, 1, 1), (1, 0, 1), (1, 1, 1), (1, 0, 1), (1, 1, 1)),
    "9": ((1, 1, 1), (1, 0, 1), (1, 1, 1), (0, 0, 1), (1, 1, 1)),
}


def _value_text(value):
    """The same abbreviation money_format_short produces, without the $$."""
    if value == 0:
        return "---"
    if value >= 1000000 and value % 1000000 == 0:
        return f"${value // 1000000}M"
    if value >= 1000 and value % 1000 == 0:
        return f"${value // 1000}K"
    return f"${value}"


# The prize ladder, ascending, plus the junk entry. Must match `prizes` in
# src/logic/nodeal.c; nodeal_prize_ladder sorts the same set at runtime.
VALUE_LADDER = [0] + sorted([
    1, 5, 10, 50, 100, 200, 500, 750, 1000, 5000, 10000,
    25000, 50000, 75000, 100000, 200000, 300000, 400000,
    500000, 750000, 1000000, 1337])


def valuenums():
    """Every amount on the board, pre-rendered one per cell.

    Legibility is explicitly not the goal here -- these are four texels tall on
    screen. What matters is that the board carries the real numbers rather than
    a texture of fake ones, so that a player who leans in sees the amounts they
    are actually playing for, and that the width of an entry tells them the
    order of magnitude from across the room.
    """
    image = new_image(CLEAR)
    draw = ImageDraw.Draw(image)

    for index, value in enumerate(VALUE_LADDER):
        cx = (index % VALUE_COLUMNS) * VALUE_CELL_W
        cy = (index // VALUE_COLUMNS) * VALUE_CELL_H
        text = _value_text(value)

        # Right-aligned, the way a column of money is read.
        width = len(text) * 4 - 1
        x = cx + VALUE_CELL_W - 2 - width
        for char in text:
            if char == "$":
                _draw_bitmap(draw, _DOLLAR, x, cy, WHITE)
            elif char in _LETTERS:
                _draw_bitmap(draw, _LETTERS[char], x, cy, WHITE)
            else:
                _draw_bitmap(draw, _SMALL_SEGMENTS[char], x, cy, WHITE)
            x += 4

    return image


# --- Sets ------------------------------------------------------------------

# The studio's own tones, kept out of the shared palette above because they
# only ever appear on the two surfaces that make up the room.
FLOOR_DARK = (18, 20, 46, 255)
FLOOR_MID = (34, 40, 84, 255)
FLOOR_POOL = (58, 70, 132, 255)
FLOOR_HOT = (86, 102, 168, 255)
FLOOR_GRID = (26, 30, 62, 255)

CROWD_BACK = (38, 41, 70, 255)
CROWD_MID = (62, 67, 104, 255)
CROWD_FRONT = (100, 107, 146, 255)
CROWD_STEP = (14, 15, 34, 255)
BEAM = (40, 46, 92, 255)
FASCIA = (30, 36, 76, 255)


def studio_floor():
    """A lit stage floor: one pool of light in the middle, dark at the edges.

    The floor quad is twelve units across and this texture covers it once, so
    the middle of the image is the middle of the room and the rings really do
    read as a pool rather than as a pattern. The grid is what tells you the
    camera is moving; it is drawn *under* the light so that it fades out into
    the dark corners the way a painted floor does, rather than sitting on top
    of everything at one contrast like graph paper.
    """
    image = new_image(FLOOR_DARK)
    draw = ImageDraw.Draw(image)

    # Four rings rather than a gradient. Sixteen colours is the whole budget
    # and a dithered ramp quantises into bands anyway, so the bands are drawn
    # deliberately and spaced so the steps land where the falloff is steep.
    for radius, colour in ((31, FLOOR_MID), (23, FLOOR_POOL), (13, FLOOR_HOT)):
        draw.ellipse([32 - radius, 32 - radius, 32 + radius - 1, 32 + radius - 1],
                     fill=colour)

    # The grid, drawn last but only in the dark half: inside the hot centre it
    # would be a lit floor with lines painted on it, which is a warehouse.
    for i in range(0, SIZE, 16):
        draw.line([(i, 0), (i, SIZE)], fill=FLOOR_GRID)
        draw.line([(0, i), (SIZE, i)], fill=FLOOR_GRID)
    draw.ellipse([32 - 13, 32 - 13, 32 + 12, 32 + 12], fill=FLOOR_HOT)
    draw.ellipse([32 - 6, 32 - 6, 32 + 5, 32 + 5], fill=(104, 122, 190, 255))
    return image


# The wall tiles four times across each wall (WALL_REPEATS in
# tools/blender_build_assets.py), so every horizontal feature has to be
# periodic over the sixty-four pixels of this image. That is why the audience
# pitch is eight and not nine: a pitch that does not divide 64 leaves one gap
# of the wrong width at every seam, four times across the back wall, and it is
# the only defect in the picture that a player will find by looking at it
# twice. The rows are staggered by half a pitch instead, which is what puts a
# head behind every gap and is how real seating is laid out anyway.
CROWD_PITCH = 8


def _crowd_row(draw, base, headRadius, shoulders, colour):
    """One tier of head-and-shoulder silhouettes, drawn across the seam.

    Positions run from one pitch before the left edge to one past the right,
    so the half figure at one edge completes the half at the other. Alternate
    people are a pixel smaller and sit a pixel lower, which is the difference
    between a crowd and a comb -- and it stays periodic, because two pitches
    is sixteen and sixteen divides sixty-four.
    """
    for index, x in enumerate(range(-CROWD_PITCH * 2, SIZE + CROWD_PITCH * 2,
                                    CROWD_PITCH)):
        odd = index % 2
        half = (shoulders - odd) // 2
        top = base + odd
        radius = headRadius - odd
        # Shoulders first, and deep: the row in front is drawn after this one
        # and covers the bottom of it, which is what makes a rake read as a
        # rake rather than as three rows of the same thing.
        draw.rectangle([x - half, top, x + half, base + 8], fill=colour)
        draw.ellipse([x - radius, top - radius * 2, x + radius, top], fill=colour)


def studio_wall():
    """Back and side walls: a lighting rig, a raked audience, a lit fascia.

    **Only the top third of this image is ever seen from the working camera**,
    and that is the whole layout. The cases stand 2.34 units up a 4.5 unit
    wall, but the wall is two units further from the camera than the board is,
    so perspective puts the case tops at about row 22 of this texture rather
    than at the row the arithmetic on heights alone suggests. Everything below
    that is behind the board.

    The first version of this was drawn from the heights and put the audience
    at rows 8 to 35 -- which lands it *behind the cases*, exactly where the
    three rows of grey ellipses it replaced were. The number that matters was
    measured off a frame instead: rows 1 and 36 of the texture land at screen
    rows 32 and 95, so a texture row is about 1.8 screen rows and row 22 is the
    top of the board.

    So the lamps, the crowd and the rail all live in the first twenty-seven
    rows, and the rest is dark wall that costs nothing because nobody sees it.

    The lamps' beams are drawn *before* the crowd. There is no alpha blending
    on this machine without sorting triangles, so a beam over a head is a
    triangle painted over a head; drawn first, the crowd stands in front of the
    light, which is also what it does in a television studio.
    """
    image = new_image(NAVY)
    draw = ImageDraw.Draw(image)

    # --- Below the fascia: the part the case grid stands in front of. --------
    draw.rectangle([0, 32, 63, 63], fill=(20, 22, 50, 255))
    for x in range(0, SIZE, CROWD_PITCH * 2):
        draw.rectangle([x + 6, 34, x + 9, 62], fill=(30, 36, 78, 255))

    # --- The truss and what hangs off it. -----------------------------------
    draw.rectangle([0, 0, 63, 6], fill=BLACK)
    draw.rectangle([0, 0, 63, 1], fill=DARKGREY)

    # --- The audience: three tiers, front lightest, front drawn last. -------
    #
    # The dark band goes down first. The wall's own navy is close enough to the
    # back row's tone that without it the gaps between people disappear and
    # three tiers read as one soft mass: a silhouette needs something to be
    # silhouetted against.
    draw.rectangle([0, 6, 63, 27], fill=CROWD_STEP)

    # Beams, fanning down out of each housing and stopping in the crowd. Every
    # sixteen pixels, which divides 64 and therefore tiles.
    for x in range(0, SIZE, 16):
        draw.polygon([(x + 6, 6), (x + 1, 20), (x + 13, 20)], fill=BEAM)
    _crowd_row(draw, 12, 2, 7, CROWD_BACK)
    _crowd_row(draw, 17, 2, 8, CROWD_MID)
    _crowd_row(draw, 22, 3, 9, CROWD_FRONT)

    # --- The fascia: a rail in front of the front row, with a lit strip. ----
    draw.rectangle([0, 27, 63, 32], fill=FASCIA)
    draw.rectangle([0, 28, 63, 30], fill=CYAN)
    for x in range(0, SIZE, 16):
        draw.rectangle([x + 2, 31, x + 5, 31], fill=GOLD)

    # --- The housings, last, so nothing is drawn over a lamp. ---------------
    for x in range(0, SIZE, 16):
        draw.rectangle([x + 2, 1, x + 11, 4], fill=DARKGREY)
        draw.rectangle([x + 4, 4, x + 9, 6], fill=GOLD)
        draw.rectangle([x + 5, 5, x + 8, 6], fill=(255, 244, 210, 255))
    return image


def valueboard():
    image = new_image(BLACK)
    draw = ImageDraw.Draw(image)
    draw.rectangle([1, 1, 62, 62], fill=NAVY)
    draw.rectangle([3, 3, 60, 60], fill=BLUE)
    # Empty value slots -- the numbers themselves are screen-space text drawn
    # over the top, so the texture only supplies the housing.
    for i in range(8):
        y = 4 + i * 7
        draw.rectangle([6, y, 57, y + 5], fill=NAVY)
        draw.rectangle([6, y, 8, y + 5], fill=GOLD if i < 4 else CYAN)
    return image


# The office backdrop is a 64x64 texture on a quad six units wide and 3.2
# tall, so everything on it is stretched sideways by about 1.9. A circle drawn
# here comes out an ellipse -- which is how the previous version's desk lamp
# ended up as a fried egg in the middle of the frame. Anything that has to read
# as round is therefore drawn about half as wide as it is tall.
OFFICE_WALL = (34, 31, 42, 255)
OFFICE_CEILING = (20, 19, 26, 255)
OFFICE_FRAME = (60, 56, 70, 255)
SKY_HIGH = (150, 170, 210, 255)
SKY_LOW = (96, 116, 158, 255)
SKYLINE = (44, 48, 74, 255)
BLIND = (66, 78, 108, 255)
LAMP_GLOW = (86, 66, 40, 255)
OFFICE_FLOOR = (26, 23, 30, 255)


def banker_office():
    """The cutaway: a window, a lamp, and as little else as will hold a frame.

    The window is deliberately the brightest thing in the texture, because the
    banker is a black silhouette standing in front of it and a dim window would
    swallow him whole. Everything else is a shape that says "an office at
    night" from twenty feet away: blinds, a skyline with a few lit windows in
    it, a lamp throwing a cone down the wall, and a clock.

    There is no desk in here. The office has a real one -- a box in front of
    this quad -- and the previous version painted a second one across the
    bottom of the backdrop, so the shot had two desks at two heights.
    """
    image = new_image(OFFICE_WALL)
    draw = ImageDraw.Draw(image)
    draw.rectangle([0, 0, 63, 5], fill=OFFICE_CEILING)
    draw.rectangle([0, 50, 63, 63], fill=OFFICE_FLOOR)
    draw.rectangle([0, 48, 63, 49], fill=OFFICE_FRAME)

    # --- The window ---------------------------------------------------------
    draw.rectangle([3, 7, 34, 45], fill=OFFICE_FRAME)
    draw.rectangle([5, 9, 32, 43], fill=SKY_HIGH)
    draw.rectangle([5, 27, 32, 43], fill=SKY_LOW)

    # A skyline along the bottom of the glass, with a handful of lit windows.
    for x, height in ((5, 9), (10, 14), (15, 6), (19, 17), (25, 11), (29, 7)):
        draw.rectangle([x, 43 - height, x + 3, 43], fill=SKYLINE)
    for x, y in ((6, 38), (11, 34), (20, 31), (21, 37), (26, 36), (30, 40)):
        draw.point((x, y), fill=GOLD)

    # Blinds, over the whole pane. Every third row, because at every fourth the
    # slats read as a ladder and at every second the glass goes dark.
    for y in range(10, 44, 3):
        draw.line([(5, y), (32, y)], fill=BLIND)
    # The cord and the headrail, which is what says "blinds" rather than
    # "striped window".
    draw.rectangle([5, 9, 32, 10], fill=OFFICE_FRAME)
    draw.line([(30, 11), (30, 46)], fill=OFFICE_FRAME)

    # --- The clock ----------------------------------------------------------
    # Six wide and eleven tall, which comes out round once the quad has
    # stretched it.
    draw.ellipse([38, 10, 44, 21], fill=OFFICE_FRAME)
    draw.ellipse([39, 12, 43, 19], fill=(200, 196, 186, 255))
    draw.line([(41, 16), (41, 13)], fill=BLACK)
    draw.line([(41, 16), (43, 17)], fill=BLACK)

    # --- The lamp, and the cone it throws down the wall ---------------------
    #
    # A cone, and it has to *taper*. The first version was two stacked
    # trapezoids with near-parallel sides in a mid brown, which does not read
    # as light at all -- from across the room it was a figure in a robe
    # standing beside the window. Light is a narrow shaft inside a wide dim
    # wash, both starting at a point and both getting darker downwards.
    draw.polygon([(53, 21), (57, 21), (63, 52), (46, 52)], fill=(58, 48, 36, 255))
    draw.polygon([(53, 21), (57, 21), (60, 44), (49, 44)], fill=LAMP_GLOW)
    draw.polygon([(54, 21), (56, 21), (58, 34), (51, 34)], fill=(146, 112, 62, 255))
    # The shade, and the lit strip under its rim.
    draw.polygon([(52, 13), (58, 13), (61, 21), (49, 21)], fill=(46, 42, 52, 255))
    draw.rectangle([50, 20, 60, 21], fill=(255, 236, 178, 255))
    return image


# --- Props -----------------------------------------------------------------

def case():
    image = new_image(SILVER)
    draw = ImageDraw.Draw(image)
    # Brushed-metal banding, a seam across the middle, and two latches. The UV
    # layout puts the lid on the top half and the body on the bottom.
    for y in range(0, SIZE, 2):
        draw.line([(0, y), (63, y)], fill=(190, 194, 208, 255))
    draw.rectangle([0, 30, 63, 33], fill=DARKGREY)
    draw.rectangle([0, 0, 63, 1], fill=GREY)
    draw.rectangle([0, 62, 63, 63], fill=GREY)
    for x in (14, 44):
        draw.rectangle([x, 27, x + 7, 36], fill=GOLD)
        draw.rectangle([x + 2, 30, x + 5, 33], fill=AMBER)
    return image


def table():
    image = new_image(BROWN)
    draw = ImageDraw.Draw(image)
    for y in range(0, SIZE, 3):
        shade = DARKBROWN if (y // 3) % 2 else (126, 86, 52, 255)
        draw.line([(0, y), (63, y)], fill=shade)
    draw.rectangle([0, 0, 63, 2], fill=(146, 104, 66, 255))
    return image


def phone():
    image = new_image(DARKRED)
    draw = ImageDraw.Draw(image)
    draw.rectangle([0, 0, 63, 31], fill=RED)          # handset half
    draw.rectangle([0, 32, 63, 63], fill=DARKRED)     # base half
    draw.rectangle([4, 6, 59, 12], fill=(150, 40, 40, 255))
    draw.ellipse([20, 38, 43, 58], fill=BLACK)        # dial
    draw.ellipse([26, 44, 37, 52], fill=SILVER)
    return image


def button():
    """One texture, two labels: DEAL on the left half, NO DEAL on the right.

    The dome mesh is UV-mapped to the left half only; the second instance
    selects the right half by moving the RDP's tile window 32 texels across.
    That is why the halves have to be exactly 32 wide.
    """
    image = new_image(BLACK)
    draw = ImageDraw.Draw(image)
    for x0, base, light in ((0, DARKGREEN, GREEN), (32, DARKRED, RED)):
        draw.rectangle([x0, 0, x0 + 31, 63], fill=base)
        draw.ellipse([x0 + 3, 3, x0 + 28, 40], fill=light)
        draw.ellipse([x0 + 8, 7, x0 + 20, 20], fill=WHITE)
    # Labels, in the same seven-segment style as the case numbers so the two
    # atlases look related: a solid bar stands in for the word.
    draw.rectangle([4, 46, 27, 56], fill=WHITE)
    draw.rectangle([34, 46, 59, 51], fill=WHITE)
    draw.rectangle([34, 53, 59, 58], fill=WHITE)
    return image


def cash():
    image = new_image(DARKGREEN)
    draw = ImageDraw.Draw(image)
    # A bundle: banded notes with a paper strap.
    for y in range(0, SIZE, 8):
        draw.rectangle([0, y, 63, y + 6], fill=GREEN)
        draw.line([(0, y + 6), (63, y + 6)], fill=DARKGREEN)
    draw.rectangle([24, 0, 39, 63], fill=GOLD)
    draw.rectangle([28, 0, 35, 63], fill=AMBER)
    return image


# --- Trash atlas -----------------------------------------------------------
# Five joke prizes in one 64x64 texture, so all five props cost a single
# texture load between them. The rects are not a uniform grid: the two extruded
# props (spoon, pencil) are long and thin and would waste half a square cell.
TRASH_CELLS = {
    "duck": (0, 0, 32, 32),
    "apple": (32, 0, 32, 32),
    "banana": (0, 32, 32, 32),
    "spoon": (32, 32, 16, 32),
    "pencil": (48, 32, 16, 32),
}


def trash():
    image = new_image(CLEAR)
    draw = ImageDraw.Draw(image)

    x, y, w, h = TRASH_CELLS["duck"]
    draw.ellipse([x + 4, y + 14, x + 27, y + 29], fill=GOLD)
    draw.ellipse([x + 16, y + 4, x + 28, y + 16], fill=GOLD)
    draw.polygon([(x + 27, y + 9), (x + 31, y + 11), (x + 27, y + 13)], fill=AMBER)
    draw.point((x + 22, y + 9), fill=BLACK)

    x, y, w, h = TRASH_CELLS["apple"]
    draw.ellipse([x + 4, y + 8, x + 27, y + 30], fill=RED)
    draw.ellipse([x + 8, y + 12, x + 15, y + 19], fill=(228, 96, 96, 255))
    draw.rectangle([x + 15, y + 2, x + 17, y + 9], fill=DARKBROWN)
    draw.ellipse([x + 17, y + 3, x + 25, y + 8], fill=GREEN)

    x, y, w, h = TRASH_CELLS["banana"]
    draw.arc([x + 3, y + 2, x + 29, y + 28], start=180, end=330, fill=GOLD, width=6)
    draw.ellipse([x + 2, y + 12, x + 8, y + 18], fill=DARKBROWN)

    x, y, w, h = TRASH_CELLS["spoon"]
    draw.ellipse([x + 3, y + 1, x + 12, y + 12], fill=SILVER)
    draw.rectangle([x + 6, y + 11, x + 9, y + 30], fill=GREY)

    x, y, w, h = TRASH_CELLS["pencil"]
    draw.rectangle([x + 5, y + 6, x + 10, y + 26], fill=GOLD)
    draw.polygon([(x + 5, y + 6), (x + 10, y + 6), (x + 7, y + 1)], fill=BROWN)
    draw.rectangle([x + 5, y + 26, x + 10, y + 31], fill=RED)
    return image


# The banker's billboard is 1.1 Blender units wide and 2.0 tall, and this
# 64x64 texture is stretched across all of it -- so **a texel is 1.8 times
# taller than it is wide**, and anything drawn round comes out as an egg.
#
# That is why his head was one: a 20x20 circle renders 20 wide and 36 tall. On
# a television the whole figure read as stretched thin, which is exactly what
# it was. Everything below is drawn pre-squashed: horizontal sizes as they
# should look, vertical sizes divided by BANKER_STRETCH.
BANKER_STRETCH = 1.82


def _bstretch(y):
    """A world-space vertical offset, in texture rows."""
    return y / BANKER_STRETCH


def banker():
    """A silhouette on transparent background -- the cheapest asset in the game.

    He is holding a handset to his ear, which is the whole point of the shot:
    the beat before this one is a telephone ringing on the contestant's table,
    and the cut is supposed to answer it. A silhouette cannot act, so the only
    way it can say "this is the man on the other end" is for the outline to
    have a corner in it that nothing else on this set has -- and what reads at
    this size is the *elbow*, not the handset. An arm drawn up the side of the
    torso is a wider torso; a handset drawn over the head is a lumpy head.
    """
    image = new_image(CLEAR)
    draw = ImageDraw.Draw(image)

    # Head: fourteen wide and ten tall, which comes out very slightly taller
    # than wide once the quad has squashed it.
    draw.ellipse([25, 4, 39, 14], fill=BLACK)
    # Shoulders at row 19 and the widest thing on him, tapering slightly to the
    # feet at 62: a suit, rather than the robe a body that flares downwards
    # reads as. Thirty texels of shoulder is about a third of the figure's
    # height in world units, which is a person.
    draw.polygon([(20, 62), (17, 20), (32, 13), (47, 20), (44, 62)], fill=BLACK)
    draw.polygon([(32, 21), (29, 62), (35, 62)], fill=(30, 28, 36, 255))  # shirt

    # The arm, out to the elbow and back up to the ear -- and the handset on
    # the same side as the hand holding it, sticking out past the head.
    #
    # Drawn as two narrow tapered bands rather than as wide lines: a line of
    # uniform width in a squashed space is thick where it runs across and thin
    # where it runs down, so a near-vertical forearm comes out as a sliver and
    # a broad one comes out as a cape.
    draw.polygon([(45, 19), (50, 19), (57, 28), (52, 30)], fill=BLACK)
    draw.polygon([(52, 30), (57, 27), (45, 10), (41, 13)], fill=BLACK)
    draw.polygon([(37, 4), (48, 8), (46, 14), (35, 11)], fill=BLACK)
    return image


BUILDERS = {
    "studio_floor": studio_floor,
    "studio_wall": studio_wall,
    "valueboard": valueboard,
    "bankeroffice": banker_office,
    "case": case,
    "casenums": case_numbers,
    "valuenums": valuenums,
    "popburst": popburst,
    "table": table,
    "phone": phone,
    "button": button,
    "cash": cash,
    "trash": trash,
    "banker": banker,
}


def main():
    parser = argparse.ArgumentParser(prog="gen_model_textures")
    parser.add_argument("--out", default="assets/models", help="output directory")
    parser.add_argument("--only", nargs="*", help="only these texture names")
    args = parser.parse_args()

    os.makedirs(args.out, exist_ok=True)
    names = args.only or sorted(BUILDERS)
    for name in names:
        if name not in BUILDERS:
            raise SystemExit(f"unknown texture {name!r}; known: {', '.join(sorted(BUILDERS))}")
        save(BUILDERS[name](), args.out, name)


if __name__ == "__main__":
    main()
