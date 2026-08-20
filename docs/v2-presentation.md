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
own materials do not carry them.

**Resolved (2026-08-19): we write those properties ourselves.**
`tools/blender_f3d.py` emits the `f3d_mat` object the converter reads --
combiners, `rdp_settings`, `tex0` -- as a Blender custom property, which the
glTF exporter passes through as material `extras`. Only the keys
`materialParser.cpp` actually reads are emitted, about a tenth of what Fast64
writes. The alternative, `--ignore-materials`, was used through M1 and is a
trap in its own right: see section 11.

The consequence is the opposite of what this section originally said. A model
file now carries its own render state *and* the ROM path of its texture, Tiny3D
loads and caches that texture, and models sharing an atlas share one copy of
it. Nothing on the C side sets up a material any more.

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
triangles per frame at 320×240.

**First real scene, for calibration (2026-08-19):** the menu draws the entire
asset inventory at once — 1651 triangles, of which the three characters are
1216 — and holds 60 fps under `ares`. That is *not* evidence about hardware:
ares renders the RDP with paraLLEl-RDP and runs an RSP interpreter, neither of
which is timing-accurate. It does establish that the scene is buildable and
that the frame loop reports its own timing (`perf:` lines in the ROM log), so
the same measurement can be repeated the moment there is real hardware or an
`rspq_profile` build to repeat it on.

**Measured per camera, with the game finished (2026-08-19).** The `perf:` line
now names the camera, which is what makes it worth reading at all: the six
cameras differ by more than anything else in the game.

| Camera | µs/frame |
|---|---|
| C1 wide grid | 16 711 – 16 978 |
| C2 case reveal | 16 691 – 16 715 |
| C3 offer table | 16 716 – 16 717 |
| C4 banker cutaway | 16 646 – 16 715 |
| C5 player case | 16 711 – 16 782 |
| C6 menu, before | **18 229 – 18 279** |
| C6 menu, after | 16 712 – 16 719 |

16 .7 ms is vsync, so every one of those rows means "kept up", not "how much
headroom". The row that carried information is the menu: it drew the whole
inventory *and* the value ladder, ran at 55 fps, and was the only camera in the
game that missed — the front door, on the one screen a player sees first. The
ladder does not belong there (no game is in progress, so every amount is live)
and dropping it put the menu back on sixty.

So the honest state of the budget question is unchanged and better bounded:
nothing here is a hardware number, but the game now measures itself per shot,
and one shot at 1.5× the others was found and fixed by doing so.

**Measured on real hardware, at last (2026-08-19).** An EverDrive64 X7 in a PAL
console, read off the on-screen overlay (`L`) and confirmed against the ROM's
own `perf:` stream over the cart's USB link:

| Camera | PAL, 50 Hz (vsync 20 031) | PAL60 (vsync 16 715) |
|---|---:|---:|
| C6 menu — **with music** | 26 854 | 24 320 |
| C1 wide grid — **silent** | 28 804 | 27 115 |

The live USB stream on C1 held 27 200 – 28 100 µs, about 36.6 fps, without
drifting.

Three things follow, and the first two are uncomfortable.

**Every number above this paragraph is optimistic by roughly 1.6×.** `ares`
reported the same shots at about 16 900 µs — at vsync, "kept up". The console
does 24–29 ms of work per frame. This section always said its figures were not
hardware numbers; it turns out they were not even close ones, and the direction
of the error is the bad one.

**The game has never held its refresh rate on hardware.** Not since the set was
built, and not because of the audio: the silent board shot is the *most*
expensive of the two, 2.5 ms dearer than the menu with a four-part arrangement
playing. Audio is a passenger here. Whatever is costing 27 ms is geometry, fill
rate, or both, and finding out which is a separate piece of work.

**A shot's cost barely moves with the refresh rate**, which is what a
work-bound frame looks like: the game is not waiting for vsync, it is missing
it. The menu is 2.5 ms cheaper under PAL60 than PAL50, most likely because a
50 Hz field carries more scanlines and the VI steals more RDRAM bandwidth from
the RDP to fetch them.

Priorities, which hold regardless of the real number:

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

**Built (2026-08-19).** Every row above now has a `.blend`, a `.glb`, a texture
and a placeholder in the game, and the menu draws all of them at once. The
mapping from inventory to file, where it is not obvious:

| Inventory | Files |
|---|---|
| `SET_studio` | `studio` (floor + three walls, two textures) |
| `PROP_case` | `case_closed` upright for the grid, `case_open` flat for the reveal |
| — | `casenumber`, a quad the inventory did not anticipate; see section 6 |
| `PROP_button_deal/_nodeal` | `button`, one dome drawn twice, label by tile window |
| `CHAR_host` / `CHAR_model` | `host` and `showmodel`, two source characters rather than one re-textured mesh — the pipeline reads the texture path out of the model file, so sharing a mesh across textures needs a C-side override that does not exist yet |
| `CHAR_banker` | `banker`, a billboard with a two-bone sway |
| `PROP_trash` ×5 | `trash_duck`/`_apple`/`_banana` billboards, `trash_spoon`/`_pencil` extruded, one shared atlas |
| — | `assets/buttons.png`, a 2D controller glyph atlas the inventory did not anticipate either; see section 14 |

**Three assets added since (2026-08-19)**, none of which the inventory
anticipated:

| Asset | Why |
|---|---|
| `case_reveal` | the case with a lid bone, so one case can open without opening all twenty-six |
| `popburst` | the flash behind a revealed prize: one billboarded cutout quad |
| `valueslot` | one entry on a value board, drawn twenty-six times; see section 13 |

Two departures from the plan, both deliberate. The host and the show models are
separate meshes, because a `.t3dm` names its own texture; re-texturing one mesh
at draw time is possible through Tiny3D's `dynTextureCb` and is not worth it
until the budget says so. And the cases stand on end rather than lying flat:
lying flat they are edge-on from every camera in section 5 and there is nowhere
legible to put the number.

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
needed between them.

**Superseded (2026-08-19): not hard cuts.** The original rule was "hard cuts
only, no camera interpolation", and it did not survive contact with a set that
had something in it. Two changes:

- **Every cut blends over twelve frames**, about a fifth of a second, eased at
  both ends. That is short enough to read as a cut with the jarring edge taken
  off rather than as a camera move, and the game never feels like it is waiting
  for the camera.
- **Every camera drifts** while it is held — under a tenth of a metre, two
  sines a frame. A completely still shot of a still set does not read as
  restraint, it reads as a crash.

C4 goes further and has a scripted move: it creeps in on the silhouette over
the length of the offer delay, which is the whole tonal point of the shot and
the reason the office geometry earns its place.

The counterweight to all of this is that **every timed beat is skippable**. The
movement exists to give the game a pulse, not to make a player who knows the
rules sit through it, so a button press ends the reveal, the banker's thinking
time and the final reveal early.

`studio_camera_set` takes a view, not a position: the studio owns where each
camera is, how it drifts and when it is blending, and a screen may call it
every frame.

**Amended (2026-08-20): a view is not always one shot.** C6 is four framings on
a five-and-a-half-second timer — the orbit, the table with the joke prizes on
it, a crane over the case wall, and a three-quarter on the host — and C3 is two
with a ramp between them, wide for the offer and tight on the telephone while it
rings. Neither is a new `StudioView`, because a new view means revisiting every
placement mask in `studio.c` for the sake of a camera position. `studio_begin_cut`
is the one place a blend starts, so a framing change behaves exactly like a view
change; and C4's dolly is 105 frames rather than 150, because the cutaway is now
the second half of the banker beat rather than all of it.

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

**Built (2026-08-19): a sixth option, and it beats all five.**

Option A's problem was 26 textures; option C's was too few texels per digit and
per-instance UV plumbing. Both dissolve if the atlas cell holds the *whole
number* rather than a digit, and the per-instance selection is made by moving
the RDP's tile origin rather than by touching UVs at all:

| | |
|---|---|
| ROM | one 64×64 CI4 texture, thirty 12×10 cells, 26 used |
| TMEM | one upload for the whole grid |
| Geometry | one two-triangle quad, drawn 26 times: 52 triangles |
| Per frame | one `SET_TILE_SIZE` command per case |
| Authoring | none — `tools/gen_model_textures.py` renders the numbers |

There is no per-instance UV plumbing because there are no per-instance UVs; the
mesh is identical for every case and only the tile descriptor changes. It is
verified legible in the emulator at the wide-shot camera.

**Amended (2026-08-19): the cell is a plate, not bare glyphs.** As first built,
the atlas held white seven-segment strokes one pixel wide on transparency, drawn
straight onto the light grey of a case. In close-up they were a smudge; at the
wide shot they were nothing. Each cell is now filled with a dark plate and the
number drawn on it in gold, which is both how a real case is labelled and the
only version that survives being twelve texels wide. A filled cell also makes
bilinear filtering harmless: neighbouring cells bleed the same dark colour
across a cell edge instead of bleeding each other's digits.

**And the same trick now runs the value boards.** Twenty-six ladder entries are
one quad drawn twenty-six times, with a tile window choosing the amount and
`rdpq_set_prim_color` choosing whether it is live, hot or struck off. Two RDP
commands an entry, fifty-two triangles, one texture. See section 13.

One thing about it is genuinely counter-intuitive and is written down in three
places for that reason: **the tile origin moves backwards.** The RDP addresses
a texture as `S - origin`, so raising the origin samples *earlier*. A quad
whose UVs sit on the first cell can only reach cells before it, of which there
are none, and it silently draws nothing. So the quad is authored on the *last*
cell and the window slides back.

The original options, kept for the record:

**Was chosen: D for the 26-case wide shot, B for the single case in close-ups.**

D costs nothing in ROM, nothing in TMEM, and no authoring, reuses the existing
`TEXT_BOX_OFFSET_X_ONE_DIGIT`/`_TWO_DIGITS` code path, and is the only option
certain to be legible at 24 px. Its weakness — the number is not attached to the
surface — only shows when a case is large, and the cameras that show a large
case show exactly one of them, where B applies.

**Validate number legibility on real hardware, not in an emulator.** A CRT is
considerably blurrier, and this decision turns entirely on whether a two-digit
number reads at 24 px. The digits are seven-segment (`tools/gen_model_textures.py`)
because that is the only shape that survives being five pixels wide; if a CRT
still eats them, the fallback is option D, which the 2D code already supports.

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

The real problem is not polygons, it is that **there was no animation data
anywhere** — zero glTF animations, zero Blender actions.

**Resolved (2026-08-19).** `tools/blender_prepare_humanoid.py --poses` authors
three actions on the source rig: `Idle` (A-pose with a slow breath), `Present`,
and `Clap`. Poses are written as rotations about *world* axes and converted
into each bone's rest frame, because an arm's local frame is ninety degrees
from the world and hand-guessing local Euler angles for a T-pose arm is
miserable. The two source characters were rigged by different tools and use
different bone names, so there is an alias table.

The same script also paints the character texture rather than downscaling the
source: the sources are nude base meshes whose 1024² skin resolves to a uniform
peach rectangle at 64×64. `tools/blender_costume.py` decides, per triangle,
which part of a dressed person is at that position and fills the triangle's own
UV footprint. The host gets a charcoal suit and a red tie; the show models get
a red dress.

The constraints that shaped this:

- Both pipelines allow one bone influence per vertex, and the source mesh is
  smooth-skinned, so weights must be collapsed to the dominant bone
  (`--keep-rig` does this).
- Any motion has to be authored. The cheapest credible plan is a handful of
  poses per character (idle, reach, open case, clap) with hard switches, before
  attempting real animation.
- Morph/vertex animation is not an option: `mkmodel` drops morph targets, and
  this is not how t3d animates either.
- **Animation must target bones.** The converter reads glTF animation channels
  whose target is a joint and silently drops every other kind, so an
  object-level keyframe produces a model with no animation in it. Every moving
  prop therefore has an armature, including the telephone (two bones) and the
  buttons (two bones).

## 8. Milestones

Each is independently visible, and every one leaves the game playable because
the 3D pass draws *behind* the existing 2D HUD.

| | Milestone | State |
|---|---|---|
| M0 | Pipeline: Blender → `.glb` → `.t3dm` → ROM, Makefile rules, Tiny3D linked | **done** |
| M1 | One static humanoid beside the 2D menu | **done** |
| M2 | Studio shell + C6 orbit menu + a few dressing cases | **done, and then some** — the menu draws the entire asset inventory, animated, behind the 2D menu |
| M3 | C1 over live gameplay: 26 instanced cases + value boards | **done** — the board is the game; the hardware legibility check is still open |
| M4 | C2 reveal shot | **done, and then some** — the case opens on a lid bone, an assistant works it, the prize rises out behind a flash |
| M5 | C3 table, phone, buttons, host | **done** — with the player's own case on the table beside them |
| M6 | C4 banker cutaway | **done** — it plays over the offer delay that already existed, and cost no new game state at all |
| M7 | C5 prizes: cash stacks and trash props | **done** — the same reveal machinery, at the table, for the ending |
| M8 | Polish: pressed buttons, ringing phone, lighting | **done** except lighting — plus a lower third, a prize board on a button, and per-camera frame timing |

Measure with `rspq_profile` at M3, the first frame with a real scene in it. The
frame loop already reports its own timing to the ROM log every two seconds, so
the emulator run gives a number for free; `rspq_profile` is what separates RSP
time from RDP time when that number is bad.

M2 deliberately overshot. The goal was an end-to-end authoring pipeline that an
artist can work in without touching the build, and the only honest test of that
is to push every asset in the inventory through it at once.

**M3–M8 landed together (2026-08-19).** The game is played on the set: the 26
cases are the board, the cameras follow the beat, cases open in 3D, the banker
calls, and the results are read over the player's own case lying open on the
table. Three assets were added that the inventory in section 4 did not
anticipate — `case_reveal`, `popburst` and `valueslot` — and each is explained
where it is used. What is left is not another milestone but the two hardware
questions in section 10, and a lighting pass.

## 9. Layout and conventions

See `docs/authoring.md` for the artist-facing version of this.

```
assets/
  *.png              2D UI sprites (existing)
  *.ttf              fonts (Anton, Pixel Operator)
  models/
    <name>.blend     editable source        (committed)
    <name>.glb       build input            (committed, regenerate: make models)
    <name>.png       base-colour texture    (committed)
filesystem/          GENERATED, never committed
tools/
  blender_f3d.py                 Fast64-compatible material data
  blender_build_assets.py        generates every .blend from scratch (bootstrap)
  blender_export_gltf.py         .blend -> .glb, with a material sanity check
  blender_prepare_humanoid.py    source character -> rigged, posed, dressed
  blender_costume.py             paints a character texture from the mesh
  gen_model_textures.py          the placeholder PNGs
src/scene/scene.c    Tiny3D wrapper; screens never call t3d directly
src/scene/studio.c   the set: every asset, its six cameras, and StudioDressing
docs/
```

- The DFS filesystem is flat, so **every basename must be globally unique**.
- State suffixes on variants: `case_closed`, `case_open`.
- Name mirrored geometry for the piece, not the side.
- Model textures go through `mksprite -f CI4`; `AUTO` picks RGBA16 and will not
  fit in TMEM at 64×64.
- Model textures are never loaded by our code. Each `.t3dm` names its own, and
  Tiny3D loads and caches it — which is what makes five trash props share one
  atlas at runtime as well as on disk.
- An animated model also emits `<name>.<n>.sdata` beside its `.t3dm`. Those are
  streamed from ROM during playback and must reach the filesystem uncompressed;
  `mkdfs` picks them up automatically because it packs the whole directory.

## 10. Open questions

1. What is the real triangle budget? **Answered on the wrong side of the
   question (2026-08-19): whatever it is, we are over it.** A PAL console runs
   the wide grid at 36.6 fps and the menu at 37–41, silent. See the hardware
   table in section 3. What is still open is *why* — triangles, fill rate,
   texture loads or overdraw — and that wants `rspq_profile` and an in-ROM
   way to switch parts of the set off, since every upload costs a console
   reset.
2. Do two-digit case numbers read at 24 px on a CRT? **Answered: yes.** Legible
   on a PAL console over RGB, in the wide grid shot, photographed 2026-08-19.
3. ~~Can the two "models" be full 3D characters, or do they stay billboards?~~
   **Answered: full 3D.** They are the female source character at 299
   triangles, the same cost as the host, and two of them fit. If the budget
   later says otherwise, they are the cheapest thing to demote.
4. ~~Is a shared humanoid mesh with three textures convincing enough?~~
   **Answered by circumstance, not by judgement.** A `.t3dm` names its own
   texture, so one mesh with three textures needs a C-side override that does
   not exist. Two meshes and a billboard was cheaper to build; revisit if ROM
   or RAM becomes the constraint rather than triangles.
5. ~~Author poses on the existing 31-joint rig, or hand-author low-poly poses?~~
   **Answered: the existing rig.** `--poses` writes three actions onto it. The
   rig is 31 joints against a 32 limit, which is uncomfortably close, and the
   first thing to do if a fourth character ever needs one is to strip the six
   `_twist_01` bones.
6. ~~Does anything actually want `case_open`'s lid on a bone rather than as a
   second model?~~ **Answered: yes, and it is a third model.** `case_reveal` is
   the case with a lid bone, and it exists separately from `case_closed`
   because a Tiny3D pose lives in the model's skeleton and every copy shares
   it — animating `case_closed` opens all twenty-six at once. `case_open`, the
   flat one, is now menu dressing only.
7. ~~**New:** the lighting pass.~~ **Answered (2026-08-20): two lights and a
   mood per camera.** `SceneLighting` carries an ambient term, a warm key from
   the front left and a cool fill from the other side; `studio_light_for` picks
   a mood per `StudioView` and `studio_apply_camera` blends between them across
   the same twelve-frame cut the camera uses, because otherwise a cut into the
   banker's cold corner recolours the whole room in one frame and reads as a
   fault. The ambient term came *down* to make room for the two lights — the old
   value was doing most of the lighting by itself, which is why nothing on this
   set had a lit side and a dark side. It is the only part of this game's
   presentation charged by the vertex rather than by the pixel (t3d lights on
   the RSP), so it sits behind `PerfPart_Light` and has never run on hardware.
8. **New:** the deprecated input API. `screen_playing_board_input` now calls
   `get_keys_pressed` as well as taking `get_keys_down`, so the held-button
   path has joined the list of things a `joypad_*` migration has to move.

## 11. What running it actually showed (2026-08-19)

M1 is verified: the host renders in 3D on the left of the menu with the 2D menu
drawn over it, on ares' recompiler, at 320x240. Getting there found three things
that change how the rest of the milestones should be built.

**A material-less model must set the RSP draw flags itself.** `--ignore-materials`
writes a zeroed material and `t3d_model_draw_material()` skips its whole body when
`colorCombiner == 0`, including `t3d_state_set_drawflags()`. Without it the RDP
wedges silently — no assertion, no crash dump, nothing drawn for the rest of the
run, and the screen shows uninitialised framebuffer noise. Every future draw path
(cases, studio, prizes) inherits this requirement.

**World units are Blender units x 64.** t3d uses the `int16` vertex values
directly, so the 1.8-unit host export is 115 units tall in the scene. Every
camera in section 5 needs its distances expressed in those units, and the near
plane must stay well clear of the geometry (a near plane near zero is another
silent RDP wedge). `SCENE_NEAR_PLANE` is 20.

**`--ignore-materials` costs the UVs, and it was the open art-pipeline
decision.** The converter bakes texture coordinates as `uv * texSize * 32`, and
an ignored material carries no texture size, so every UV collapsed to zero and
the host rendered as one flat colour sampled from a single texel. Three options
were on the table: ship flat-shaded characters, bake to vertex colours, or emit
Fast64-compatible material data from the export script.

**Option 3 was taken, and it was the right call by a wide margin.** See section
2. It costs one Python module of about two hundred lines and removes the
hand-written render state from `scene_model_draw` entirely, because the
converter now sets up tiles, combiners and draw flags from the material. It
also gave us textures, which the case decals and cash stacks needed anyway, and
it turned out that the brittleness worried about up front is not really there:
only about a tenth of what Fast64 writes is ever read, and the export script
checks for it before the converter can complain about it.

## 12. What building the whole set showed (2026-08-19)

Section 11 was M1. Pushing all twenty-odd assets through the pipeline found
three more things, all of the same shape as the first: a correct-looking call
that silently produces nothing.

**The alpha half of a colour combiner has no "one" input.** The RDP computes
`(A - B) * C + D` in both halves, but the alpha multiplier slot has no 1, so
passing a texture's alpha through means putting it in `D` and zeroing the rest.
Written the obvious way — `A = TEX0`, `C = 0` — alpha is 0 everywhere. Opaque
materials do not care. Cutout materials become invisible. So it presents as
"transparency is broken", and the trash billboards and the banker were missing
for an hour before the combiner was suspected.

**A tile window moves backwards through a texture.** Covered in section 6. The
first implementation set the tile origin *to* the wanted cell, which samples
`S - origin` — that is, twelve texels before the start of the texture — and
drew a blank rectangle for every case with no diagnostic at all. The give-away
was that case 1, whose origin is (0, 0), was the only one that worked.

**Animation that does not target a bone is dropped without comment.** The
converter walks glTF animation channels and looks each target up in the
skeleton's node map; anything else prints one line to stdout, which is lost in
converter noise, and produces a model with no animation chunk. Object-level
keyframes are the natural way to bob a telephone handset in Blender and they do
not work. Everything that moves has an armature.

A fourth, smaller: a single-keyframe action has zero duration and the converter
drops it, so "Idle" actions that hold a prop still are not worth authoring — the
rest pose is the idle.

**Testing changed too.** `tools/emu/n64emu.py` boots the ROM headlessly and
captures frames, and `src/main.c` calls `debug_init_isviewer()` so the ROM's
`debugf()` output — including libdragon's assertion and RSP crash dumps — is
captured from the emulator. Do not debug rendering by reasoning about it; print
from the ROM and look at the frames.

Two things now print there unprompted, and both earned their place across the
three bugs above: `studio_init` logs one line per model with its instance count,
whether it is rigged and how many animations it carries, and the frame loop
reports its own frame time every two seconds. Between them they answer "did it
load" and "is it slow" without a build cycle, which leaves only "is it drawn
where I think" — and that one is answered by a screenshot with the 2D menu
temporarily switched off.

## 13. What building the game on the set showed (2026-08-19)

Sections 11 and 12 were about getting pixels on screen. This one is about the
gap between a set that is dressed and a game that is played on it, which turned
out to be where most of the real work was.

**A rigged model has one pose, and every copy of it shares that pose.** This is
the single fact that shaped the most decisions here. It is why `case_reveal` is
a separate model from `case_closed` rather than an animation on it; why only one
assistant is drawn during a reveal instead of both; and why a pressed deal
button is an offset on its matrix rather than the dome's `Press` action, which
would press both buttons at once. Any time the answer looked like "animate one
of them", the answer was actually "draw a different model, or move the matrix".

**Scrubbing an animation to a fraction of its length crashes.** It is a
tempting idea for a beat whose length the game already knows — the lid should
be exactly as far open as the reveal is far through — and it cost an
exception dump. `t3d_anim_set_time` only moves the clock; making it evaluate
the pose means `t3d_anim_update`, which walks the keyframe stream and divides
by the gap between the two keyframes it lands between. Seek near the end of a
clip and that gap is zero: floating-point divide by zero, blank screen. Play
one-shots normally and rewind them.

**An atlas anchor is the largest offset, not the last cell.** Section 6's rule
that a tile window moves backwards is right, and the value board found the
sharper version of it. With twenty-three cells in two columns, the last cell in
reading order is in the *left* column — and a window anchored there cannot
reach anything in the right column. The anchor has to be the cell with the
largest offset in both axes, which here is the spare twenty-fourth.

**A set that outlives its screens keeps its dressing.** Loading the studio once
into `State` is right — it stops a screen change reloading twenty models — but
it means the menu inherited whatever the last game left behind, which after a
finished game is a board with no cases on it. Every screen that shows the set
now resets the dressing. This is the general hazard of moving state up a level,
and there was no compile error and no assertion, only a wrong-looking menu.

**Geometry and UI have to agree about which way is up.** The case grid was
numbered from the bottom row and its short row was centred, while the cursor's
own 4×7 grid numbers from the top and left-aligns. Both were internally
consistent and the result was a D-pad that went somewhere other than where it
pointed — reported by a player, not by a test, because nothing in either half
was wrong on its own.

**A bone that drives half of what it should looks like the whole object is
deforming.** The case lid was built as the front half of a box and the body as
the back half, so the two met at y = 0 and every vertex on that plane was as
much lid as body. `bind` assigns one bone per vertex, so half the lid ended up
weighted to the root -- and the lid then stretched open rather than swinging,
which reads as the entire case deforming into an open shape. The lid is now a
separate slab with a gap between it and the body, so the weighting is
unambiguous. The general rule: if two parts move relative to each other, they
must not share a plane.

**A prize comes out the way the lid went.** Once the lid fell forward, the
prize rising vertically out of the case was climbing out of the back of its own
lid. It travels along Z now, with just enough lift to clear the lip, and it
starts behind the hinge rather than level with it -- otherwise the two pass
through each other while the lid is still swinging. The flash follows the same
line at about two thirds the speed, so the prize pulls away from it: at this
distance there is no other depth cue, and that parallax is most of what sells
the prize as coming *out* rather than as appearing in front.

**Three hinges before one read.** The animation being correct is not the same
as the animation being visible, and the first two versions were both correct.
Hinged at the top the lid swings up into the camera, which is almost pure
foreshortening -- it changes size rather than appearing to move. Hinged at the
left it swings into the assistant standing on that side and ends edge-on: a
one-pixel sliver behind a person. Hinged at the bottom, falling towards the
viewer, the whole face of the lid rotates through the frame. Rendering the
action straight out of Blender is what settled it, in about a minute; three
rounds of squinting at emulator screenshots had settled nothing.

**A decal needs clearance measured in scene units.** The case number plate was
authored 0.062 Blender units off a face that ends at 0.055 — seven thousandths
of a unit, which is four tenths of a scene unit, which is far below what a
16-bit depth buffer can resolve at four metres. The plate and the case face
fought, and because a quad is two triangles the winner changed across the
diagonal, so every case in the grid looked *sheared in half*. It presents as a
geometry problem, or as affine texture mapping, and is neither. The far plane
came down from 3000 to 1200 at the same time: the set is 768 units across and
the furthest thing any camera looks at is about 530, so the rest of that range
was depth precision being given away for nothing.

**One shared interface is what kept the rules out of the renderer.** Everything
the set knows about the game arrives through `StudioDressing`: a plain value,
no pointers, filled from a `NoDealGame` once a frame and read during placement
rather than reacted to. Nothing under `src/scene/` includes `src/logic/`, and
adding a way for the set to react to the game means adding a field rather than
an include. It is also why there is no event to miss and no ordering to get
wrong when a beat is skipped.

## 14. What a polish pass showed (2026-08-20)

Sections 11 to 13 were about getting the game onto the set. This one is about
how it *reads*, and almost everything in it was found by looking at a captured
frame rather than by reasoning about the code.

**Half of a presentation bug is a thing that is not there at all.** Three of
them, all silent:

- The settings screen's panel was drawn with `rdpq_set_mode_fill`, and fill mode
  writes no depth whatever the Z bits say. Since section 6a of
  `docs/v2-performance.md` moved the 2D pass in front of the set, "on top" is
  depth — so that panel had simply not existed for as long as the reordering
  has, and its rows were being read against a lit studio floor with a person
  walking through them. `src/ui/panel.c` is now the only place that decides what
  a panel is.
- A caret built out of `rdpq_fill_rectangle(x0, y0, x1, y0)` is zero pixels tall.
  The far edge is exclusive.
- A sprite drawn after any text comes out as a silhouette in that text's colour,
  because `rdpq_font` sets its own combiner from inside its atlas block and
  nothing puts the standard one back. The button glyphs arrived as ten
  perfectly shaped grey buttons.

**The audience was in the wrong half of its own texture, and heights are the
wrong way to work out which half.** The cases stand 2.34 units up a 4.5 unit
wall, which says the crowd belongs below row 31 — and the wall is two units
further from the camera than the board is, so perspective puts the case tops at
texture row 22 instead. Measured off a frame: rows 1 and 36 land at screen rows
32 and 95. The whole audience was behind the board.

**A framing has to be checked against where the host is standing.** He is at
z = 1.35 on the menu, in the middle of the front of the room, and two of the
four menu shots went through him — one with the lens half a metre from his
chest. There is no substitute for the capture.

**A beat that plays off camera is not a beat.** The telephone rang for a
hundred and fifty frames while the camera was in the banker's office, so the one
level-shaped cue in the game and the handset animation authored for it both
happened where nobody could see them. It is three shots off the same counter
now. Then the shot had no visible telephone in it, because the prop is a
thumbnail from the offer camera — so the offer camera gained a second framing,
and the prop moved forward and grew by a quarter. An oversized prop is what a
television set does about exactly this.

**Prompts are the cheapest polish in the game.** Every prompt was prose; they
are the controller's own coloured buttons now, out of one 64x32 atlas, laid out
exactly because `rdpq_text_printn` returns its pen advance. One texture load per
row.

What is *not* answered here is what any of it costs. Every frame in this pass
came out of `ares`, which cannot price a frame; the second light is the only
change with a per-vertex cost and it is the first thing to switch off if a
console session comes back short.
