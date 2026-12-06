"""Fast64-compatible material data for Tiny3D's glTF importer.

Tiny3D's `gltf_to_t3d` reads its render state out of a `f3d_mat` object in the
glTF material's `extras`, which is normally written by Fast64. Without it the
importer hard-errors, and `--ignore-materials` -- the workaround this module
replaces -- writes a zeroed material with two silent consequences: the RSP draw
flags are never set (the RDP then wedges), and every UV collapses to zero
because the converter scales UVs by a texture size the material no longer
carries.

So we write the same dictionary ourselves. Blender's glTF exporter turns an ID
custom property into `extras` verbatim when `export_extras=True`, so
`material["f3d_mat"] = f3d_mat(...)` is the whole mechanism.

Only the keys `materialParser.cpp` actually reads are emitted; Fast64 writes
about ten times as many. The combiner input numbers are the RDP's own encoding
(libdragon `rdpq_macros.h`), which Fast64's dropdown indices happen to match
exactly -- the importer passes them straight through to the combiner word.
"""

# Colour-combiner inputs, per RDP slot. The same name has a different number in
# each slot, which is the single easiest thing to get wrong here.
CC_A = {"COMBINED": 0, "TEX0": 1, "TEX1": 2, "PRIM": 3, "SHADE": 4, "ENV": 5,
        "ONE": 6, "NOISE": 7, "ZERO": 8}
CC_B = {"COMBINED": 0, "TEX0": 1, "TEX1": 2, "PRIM": 3, "SHADE": 4, "ENV": 5,
        "KEYCENTER": 6, "K4": 7, "ZERO": 8}
CC_C = {"COMBINED": 0, "TEX0": 1, "TEX1": 2, "PRIM": 3, "SHADE": 4, "ENV": 5,
        "KEYSCALE": 6, "COMBINED_ALPHA": 7, "TEX0_ALPHA": 8, "TEX1_ALPHA": 9,
        "PRIM_ALPHA": 10, "SHADE_ALPHA": 11, "ENV_ALPHA": 12, "LOD_FRAC": 13,
        "PRIM_LOD_FRAC": 14, "K5": 15, "ZERO": 16}
CC_D = {"COMBINED": 0, "TEX0": 1, "TEX1": 2, "PRIM": 3, "SHADE": 4, "ENV": 5,
        "ONE": 6, "ZERO": 7}

# Alpha uses one list for A/B/D and another for C.
CA_ABD = {"COMBINED": 0, "TEX0": 1, "TEX1": 2, "PRIM": 3, "SHADE": 4, "ENV": 5,
          "ONE": 6, "ZERO": 7}
CA_C = {"LOD_FRAC": 0, "TEX0": 1, "TEX1": 2, "PRIM": 3, "SHADE": 4, "ENV": 5,
        "PRIM_LOD_FRAC": 6, "ZERO": 7}

# Texture filtering. The importer maps 0/1/2 onto point/median/bilinear, and
# also uses "not point" to decide whether to nudge UVs by half a texel.
FILTER_POINT = 0
FILTER_BILINEAR = 2

# How the importer picks a blend mode when `set_rendermode` is 0: it reads the
# SM64 draw layer. 1 is opaque, 2..4 turn on alpha compare (cutout), 5+ is
# alpha blending. Cutout is what N64 art wants for billboards -- there is no
# sorting, so real transparency self-overlaps badly.
LAYER_OPAQUE = 1
LAYER_CUTOUT = 2
LAYER_TRANSPARENT = 5


def _combiner(a, b, c, d, a_alpha, b_alpha, c_alpha, d_alpha):
    return {
        "A": CC_A[a], "B": CC_B[b], "C": CC_C[c], "D": CC_D[d],
        "A_alpha": CA_ABD[a_alpha], "B_alpha": CA_ABD[b_alpha],
        "C_alpha": CA_C[c_alpha], "D_alpha": CA_ABD[d_alpha],
    }


# (TEX0 - 0) * SHADE + 0, alpha straight from the texture. The workhorse: a
# lit, textured surface.
#
# Note how the alpha half is written. The RDP computes (A - B) * C + D in both
# halves, and the alpha multiplier slot has no "one" input -- so passing a
# value through unchanged means putting it in D and zeroing the rest. Writing
# it the obvious way, A = TEX0 with C = 0, silently yields alpha 0 everywhere,
# which makes every cutout texture vanish and every opaque one survive, so it
# looks like a problem with transparency rather than with the combiner.
COMBINER_TEX_SHADE = _combiner("TEX0", "ZERO", "SHADE", "ZERO",
                               "ZERO", "ZERO", "ZERO", "TEX0")
# Same, but alpha forced opaque -- for textures whose alpha channel is junk.
COMBINER_TEX_SHADE_OPAQUE = _combiner("TEX0", "ZERO", "SHADE", "ZERO",
                                      "ZERO", "ZERO", "ZERO", "ONE")
# (PRIM - 0) * SHADE + 0: untextured but lit, tinted by the primitive colour.
COMBINER_PRIM_SHADE = _combiner("PRIM", "ZERO", "SHADE", "ZERO",
                                "ZERO", "ZERO", "ZERO", "ONE")
# Flat shade only -- vertex colours or lighting, no texture. The multiply slot
# has no "1" input, so a pass-through is written as (0 - 0) * 0 + x.
COMBINER_SHADE = _combiner("ZERO", "ZERO", "ZERO", "SHADE",
                           "ZERO", "ZERO", "ZERO", "ONE")
# Unlit texture, for self-illuminated things like a backdrop.
COMBINER_TEX = _combiner("ZERO", "ZERO", "ZERO", "TEX0",
                         "ZERO", "ZERO", "ZERO", "TEX0")
# (TEX0 - 0) * PRIM + 0, unlit, alpha from the texture: a white-on-transparent
# glyph tinted at draw time by rdpq_set_prim_color.
#
# This is what lets twenty-six value-board entries be one mesh and one texture:
# which amount an entry shows is a tile window, and whether it is live or struck
# off is a primitive colour, so a whole board costs two RDP commands per entry
# and no extra geometry. Unlit on purpose -- a board that dims because it is
# facing away from the key light reads as broken, not as lit.
COMBINER_TEX_PRIM = _combiner("TEX0", "ZERO", "PRIM", "ZERO",
                              "ZERO", "ZERO", "ZERO", "TEX0")


def _tile_axis(size, clamp, mirror=False):
    """One axis of an RDP tile descriptor.

    `mask` is the power of two the RDP wraps at, so it has to be log2(size);
    getting it wrong makes the texture repeat at the wrong interval rather than
    failing. Non-power-of-two sizes get mask 0, which disables wrapping.
    """
    mask = 0
    if size > 0 and (size & (size - 1)) == 0:
        mask = size.bit_length() - 1
    return {
        "clamp": 1 if clamp else 0,
        "mirror": 1 if mirror else 0,
        "low": 0.0,
        "high": float(size - 1),
        "mask": mask,
        "shift": 0,
    }


def _texture(image_name, size, clamp=True, mirror=False, clamp_s=None, clamp_t=None):
    """One texture descriptor. `clamp` sets both axes; `clamp_s`/`clamp_t`
    override one of them.

    Per-axis control exists for surfaces that repeat in one direction only --
    the studio walls tile the audience sideways but must not wrap top to
    bottom, where the stage lights would bleed into the back row of the crowd.
    """
    width, height = size
    return {
        "tex_set": 1,
        "tex": {"name": image_name} if image_name else {},
        "use_tex_reference": 0,
        "tex_reference": "0x00000000",
        "tex_reference_size": [width, height],
        "S": _tile_axis(width, clamp if clamp_s is None else clamp_s, mirror),
        "T": _tile_axis(height, clamp if clamp_t is None else clamp_t, mirror),
    }


def f3d_mat(
    *,
    texture=None,
    texture_size=(64, 64),
    combiner=None,
    layer=LAYER_OPAQUE,
    cull_back=True,
    cull_front=False,
    shaded=True,
    fog=False,
    point_filter=True,
    clamp=True,
    clamp_s=None,
    clamp_t=None,
    mirror=False,
    prim_color=None,
    env_color=None,
    blend_color=None,
):
    """Build the `f3d_mat` dict for one material.

    `texture` is the PNG filename as it sits next to the exported .glb -- the
    importer resolves it relative to the glTF, decodes it to learn the real
    texture size (which is what makes UVs come out right), and rewrites the
    path to the `rom:/...sprite` that Tiny3D loads at runtime. Passing the name
    of a file that is not there is not fatal, but the UVs are then scaled by
    `texture_size` instead, so keep the two in agreement.
    """
    if combiner is None:
        combiner = COMBINER_TEX_SHADE if texture else COMBINER_PRIM_SHADE

    mat = {
        "name": "",
        "presetName": "Custom",
        "combiner1": dict(combiner),
        # 1-cycle mode never reads combiner2, but the parser dereferences it
        # unconditionally, so it has to exist.
        "combiner2": dict(combiner),
        "tex0": _texture(texture, texture_size, clamp, mirror, clamp_s, clamp_t),
        "tex1": _texture(None, texture_size, clamp, mirror, clamp_s, clamp_t),
        "set_prim": 1 if prim_color else 0,
        "prim_color": list(prim_color) if prim_color else [1.0, 1.0, 1.0, 1.0],
        "set_env": 1 if env_color else 0,
        "env_color": list(env_color) if env_color else [1.0, 1.0, 1.0, 1.0],
        "set_blend": 1 if blend_color else 0,
        "blend_color": list(blend_color) if blend_color else [0.0, 0.0, 0.0, 0.5],
        "rdp_settings": {
            # 0 is 1-cycle. 2-cycle doubles the RDP's per-pixel cost and buys
            # us nothing: no fog, no two-texture blending, no LOD.
            "g_mdsft_cycletype": 0,
            "g_cull_back": 1 if cull_back else 0,
            "g_cull_front": 1 if cull_front else 0,
            "g_fog": 1 if fog else 0,
            "g_mdsft_text_filt": FILTER_POINT if point_filter else FILTER_BILINEAR,
            "g_tex_gen": 0,
            # Let the draw layer decide the blend mode; the render-mode presets
            # are a Fast64 dropdown we would only be guessing at.
            "set_rendermode": 0,
            "rendermode_preset_cycle_1": LAYER_OPAQUE,
            "rendermode_preset_cycle_2": LAYER_OPAQUE,
        },
        "draw_layer": {"sm64": layer, "oot": 0},
    }

    # SHADED is inferred from the combiner reading SHADE, so a material that
    # wants lighting has to say so in the combiner, not just here.
    if not shaded and combiner is COMBINER_TEX_SHADE:
        mat["combiner1"] = dict(COMBINER_TEX)
        mat["combiner2"] = dict(COMBINER_TEX)

    return mat


def apply(material, **kwargs):
    """Attach an `f3d_mat` custom property to a Blender material."""
    material["f3d_mat"] = f3d_mat(**kwargs)
    return material
