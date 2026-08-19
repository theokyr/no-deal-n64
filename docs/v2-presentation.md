# v2: taking No Deal into 3D

Design document for the v2 branch. v1 was a 2D sprite game; v2 keeps the rules
untouched and rebuilds the presentation as a TV studio.

This is a plan with evidence attached. Where a number is verified, its source is
named. Where a number is a guess, it says so — there turn out to be a lot of
confident-sounding N64 figures in circulation that do not survive being chased
to a source.

## 1. Renderer: Tiny3D

**Decision: [Tiny3D](https://github.com/HailToDodongo/tiny3d), not libdragon's
built-in OpenGL.**

libdragon ships an OpenGL 1.1 implementation and a `mkmodel`/model64 asset
pipeline, and they work. The reason to go elsewhere is what the ecosystem
actually does. Counting by what the repositories link against:

| N64brew Game Jam | OpenGL | Tiny3D |
|---|---|---|
| 2023 (6 entries) | 4 | 0 (t3d barely existed) |
| 2024 (21 minigames) | 1 (via a pre-existing engine) + 1 using both | 17 |
| 2025 (15 entries) | 0 | 12 of 12 entries that are 3D at all |

The 2024 jam template shipped *both* an OpenGL and a Tiny3D example game, so
developers were offered them on equal footing, and by 2025 the OpenGL column is
empty. The shared jam Makefile includes `t3d.mk`.

Supporting reasons, all verified in the source:

- **libdragon's GL has a silent performance cliff.** `src/GL/primitive.c:77-119`
  drops all transform and lighting to the MIPS CPU for flat shading, spotlights,
  specular material, and points/lines, announcing it only through a single
  `debugf` warning — and per libdragon's own wiki, that path also forfeits
  display lists entirely. A shiny game-show set invites exactly those features.
- **Tiny3D's asset pipeline is a superset, not a downgrade.** Both are limited
  to one bone influence per vertex; t3d adds animation blending and compressed
  streaming from ROM.
- It is MIT, tracks libdragon `preview` (which we already build against), and
  integrates as a one-line Makefile include.

Honest counterweight: for a static set with hard camera cuts, GL would probably
also do, and it is one fewer pinned dependency maintained by the SDK authors.
The migration evidence comes from jam entries built under time pressure with the
Tiny3D author on hand — not our situation. No postmortem, issue, or maintainer
statement arguing the tradeoff directly was found; libdragon.dev lists both
neutrally. This is revealed preference, not argued rationale.

**Version pinning.** Tiny3D has no tags or releases and tracks libdragon
`preview` only; it has adapted to breaking libdragon changes roughly two to four
times a year, each fixed within days. Upgrade the two together, never
separately. Currently built against:

| Component | Commit |
|---|---|
| libdragon (`preview`) | `c79a52b` |
| Tiny3D | `517156d` |

## 2. Hard limits

Verified from tool and library source, not from folklore.

| Limit | Value | Source |
|---|---|---|
| Vertex position format | `int16` × `--base-scale` (default 64) | `gltf_importer/src/structs.h:67`, `main.cpp:35` |
| → usable coordinate range | ±512 Blender units | 32767/64 |
| → coordinate resolution | 1/64 unit (~2.8 cm on a 1.8 unit human) | as above |
| Texture memory (TMEM) | 4 KB, halved to 2 KB for CI4/CI8/RGBA32/YUV16 | RDP hardware |
| CI palette | a further 2 KB | " |
| → largest single textures | CI4 64×64 · I8/IA8 64×64 · RGBA16/CI8 64×32 · RGBA32 32×32 | " |
| Vertex cache | 32 vertices (t3d batches to ~70-vertex parts) | libdragon `VERTEX_CACHE_SIZE`; observed in importer output |
| Bone influences per vertex | 1 (rigid skinning only) | both pipelines |
| Max joints | 32 | `MATRIX_PALETTE_SIZE` |

**Two traps worth internalising.**

*Materials.* `gltf_to_t3d` hard-errors on any material lacking Fast64 custom
properties (`materialParser.cpp:199`, "@TODO: implement fallback"). Blender's
own materials do not carry them. We therefore convert with
`--ignore-materials` and set render state in C (`src/scene/scene.c`). The
consequence: **a model file carries geometry only**, so its texture is shipped
separately as a `.sprite` and bound before drawing.

*No instancing.* Tiny3D's public headers expose none (proposed as issue #67).
The real path for 26 briefcases is one recorded display list plus 26
`T3DMat4FP` matrices mutated per frame — `t3d_matrix_push`/`pop` is the
most-used API in the shipped jam games.

## 3. Performance budget: to be measured, not assumed

**There are no published triangle or framerate numbers for either renderer.** We
grepped both repositories: libdragon contains no geometry budget figure
anywhere, and Tiny3D's "high performance" claim is unbenchmarked. The only
wall-clock figure in Tiny3D is `docs/modelOpt.md`, where triangle-stripping
saved 1650 µs of RSP time on one unnamed model. A "5000 triangles/second" figure
circulating online cites an nesdev thread that, when fetched, does not contain
it — discard it.

So the budget is a measurement task, not a design input. `rspq_profile` is the
tool; libdragon's `gldemo` dumps it every 60 frames.

**Working assumption until measured — treat as a guess, not a fact:** 600–1200
triangles per frame at 320×240. Priorities, which hold regardless of the real
number:

1. The 26 cases must share one texture and one recorded display list.
2. The host is the most expensive character; budget him at roughly twice a case.
3. The backdrop is one large textured quad, not geometry.
4. Measure before adding the second character.

## 4. Asset inventory

Twelve assets carry the whole show. Reuse is the entire strategy.

| ID | Form | Framing |
|---|---|---|
| `SET_studio` | 3D floor + back wall + one mirrored side wall; audience, lights and logo painted into the backdrop | fills frame, horizon ~y=110 |
| `SET_valueboard` | one 3D quad, mirrored; values drawn as screen-space text | flanking panels, x=0–55 and 265–319 |
| `PROP_case` | one mesh, closed and open-lid variants, **26 instances** | ~24×18 px in the grid, ~140×110 in close-up |
| `PROP_table` | 3D slab | foreground lower third, offer shot only |
| `PROP_phone` | 3D handset, bob-animated when ringing | ~40×30 px on the table |
| `PROP_button_deal` / `_nodeal` | one dome mesh instanced twice, label via UV | ~34 px domes; pressed state is a Y offset, which maps onto the existing double-B confirm |
| `CHAR_host` | shared humanoid mesh, host texture | waist-up, x=180–270 |
| `CHAR_model` ×2 | billboard first; promote to the shared humanoid if budget allows | ~50 px tall, flanking the grid |
| `CHAR_banker` | silhouette billboard — the best value-per-byte in the whole plan | window, x=110–210 |
| `SET_bankeroffice` | backdrop quad + billboard + desk slab, placed *behind* the studio wall so it is one map and one cut | full frame cutaway |
| `PROP_cash_S/M/L` | one brick mesh in three arrangements (1 / 4 / 12) | ~60–140 px |
| `PROP_trash` ×5 | 2 extruded 3D + 3 billboards, one shared atlas | ~50 px |

One humanoid mesh, re-textured, serves host, models and banker. One case mesh
serves 26 cases. One brick serves three prize stacks.

## 5. Camera per phase

Six cameras cover the whole game, and they map onto the presentation views in
`src/screens/screen_playing.h` rather than onto the rules.

| Camera | Views | Notes |
|---|---|---|
| C1 WIDE_GRID | `View_SelectingBox`, `View_OpeningBoxes` | the 26 cases, value boards visible |
| C2 CASE_MEDIUM | `View_BoxReveal` | one case, large |
| C3 OFFER_TABLE | `View_BankerOffer` | table, phone, buttons, host |
| C4 BANKER_CUTAWAY | the `bankerOfferDelay` beat | the only unique geometry in the list |
| C5 PLAYER_CASE_HERO | `View_FinalBoxReveal`, `View_GameOver` | player's case, then prizes |
| C6 MENU_ORBIT | menu, high scores, settings | where the host already stands |

C2, C3 and C5 all look at the same corner of the set, so no new geometry is
needed between them. Hard cuts only — no camera interpolation.

## 6. The case-number problem

26 cases, each needing a legible number, is the one genuinely awkward rendering
problem in the game. Options considered:

| Option | ROM | Per-frame cost | Verdict |
|---|---|---|---|
| A: 26 baked case textures | 26× | 26 unbatchable texture loads | rejected |
| B: shared case texture + number decal quad from an atlas | 1 + 1 | 52 draws | **fallback** |
| C: per-instance UV offset into a digit atlas | 1 | cheapest | too few texels per digit; needs per-instance UV plumbing. Held as an optimisation |
| D: screen-space `rdpq_font` numbers over the 3D cases | 0 | 0 new TMEM | **chosen for the wide shot** |
| E: CPU palette swaps | 1 | — | rejected: palettes change colours, not glyphs |

**Chosen: D for the 26-case wide shot, B for the single case in close-ups.**

D costs nothing in ROM, nothing in TMEM, and no authoring, reuses the existing
`TEXT_BOX_OFFSET_X_ONE_DIGIT`/`_TWO_DIGITS` code path, and is the only option
certain to be legible at 24 px. Its weakness — the number is not attached to the
surface — only shows when a case is large, and the cameras that show a large
case show exactly one of them, where B applies.

**Validate number legibility on real hardware, not in an emulator.** A CRT is
considerably blurrier, and this decision turns entirely on whether a two-digit
number reads at 24 px.

## 7. Characters and animation

The source humanoids are usable, with work. Measured from the `.glb` and the
`.blend`:

| | male | female |
|---|---|---|
| triangles | 1033 | 1034 |
| vertices | 698 | 689 |
| meshes / materials | 1 / 1 | 1 / 1 |
| joints | 31 | 31 |
| **animations** | **0** | **0** |
| textures | 3 × 1024² (16-bit) | same |

`tools/blender_prepare_humanoid.py` already takes the male to 319 triangles and
a 64×64 texture. The rig-control widgets (27 `cs_*` meshes) and both the normal
and roughness maps are discarded; only base colour is usable on the RDP.

The real problem is not polygons, it is that **there is no animation data
anywhere** — zero glTF animations, zero Blender actions. So:

- Both pipelines allow one bone influence per vertex, and the source mesh is
  smooth-skinned, so weights must be collapsed to the dominant bone
  (`--keep-rig` does this).
- Any motion has to be authored. The cheapest credible plan is a handful of
  poses per character (idle, reach, open case, clap) with hard switches, before
  attempting real animation.
- Morph/vertex animation is not an option: `mkmodel` drops morph targets, and
  this is not how t3d animates either.

## 8. Milestones

Each is independently visible, and every one leaves the game playable because
the 3D pass draws *behind* the existing 2D HUD.

| | Milestone | State |
|---|---|---|
| M0 | Pipeline: Blender → `.glb` → `.t3dm` → ROM, Makefile rules, Tiny3D linked | **done** |
| M1 | One static humanoid beside the 2D menu | **built, not visually verified** |
| M2 | Studio shell + C6 orbit menu + a few dressing cases | next |
| M3 | C1 over live gameplay: 26 instanced cases + value boards. **Check number legibility on hardware.** | |
| M4 | C2 reveal shot | |
| M5 | C3 table, phone, buttons, host | |
| M6 | C4 banker cutaway — cheapest remaining, biggest tonal payoff; pull earlier if wanted | |
| M7 | C5 prizes: cash stacks and trash props | |
| M8 | Polish: pressed buttons, ringing phone, lighting | |

Measure with `rspq_profile` at M3, the first frame with a real scene in it.

## 9. Layout and conventions

```
assets/
  *.png              2D UI sprites (existing)
  Pacifico-*.ttf     font
  models/
    <name>.blend     editable source        (committed)
    <name>.glb       build input            (committed, regenerate: make models)
    <name>.png       base-colour texture    (committed)
filesystem/          GENERATED, never committed
tools/
  blender_prepare_humanoid.py
  blender_export_gltf.py
src/scene/           Tiny3D wrapper; screens never call t3d directly
docs/
```

- The DFS filesystem is flat, so **every basename must be globally unique**.
- State suffixes on variants: `case_closed`, `case_open`.
- Name mirrored geometry for the piece, not the side.
- Model textures go through `mksprite -f CI4`; `AUTO` picks RGBA16 and will not
  fit in TMEM at 64×64.

## 10. Open questions

1. What is the real triangle budget? (M3, `rspq_profile`.)
2. Do two-digit case numbers read at 24 px on a CRT? (M3, hardware.)
3. Can the two "models" be full 3D characters, or do they stay billboards?
4. Is a shared humanoid mesh with three textures convincing enough for host,
   models and banker, or does the host need his own silhouette?
5. Author poses on the existing 31-joint rig, or hand-author low-poly poses?
