# AGENTS.md

Guidance for AI coding agents (and humans) working on **No Deal** — a "Deal or No
Deal" game for the Nintendo 64, written in C against
[libdragon](https://github.com/DragonMinded/libdragon)'s **`preview`** branch.

Read this before changing code. The project is small (~2k lines of C) but it has
several conventions that are invisible until you break them.

## Build

```bash
make            # -> no-deal.z64 (region-free)
make test       # host-side tests for the rules; no N64 toolchain needed
make models     # regenerate assets/models/*.glb from .blend (needs Blender)
make textures   # regenerate the placeholder model textures (needs Python + PIL)
make blends     # regenerate every .blend from scratch -- DESTRUCTIVE
make songs      # merge assets/music/<song>/*.mid into <song>.mid (needs Python)
make bank       # trim a SoundFont to the instruments the songs play (needs Python)
make auditions  # render the music through candidate SoundFonts (needs fluidsynth)
make preview MODEL=banker   # render one model flat, to look at (needs Blender)
make silhouette # pose the humanoid and rewrite banker.png (needs Blender)
make emu        # boot the ROM headlessly and capture frames
make clean
```

No environment setup is needed. The Makefile finds the libdragon prefix itself:
it honours `N64_INST` if already exported (which is how `libdragon make` works
inside its container) and otherwise probes `~/.local/n64_inst`, `~/n64_inst`,
`/opt/libdragon`, `/opt/n64_inst`, `/usr/local/n64_inst`, `/n64_toolchain` for
`include/n64.mk`. Pass `make N64_INST=/path/to/prefix` for anything else. See
`README.md` for installing the toolchain.

**libdragon `preview` is required**, not `stable` — the code uses `rdpq`,
`rdpq_font`, `rdpq_text_printf`, and `rdpq_sprite_blit`.

Do not add a build system, package manager, or dependency. The Makefile plus
`n64.mk` is the whole story.

**Dependency files are found recursively, and must stay that way.** Objects mirror
the source tree, so `src/screens/screen_menu.c` writes its `.d` to
`build/screens/screen_menu.d`. A non-recursive `$(wildcard $(BUILD_DIR)/*.d)` misses
every source below the top level, so editing a shared header rebuilds `src/game.c`
and nothing else — and the ROM then runs, silently, with stale objects compiled
against the old header.

## Layout

| Path | Role |
|---|---|
| `src/logic/nodeal.c/.h` | **The game rules.** Platform-independent; see below. |
| `src/ui/money.c/.h` | Formats prize values for display (owns the `$$` escaping). |
| `src/ui/grid.c/.h` | Screen-space grid layout and cursor movement. |
| `src/ui/panel.c/.h` | The panels every screen reads its text against. One place, on purpose. |
| `src/ui/prompt.c/.h` | Button prompts: a controller glyph and the word it does. |
| `src/main.c` | Frame loop only. Almost never needs to change. |
| `src/game.c/.h` | Init, and the top-level dispatch to the active screen. |
| `src/state/state.c/.h` | `State`: which screen is active + one state pointer per screen. |
| `src/screens/screen_*.c/.h` | One screen each: menu, playing, high scores, settings. |
| `src/screens/views/playing/view_*.c/.h` | Sub-views of the playing screen (grid rendering + cursor input). |
| `src/scene/scene.c/.h` | Tiny3D wrapper: camera, lighting, models, instances, animation. |
| `src/scene/studio.c/.h` | The set: every 3D asset, its six cameras, and where each is drawn. |
| `src/rendering.h` | Screen and box-sprite dimensions. |
| `src/fonts.h` | Font id and the `FONT_SIZE_*` aliases. |
| `tests/test_nodeal.c` | Host tests for `src/logic` and `src/ui`. |
| `assets/` | Source art (PNG/PSD) and the TTF. Checked in. |
| `assets/buttons.png` | The controller glyph atlas, from `tools/gen_ui_sprites.py` (`make sprites`). |
| `assets/models/` | `.blend` sources, committed `.glb` build inputs, textures. |
| `tools/*.py` | Headless Blender scripts, and the audio pipeline (see below). |
| `src/audio/sound.c/.h` | The sound layer: music, stings, effects, the channel budget. |
| `docs/v2-presentation.md` | The 3D plan: renderer choice, limits, assets, milestones. |
| `docs/v2-audio.md` | **Read this before touching sound.** Engine choice, channel budget, cue sheet. |
| `docs/v2-performance.md` | **Read this before optimising anything.** What the frame is actually spent on, measured on a console. |
| `src/perf.c/.h` | The in-ROM profiler: frame segments, the RDP's own counters, and the sweep. |
| `src/autoplay.c/.h` | Plays the game unattended, so a console session visits all six cameras. |
| `src/video.c/.h` | The video mode: 4:3 and the two ways to do 16:9. |
| `src/expansion.c/.h` | Expansion Pak detection, and an honest account of what it buys. |
| `assets/music/` | Per-part MIDI from Ableton, the merged SMFs, the SoundFont bank. |
| `assets/sfx/` | One-shot `.wav` sound effects. |
| `docs/authoring.md` | **Read this before touching art.** What a .blend must contain. |
| `filesystem/` | **Generated** ROM filesystem. Never commit or edit; `make clean` deletes it. |

## The one architectural rule

**`src/logic/` is the game; everything else is how it looks.**

`src/logic/nodeal.h` must never include libdragon, rdpq, or anything else
platform-specific — that is what lets `make test` build it with the host
compiler and what keeps the rules testable. If you find yourself wanting a
sprite, a pixel coordinate, a frame counter, or an rdpq escape code in there,
it belongs on the presentation side instead. Two concrete precedents:

- Box **positions** are not stored anywhere. `src/ui/grid.c` computes them from
  a cell index, so the same box lays out differently per phase with no state to
  keep in sync.
- Prize **strings** are not stored anywhere. The rules hold `int prizeValue`;
  `money_format` renders it, doubling the `$` for rdpq.

A consequence worth relying on: **nothing in the rules allocates.** `NoDealGame`
is a plain value you can copy with `=` or `memcpy`, holds no owned pointers, and
needs no teardown. Keep it that way — the layer it replaced hand-transferred
`strdup`'d strings between two arrays and was a double-free waiting to happen.

Actions (`nodeal_open_box`, `nodeal_accept_deal`, ...) validate themselves and
return `false` when illegal, so a view may call them optimistically instead of
duplicating the rules to decide whether a button press is allowed.

## The frame loop

`main.c` runs, every frame, in this order:

1. spin on `display_get()`
2. `rdpq_attach()`
3. `game_update()` → `screen_*_update()`
4. `game_draw()`, which is `scene_frame_begin()` (**this clears the
   framebuffer**, so screens must not), then the **2D pass**, then the 3D one
5. `rdpq_detach_show()` (this also handles vsync — never add `wait_ms`)
6. `game_update_input()` → `screen_*_input()`

**The 2D pass runs before the 3D one, and that is worth a quarter of the
frame.** It is the single least obvious thing in this codebase, so before
moving it back, read `docs/v2-performance.md` section 6a. The short version:
`rdpq_font` uploads its glyph atlas by replaying a recorded rspq block; running
a block switches the RDP's command buffer, which cannot happen until the RDP
has consumed the one it is on; and asked for after the set has been queued that
is a five-millisecond wait with the CPU stalled and the RDP then idle. Between
the depth clear (which already fences the RDP) and the first model it costs
nothing.

Because the HUD is drawn first, **"on top" is depth, not draw order**:
`scene_begin_2d_depth()` writes the nearest depth there is and the set fails
against it. Three consequences bite anyone who touches the 2D pass:

- A **panel must not be drawn in fill mode.** Fill is a different cycle type
  and writes no depth whatever the Z bits say, so the set paints over it.
  `scene_slab()` picks the right one for the order in force.
- **`rdpq_font` resets the whole render mode from inside its atlas block**, so
  the depth override has to be re-applied *after* it. libdragon's hook is the
  `custom` callback on a font style, and `game_register_font` puts one on every
  style of every face.
- **The outlined display face has no alpha compare**, so its transparent texels
  would write depth and punch a rectangle out of the scene behind every
  heading. The same callback gives it a cutout at threshold one.

Input is polled *after* drawing, so a state change made in `input` is first
rendered on the following frame. Timing is expressed in frames, not
milliseconds (e.g. `bankerOfferDelay = 120` is "about two seconds").

## Screens

Every screen implements the same six functions —
`screen_x_create`, `_init`, `_destroy`, `_update`, `_draw`, `_input` — where
`create` allocates and zeroes the state, `init` loads assets, and `destroy`
frees both. `state_change_screen()` destroys the outgoing screen before
creating the incoming one, so screen state does not survive a screen change.

Adding a screen means touching **six** places; there is no registry:

1. the `Screen` enum in `src/screens/screen.h`
2. the `State` struct in `src/state/state.h`
3. three switches in `src/state/state.c` (`create` / `init` / `destroy`)
4. three switches in `src/game.c` (`update` / `draw` / `input`)

Screens navigate by calling `game_change_screen(ScreenFoo)`, which is why
screen `.c` files include `../game.h`.

## The playing screen

`screen_playing` is a second state machine nested inside the screen: a
`PlayingView` (`View_SelectingBox` → `View_OpeningBoxes` → `View_BoxReveal` →
`View_BankerOffer` → `View_FinalBoxReveal` → `View_GameOver`). It is
presentation only — the rules' own phases live in `NoDealGame` and are queried,
never mirrored — and the beats that exist purely to show something have no
counterpart in the rules at all.

Four things about it are load-bearing:

- **Views mutate `ScreenPlayingState` directly** and return nothing. View
  transitions are inferred afterwards by diffing the state: e.g.
  `screen_playing_input` snapshots `game.totalOpened`, calls
  `view_playing_input`, and moves to `View_BoxReveal` if the counter grew. If
  you add an action to a view, the view change belongs in
  `screen_playing_input`, not in the view.
- **All view setup goes in `screen_playing_change_view`**, keyed on the new
  view. Never assign `view` directly to advance the game.
- **A slot is a cell is a box index, for the whole game.** There is one 4x7
  grid of 26 cells and it never re-lays-out: a case is a physical object in a
  physical place, so opening one leaves a permanent hole and the cursor steps
  over it (`grid_move_cursor_masked`). The two grids of the 2D game, which
  renumbered every cell whenever a box was opened, are gone.
- **`screen_playing_dress` is the only place the rules meet the set.** It reads
  a `NoDealGame` and writes a `StudioDressing`, which is a plain value with no
  pointers; nothing under `src/scene/` includes `src/logic/`. Adding a way for
  the set to react to the game means adding a field there, not an include.

Timed beats are all skippable. The camera moves exist to give the game a pulse,
not to make a player who knows the rules sit through them, so `View_BoxReveal`
and the banker's thinking time both end early on a button press.

**One beat is three shots and still one counter.** `View_BankerOffer` runs the
phone ringing on the contestant's table, then the cutaway to the man who
answered it, then the table again with the number on it — and all three come off
`bankerOfferDelay`, with `screen_playing_banker_ringing` the single test the
camera, the set dressing and the caption key off. A second counter would be a
second thing a skip has to unwind, and `src/autoplay.c` waits this one out.
Anything else that wants a beat in two halves should do it the same way.

The result of a finished game goes on the session board from the `View_GameOver`
case in `screen_playing_change_view`, which is the one place that has already
worked out what the player actually walks away with. The board lives on `State`
because that outlives screens; there is no persistence of any kind in this game.

## Conventions that will bite you

**Every `rdpq_text_printf` starts with `^00`.** That is rdpq's style selector
(style 0 = white, style 1 = yellow, both registered in `game_init`). Text
without it inherits whatever style ran last.

**Escape `$` as `$$` in text.** rdpq treats `$` as a font-selection escape, so
money goes through `money_format` (`src/ui/money.c`), which doubles it. Prize
strings printed any other way will eat characters.

**Prompts are glyphs, not prose.** `ui_prompt_row` (`src/ui/prompt.h`) takes
`{button, label}` pairs and draws the controller's own coloured buttons beside
the words. Two things about it are load-bearing. It lays a row out *exactly*,
because `rdpq_text_printn` returns the pen advance — so pass one prints the
words and records where each glyph goes, and pass two uploads the atlas once
and draws a rectangle per glyph, which is one texture load for the row instead
of one per glyph. And it calls `scene_2d_restore()` first, because **`rdpq_font`
leaves its own combiner behind**: a monochrome face is drawn as the style's
colour multiplied by the glyph's alpha, and nothing puts the standard combiner
back, so a sprite drawn after any text comes out as a flat silhouette in that
text's colour. The first build of this drew ten perfectly shaped grey buttons.

**The 2D pass is priced by how many calls it makes, not by how many pixels it
fills.** Every `rdpq_text_*` call replays `rdpq_font`'s atlas block, and every
panel ends with a full `rdpq_set_mode_standard` that rdpq's autosync brackets
with a pipeline sync; both drain the RDP of whatever is queued. On a PAL console
this took the menu from 49.92 fps to 47.5 for three list rows drawn separately,
three prompt labels drawn separately and five decorative rectangles. Draw a list
in one call with newlines, a prompt row in one call on tab stops
(`ui_prompt_row`), and a screen's panels inside one `ui_panel_group_begin` /
`_end`. Fill is the cheap half.

**A panel is not a fill rectangle, and `src/ui/panel.c` is the only place that
knows it.** Fill mode is a different cycle type and writes no depth whatever the
Z bits say, so a panel drawn that way in the early 2D pass is painted straight
over by the set. The settings screen hand-rolled `rdpq_set_mode_fill` and its
panel was simply not there — the rows were read against a lit studio floor for
as long as that screen has existed. Go through `ui_panel`, `ui_panel_accent` or
`ui_panel_bar`.

**`rdpq_fill_rectangle` is exclusive on the far edge.** A rule written
`y0..y0` is zero pixels tall and draws nothing, with no error. Every one-pixel
rule in this game is `y0..y0+1`.

**"Drawn later" wins, because the 2D pass claims depth rather than sorting.**
Two HUD elements that overlap are not blended and not z-sorted: the second one
covers the first. That is how a prompt strip at the bottom of a 180-line frame
came to paint over the last row of the menu, and it is why any list that has to
fit a short frame hangs from the bottom of the space rather than the top of it.

**There are three fonts, and the `FONT_SIZE_*` aliases now really differ.**
`FONT_ID_DISPLAY` is Anton at 28px with a 1px outline (headings, the logo),
`FONT_ID_UI` is Pixel Operator Bold at 16px (everything the player reads), and
`FONT_ID_SMALL` is Pixel Operator at 8px (the prize board's 26 rows). The two
Pixel Operator faces are raster fonts and are converted `--monochrome` at the
size they were drawn for; converting them at any other size, or with
antialiasing, produces grey mush. `src/fonts.h` is the whole map.

**Styles are per font, not global.** `rdpq_font_style` registers a style on one
font; `game_register_font` therefore applies the same four-colour palette
(`FONT_STYLE_WHITE` / `_HIGHLIGHT` / `_DIM` / `_MONEY`) to each face, so that
`^02` means the same thing whichever id is drawing it.

**Never pass a user string as the format argument.** Use
`rdpq_text_printf(..., "^00%s", str)`, never `"^00" str`.

**A box holds money or a joke item, never both.** `prizeValue > 0` with
`trashName == NULL` means money; `prizeValue == 0` with `trashName` set means a
trash box. Every display path has to handle both, and the trash name is a
pointer into a static table, so it is never freed.

**The input type is the deprecated one.** `struct controller_data` from
`controller_init` / `controller_scan` / `get_keys_down` threads through every
screen and view signature; the build warns about it. Migrating to the modern
`joypad_*` API is a legitimate improvement but it is a **cross-cutting** change
— every `_input` function's signature at once, not one file.

**Buttons:** A selects/opens, B goes back, Start confirms. On the banker offer,
Start is Deal and B is No Deal, and No Deal requires a second B press to
confirm (`noDealConfirmNeeded`).

## 3D

Read `docs/v2-presentation.md` before doing 3D work; it records why Tiny3D was
chosen over libdragon's OpenGL, the verified hardware limits, and the milestone
order. Read `docs/authoring.md` before touching an asset. What follows is the
list of things that will otherwise cost you an afternoon — most of them already
have.

- **Materials carry Fast64 data, and we write it.** Tiny3D's importer reads its
  render state out of an `f3d_mat` object in the glTF material's `extras`, and
  hard-errors without one. `tools/blender_f3d.py` writes that object; every
  material in every `.blend` must have one, and `tools/blender_export_gltf.py`
  checks before exporting so the failure names the object rather than being a
  C++ exception. The converter then sets up combiners, tiles and draw flags
  itself, and records a `rom:/<name>.sprite` path that Tiny3D loads and caches
  at runtime — so two models sharing a texture atlas share one copy of it.
- **`--ignore-materials` is not an option, whatever it looks like.** It writes a
  zero-initialised material, with two silent consequences. First,
  `t3d_model_draw_material()` gates its whole body on `colorCombiner != 0`,
  including the `t3d_state_set_drawflags()` call that tells the RSP which vertex
  attributes to emit — without which **the RDP wedges: no assertion, no crash
  dump, nothing drawn for the rest of the run**, and the screen shows
  uninitialised framebuffer noise. Second, the converter bakes UVs as
  `uv * texSize * 32` and an ignored material has no texture size, so every UV
  collapses to zero and the model renders as one flat colour. Both were worked
  around for a while; the fix was to stop using the flag.
- **The alpha half of a colour combiner has no "one" input.** The RDP computes
  `(A - B) * C + D` in both halves, but the alpha multiplier slot cannot be 1,
  so passing a value through unchanged means putting it in `D` and zeroing the
  rest. Written the obvious way — `A = TEX0`, `C = 0` — alpha is 0 everywhere,
  which is invisible for cutout materials and harmless for opaque ones. It
  presents as a transparency bug rather than a combiner bug.
- **A tile window moves backwards through a texture.** The RDP addresses a
  texture as `S - origin`, so raising the tile origin samples *earlier* in it.
  Models that pick a cell out of an atlas at draw time — case numbers, button
  labels — are therefore authored with their UVs on the **last** cell they will
  ever need, and the window slides back from there. Authored on the first cell
  instead, they sample out of range and draw nothing at all, with no error
  anywhere. `scene_atlas_window` and the `SCENE_*_ANCHOR_*` constants in
  `src/scene/scene.h` are one half of that agreement; `tools/blender_build_assets.py`
  is the other, and the two sets of numbers have to stay equal.
- **Animation is skeletal or it does not exist.** The converter reads glTF
  animation channels that target a bone and silently drops every other kind, so
  an object-level keyframe in Blender converts cleanly and animates nothing.
  Even the telephone has a two-bone rig. A model with an armature must also be
  drawn through a `T3DSkeleton` even when nothing is animating it, because its
  rest pose lives in the skeleton rather than in the vertices. A model with
  animation also emits `<name>.<n>.sdata` files beside the `.t3dm`, which are
  streamed from ROM at playback time and must reach the filesystem uncompressed.
- **World units are not Blender units.** `gltf_to_t3d` stores positions as
  `int16` equal to Blender units × `--base-scale` (64), and t3d uses those
  integers directly as world units. A character exported 1.8 Blender units tall
  is **115 units tall in the scene**, so cameras belong tens or hundreds of units
  away — `SCENE_UNITS_PER_BLENDER_UNIT` in `scene.h` records the factor. The
  ±512 Blender-unit limit still applies at authoring time and the export script
  enforces it.
- **Keep the near plane well clear of the geometry.** A near plane near zero
  makes t3d emit triangles whose screen coordinates overflow, which is another
  way to wedge the RDP silently. `SCENE_NEAR_PLANE` is 30 units.
- **There is no instancing.** 26 briefcases means one mesh and 26 matrices, not
  26 models. `scene_model_draw_all` walks the model's objects and applies each
  material once for the whole batch; calling `t3d_model_draw` per copy instead
  re-uploads the texture to the RDP twenty-six times a frame.
- **The set is owned by `State`, not by a screen.** `studio_init` runs once in
  `state_create`, before the first screen exists, and screens reach it through
  `game_studio()`. It used to live in `ScreenMenuState`, which meant pressing
  Start threw away twenty loaded models and reloaded them, because
  `state_change_screen` destroys the outgoing screen first.
- **A screen picks a camera, not a camera position.** `studio_camera_set` takes
  one of six `StudioView`s and is safe to call every frame; the studio owns
  where that view is, how it drifts, and the twelve-frame eased blend when it
  changes. Camera placement happens in `studio_update`, not at draw time,
  because t3d advances its buffered viewport slot inside `t3d_viewport_attach`
  — a camera set after that lands on the *next* frame.
- **Every placement carries a mask of the views it appears in.** The banker
  cutaway draws three models; the wide shot does not draw the props scattered
  on the table for the menu. `studio_place_everything` writes only the visible
  ones and shortens each model's instance run, which is also how a case leaves
  the grid: matrices are packed to the front and `visibleCount` shortened,
  never branched over per copy. `Studio.caseNumber[]` is the parallel table
  that tells the number callback which case a packed matrix belongs to.
- **The C buttons on the menu walk all six cameras** and hide the 2D menu while
  they do. Framing a camera otherwise means playing far enough into a game to
  trigger it.
- **One view can be several shots, and `studio_begin_cut` is what makes that
  free.** The menu is four framings on a timer and the offer camera is two with
  a ramp between them, and neither is a new `StudioView` — which matters,
  because a new view would mean revisiting every placement mask. Anything that
  changes what the live camera is looking at calls `studio_begin_cut` first: it
  captures the outgoing shot *and* the outgoing lighting, so a framing change
  blends exactly like a view change.
- **Lighting is per camera and rides the cut.** `scene_set_lighting` takes an
  ambient term and two directional lights, `studio_light_for` picks a mood per
  view, and `studio_apply_camera` blends between them over the same twelve
  frames. `direction` is the direction the light *travels*. Without the blend, a
  cut into the banker's cold corner changes the colour of the whole room in one
  frame and reads as a fault. The second light is the one thing in this game's
  presentation charged by the *vertex* rather than by the pixel — t3d lights on
  the RSP — so it is behind `PerfPart_Light` and is unmeasured on hardware.
- **A framing has to be checked against what is actually placed, and against
  where the host is standing.** He is at z = 1.35 on the menu, in the middle of
  the front of the room, so a camera that looks at the table or the board from
  the room's centre goes through him: two of the four menu shots did, and one of
  them had the lens half a metre from his chest. The menu also does not place
  the left-hand show model or the large cash stack, which were taken off it for
  frame time.
- **A pose belongs to a model, not to a copy of it.** Every instance shares one
  skeleton, so one of twenty-six cases cannot open on its own. Wanting one copy
  of something to move means a second model (`case_reveal` beside
  `case_closed`) or a moved matrix (a pressed deal button), never an animation.
- **Do not scrub an animation to a fraction of its length.** It is the obvious
  way to tie a lid to a beat whose length the game knows, and it crashes:
  `t3d_anim_set_time` only moves the clock, and making it evaluate the pose
  means `t3d_anim_update`, which divides by the gap between the keyframes it
  lands between. Near the end of a clip that gap is zero — a floating-point
  divide-by-zero exception and a blank screen. `scene_anim_rewind` and normal
  playback is the supported path.
- **An atlas anchor is the cell at the largest offset, not the last one used.**
  The sharper version of the backwards-window rule, found by the value board:
  with twenty-three cells in two columns the last cell in reading order is in
  the *left* column, and a window anchored there cannot reach the right one.
- **Depth defects can be hardware-only.** The banker's office backdrop sat a
  tenth of a Blender unit -- six scene units -- proud of the left wall and fought
  the audience painted on it, on a console, having looked correct under `ares`
  throughout. An emulated RDP resolves depth more kindly than the real one,
  whose sixteen bits are not spread evenly over the near-to-far range. Anything
  parallel to and near another surface wants tens of scene units between them,
  and wants checking on hardware.
- **A decal needs real clearance, not a hair.** The depth buffer is 16 bits
  spread over the whole near-to-far range, so "just in front of" a surface has
  to be measured in scene units, not in the fraction of a Blender unit that
  looks right in the viewport. The case number plate sat four tenths of a unit
  proud of the case face and z-fought with it; because a quad is two triangles,
  the winner changed across the diagonal and every case in the grid appeared to
  be *sheared in half*. It reads as a geometry or a texture bug and is neither.
  Keep `SCENE_FAR_PLANE` no larger than the set needs, for the same reason.
- **rdpq cannot see t3d's triangles.** t3d feeds the RDP from the RSP, so rdpq's
  state tracker does not know the RDP is busy and will not insert its usual
  syncs. `scene_begin_2d()` issues `rdpq_sync_pipe()`/`rdpq_sync_tile()` before
  touching RDP state for the 2D pass, and `scene_atlas_window()` syncs before
  changing a tile mid-batch; jam projects that skip this report crashes on real
  hardware.
- **A primitive colour is not one of them.** The RDP interlocks four attributes
  by itself -- prim colour, prim depth, scissor, tile size -- so
  `scene_prim_color()` needs no sync, libdragon says so in one line above
  `rdpq_set_prim_color`, and Tiny3D sets it per material with none. This file
  and three comments used to say the opposite.
- **An rspq block replayed after t3d has been drawing costs five milliseconds.**
  Not a figure of speech: a recorded block containing one filled rectangle
  costs exactly what a glyph costs, which is how this was found. Running a
  block switches the RDP's command buffer, and that cannot happen until the RDP
  has consumed the buffer it is on -- so it is a wait for however much of the
  set is queued, with the CPU stalled and the RDP then idle. It reads as a
  fill-rate problem and is the opposite of one: RDP *busy* goes **down** while
  the frame gets **longer**. Anything that replays a block belongs at the top
  of the frame, where the depth clear has just fenced the RDP.
- **The counters do not mean what their names suggest.** `DP_BUSY` is the
  closest thing to RDP activity; `DP_PIPE_BUSY` counts from the first command
  to the following `SYNC_FULL` and keeps counting while the RDP is idle, so it
  is the gross span of the drawing and not the fill-rate number. `span - busy`
  is the starvation gap, and it is the signal that separates a frame short of
  fill from a frame short of commands.
- **Bilinear filtering and dithering are free**, at 30 and 40 µs measured on a
  console. There is no picture to trade away there; do not offer to.

Also note `bpy` collections return a **fresh Python wrapper on every access**, so
`node is saved_node` is `False` for the same node. The Blender scripts compare by
name; doing otherwise silently deletes the wrong datablock.

## Assets

Read `docs/authoring.md` before changing any 3D asset; it is the artist-facing
half of the 3D section above.

The ROM filesystem is generated from `assets/` by the Makefile — PNGs become
`.sprite` via `mksprite`, and the three TTFs become `display.font64`,
`ui.font64` and `small.font64` via `mkfont` (note the renames; `mkfont` names
its output after its input, so each rule moves it). Drop a new PNG
in `assets/` and it is packed automatically; no Makefile edit needed. Load with
`sprite_load("rom://name.sprite")` and free with `sprite_free`.

`assets/buttons.png` is 64x32 rather than 64x64 for one reason: `AUTO` picks the
format, and the worst it can pick for that image is RGBA16, which at 64x32 is
exactly the RDP's 4 KB of texture memory and therefore still uploadable in one
piece. (It picks CI4, at 3 KB with the palette.) A 64x64 UI atlas would need a
Makefile rule of its own to force the format. `make sprites` regenerates it;
`make textures` is the *model* textures and writes somewhere else.

Model assets go through a second set of rules: `assets/models/*.png` becomes a
`.sprite` at `--format CI4` rather than `AUTO` (a 64x64 CI4 texture is 2 KB of
pixels plus a 2 KB palette, which is the RDP's entire texture memory, and AUTO
picks RGBA16 and does not fit), and `assets/models/*.glb` becomes a `.t3dm`.
Model textures are never loaded by our code -- each `.t3dm` names its own, and
Tiny3D loads and caches it.

`.psd` files are the editable originals and are not part of the build. The
stale `assets/*.sprite` files predate the pipeline and are ignored — sprites are
always regenerated from the PNGs.

The bundled fonts are Anton (SIL OFL 1.1) and Pixel Operator (CC0); keep
`assets/Anton-OFL.txt` and `assets/PixelOperator-CC0.txt` alongside them and
preserve the README credits if you touch the fonts.

## Audio

The game makes no sound yet; `docs/v2-audio.md` is the plan, and the authoring
pipeline in it is already built. Read it before writing any audio code. The
short version of what will otherwise cost you an afternoon:

- **Music is MIDI, not a tracker module.** libdragon `preview` ships a
  SoundFont2 synth (`sf64.h`, `sf64_synth.h`) and a Standard MIDI File player
  (`mid64.h`), and `audioconv64` converts `.sf2` and `.mid` directly. Twenty-six
  seconds of four-part music is 2,477 bytes of ROM because the sequence carries
  only notes; every instrument comes from one shared bank.
- **`tools/mid_merge.py` exists because Ableton's clip export is not usable
  as-is.** It writes format 0, PPQN 96, every part on MIDI channel 0, and **no
  tempo event at all** — and `mid_convert` keeps Set Tempo and drops every other
  meta event, so a merged file without one plays at the wrong speed with no
  error. The merger writes the tempo from the song's `bpm.txt`, spreads parts
  across channels in filename order (hence `1_bass`, `2_guitar`), and routes
  anything named like drums to channel 9, where General MIDI keeps percussion.
- **A mid-track end-of-track marker truncates the file.** Merging MIDI by
  concatenating parsed tracks keeps each part's `FF 2F 00` and strict readers
  stop at the first one; `audioconv64` says `ERROR: track length mismatch` and
  fluidsynth just renders a short file.
- **One `mixer_try_play()` per frame is not enough** once Tiny3D is drawing. The
  mixer is an rspq overlay exactly like t3d's microcode, and jam entries that
  render heavily call it several times a frame around the 3D pass.
- **A stereo `wav64` occupies two consecutive mixer channels** and it is
  forbidden to touch `ch+1` until it stops. Keep sound effects mono.
- **A "voice" is a region, not a note.** SF64 starts every region of a preset
  that matches the key, so a two-layer patch costs two mixer voices per note and
  a thirteen-note arrangement can need twenty-two. `MAX_LAYERS` in
  `assets/music/bank.recipe` is the cheapest polyphony there is; under-reserving
  steals voices, and what it steals is whatever the mixer picks next.
- **Sound effects stream rather than preload**, and `src/audio/sound.c` says why
  at length: libdragon's preload path asserts on any sample whose length does
  not leave its buffer sixteen-byte aligned, which our generated files could
  satisfy and a replacement dropped into `assets/sfx/` could not.
- **`tools/compose_cues.py` writes the music that nobody wrote by hand**, as
  per-part MIDI in the same shape Ableton exports, so `make songs` merges it
  identically and any single cue can be replaced without touching the others.
- **We ship four instruments, not a bank.** `make bank` trims a SoundFont to the
  presets and percussion keys the songs actually sound, which took one candidate
  from 999,459 to 35,716 bytes of SF64 while rendering bit-identical audio. It is
  an authoring step, so **re-run it whenever a song gains an instrument** — the
  missing preset is silent, not an error.
- **Two MID64 players must not share one synth.** The synth carries an absolute
  sample clock; `mid64player_stop` defers its work to a mixer event that resets
  that clock forward, while `mid64player_play` resets it to zero synchronously.
  Hand over between two sequences on one synth and libdragon asserts `sf64
  midi_target: clock went backwards`. Give each concurrent sequence its own
  synth -- they can share one bank, which is borrowed rather than owned.
- **SF64 streams every sounding voice off the cartridge and cannot be told not
  to** (`sf64_load` passes NULL load parameters, which means
  `WAV64_STREAMING_FULL`). So a bank's sample rate is a cost paid every frame a
  note is held, not just ROM: downsampling the bank to 22 kHz took the menu cue
  from 1,379 to 965 microseconds a frame. `RESAMPLE` in `assets/music/bank.recipe`.
- **Polling the mixer more often is free; playing is what costs.** One
  `mixer_try_play()` a frame and three measured the same, and the mixer with
  nothing playing costs nothing at all -- about 85 microseconds per reserved
  voice is the real figure.
- **SF64 silently drops filters, modulation envelopes and both LFOs.** A patch
  built on a filter sweep converts cleanly and plays flat, so audition banks
  with `make auditions`, which reports how many instruments each bank loses.
- **`mixer_ch_set_freq` must be called after `mixer_ch_play`**, and
  `audio_init` before `mixer_init`. `audio_init`'s second argument is a latency
  float, not a buffer count.
- **The emulator harness opens no audio device** (`tools/emu/n64emu.py` sets
  ares' `Audio/Driver` to `None` on purpose), so `make emu` cannot hear a
  regression.

## PAL

The ROM is region-free, so it boots on a PAL console — and **every timed beat
then runs a fifth slower**, because the game counts beats in frames and a PAL
console gives it fifty of them a second instead of sixty.
`BANKER_OFFER_DELAY_FRAMES = 150` is two and a half seconds on NTSC and three on
PAL. Nothing is broken by this and nothing warns about it; the game is simply
slower, everywhere, including the parts tuned by feel.

Two consequences worth keeping straight:

- **Anything converted from real time must ask the display, not assume sixty.**
  `sound.c`'s `frames_for_ms` uses `display_get_refresh_rate()` for exactly this
  reason: the menu warmup is one bar of music and has to hand over to the theme
  after 1.6 seconds on both consoles, not after 96 frames on one and 80 on the
  other. The rest of the game's beats have not been converted and are still raw
  frame counts.
- **PAL60 is offered, and is off by default.** `vi_set_timing_preset(&VI_TIMING_PAL60)`
  asks a PAL console for a 60 Hz signal, which puts the timing back where it was
  designed. libdragon is explicit that this is a non-standard extension: CRTs
  generally accept it and upscalers and capture devices often do not, so
  defaulting it on would make the game unbootable on somebody's setup for the
  sake of a refresh rate. It lives on the settings screen, behind a check that
  the console is actually PAL, and it is applied rather than saved because
  nothing in this game persists anything.

## The emulator is not a performance reference

`ares` reports this game's shots at about 16 900 µs — at vsync. A PAL console
does 24 000 – 29 000 µs of work on the same shots, so **`ares` is roughly 1.6×
optimistic and the error runs the wrong way**. It is fine for "does it draw",
"does it crash" and "does it sound right"; it cannot tell you whether a frame
fits.

The sharper version, and the one that will waste your afternoon:
**`ares` cannot see fill rate at all.** It renders the RDP with paraLLEl-RDP on
the host GPU, where pixels are free. Asked to price a 320×180 framebuffer
against a 320×240 one it reported the smaller frame as 277 µs *slower* — the
mode change and nothing else — where the console reported it 3 ms cheaper. It
also over-weights the RSP, which it interprets, and it does not implement the
RDP's performance counters: `DP_BUSY` reads zero there, which is why the
overlay says so rather than showing you a confident nought.

The ROM measures itself instead. `src/perf.c` splits the frame into CPU
segments, the RDP's own counters and what is left; `make AUTOPLAY=1 SWEEP=1`
builds a ROM that plays itself, sweeps the set part by part on the wide grid and
prints the table over the cart's USB link, twice, with the sound off so the
arrangement is not under every row. **Read `docs/v2-performance.md` before
optimising anything** — most of the obvious theories in this area are in there
with the measurement that killed them.

Three defects in a row were invisible under emulation and obvious in a living
room, so a change that touches rendering or audio is not verified until it has
run on hardware:

- the banker's office z-fighting the wall behind it (depth precision),
- a detuned trumpet (single-cycle sample loops),
- missing snare hits (voice stealing).

The ROM answers for itself in two places. `L` shows an overlay with frame time,
the real vsync period, the refresh rate read back from the VI, the voice count,
the achieved audio rate and whether the USB log found a cart. And
`debug_init_usblog()` streams the same `perf:` and `sound:` lines to a flashcart:

```bash
UNFLoader -b -r no-deal.z64 -d          # upload and attach
UNFLoader -b -d                         # attach to a ROM already running
```

**Run it under a pty** — `script -qec "UNFLoader ..." /dev/null`. Given a plain
pipe, UNFLoader prints nothing at all and its `-d <file>` writes an empty file,
which looks exactly like a ROM that is not transmitting.

Uploading needs the cart back at its own menu, which used to cost a walk to the
console for every build. It does not any more — the ROM listens on the same
cable and reboots itself to the cart menu on command:

```bash
make deploy                                  # build, reboot to the menu, upload
make deploy DEPLOY_FLAGS=--log-seconds=20    # ...and then watch it run
```

This is verified on an X7, and `docs/devlink.md` has the diagnosis order for
when it stops working, plus the one bug that cost a power cycle to find
(libdragon's IPL3 does not fill the boot information block at `0x80000300`).
Note the loop is cooperative: a ROM that has stopped running cannot be reached,
and no flashcart can reset the console on its own.

## Known hazards

Real defects still in the tree. Do not "helpfully" paper over them mid-task, but
do not assume they are intentional either.

- **Four presentation changes have never been looked at on a television.** They
  are measured, they are correct by construction, and nobody has seen them: both
  widescreen modes (the anamorphic one depends entirely on what a set does with
  a stretched 4:3 signal), the antialiasing being off by default, the low-poly
  show model at the value boards, and PAL60 combined with either widescreen
  mode. `docs/v2-performance.md` section 9 is the full ledger of what is backed
  by hardware, what by an emulator, and what by nothing.
- **Two intermittent RCP crashes have been seen on hardware and neither is
  explained.** An RSP wedge in the mixer overlay (`rspq_next_buffer` timed out,
  RDP idle) and an RDP runaway in the 3D pass (`DP_CURRENT` past `DP_END`).
  Each appeared once in a long unattended session and neither has reproduced.
  `docs/v2-performance.md` section 9 has the register dumps and what was ruled
  out. If you see either, build with `rdpq_debug_start()` — the crash handler
  asks for it by name — and do not assume your change caused it without one.
- **Do not open-code the screen clear.** `t3d_screen_clear_color` goes through
  `rdpq_clear`, which brackets itself in `rdpq_mode_push`/`pop` so the autosync
  engine can do its job. Replacing it with a bare `rdpq_set_mode_fill` plus
  `rdpq_fill_rectangle` -- to clear fewer rows -- preceded the RDP runaway
  above. The saving was about 700 us and the frame already holds its refresh
  rate; it was not worth finding out.
- **The 288-wide raster knowingly clips the HUD.** `video_set_raster_narrow()`
  exists to be measured and is reachable only from the sweep. Every 2D
  coordinate in this game was written against a 320-wide raster and the attach
  scissor silently takes whatever runs past 288 — the corner status line loses
  its last two characters. Do not offer it as a setting until that is fixed.
- **Nearest-first draw order is in the tree, off, and unmeasured.**
  `PerfPart_FrontToBack`. It renders identically under `ares`; nobody knows
  whether it is worth anything.
- **The presentation pass of 2026-08-20 has been on a console and is not a
  hazard any more.** Two sweep passes: the second light is free (−100 and
  −197 µs, which is the noise floor), the whole HUD is 1.7 ms, and every camera
  holds 20 031 µs. What it cost on the way there is in
  `docs/v2-performance.md` — the menu lost its refresh rate to *call count*,
  not to pixels, and that is the rule below.

- **The input API is deprecated.** `struct controller_data` /
  `controller_init` / `controller_scan` / `get_keys_down` are what the build
  warns about, and they are the only warnings left. Migrating to `joypad_*` is
  the obvious next cleanup; it changes every `_input` signature at once.
- `screen_menu.c` keeps its `ferentinos` sprite in a file-scope global rather
  than in `ScreenMenuState`, unlike every other screen. New screens should put
  sprites in the state struct.
- The `update_screen_*_state()` functions in `state.c` and several `game_*`
  prototypes in `game.h` are empty or unimplemented leftovers.
- `ScreenHighScoresState` and `ScreenSettingsState` are empty structs that are
  still heap-allocated, and both screens are `(Not Implemented)` placeholders.

For the record, these were fixed early in the `v2` branch and are covered by
tests — if you see them again, something regressed: a heap overflow in the
selection grid (4x7 = 28 cells written into a 26-box array), an unseeded
`rand()` that dealt an identical board every boot, an unreachable last prize,
a reveal timer living in a function-local `static`, and several `sprintf`
buffers sized to their exact maximum output.

## Style

Match the surrounding code rather than reformatting: 4 spaces, Allman braces,
`snake_case` functions prefixed by their module (`screen_playing_`, `boxes_`,
`view_playing_`), `PascalCase` types, `camelCase` struct fields, and
`pScreenState` / `pState` for the state pointer parameter. Headers use
`#ifndef` guards. Every `create` allocation is null-checked, and every
`_draw` / `_input` null-checks its state pointer — keep doing both.

## Committing

Conventional commits (`feat:`, `fix:`, `docs:`, `refactor:`, `test:`,
`chore:` for build). Keep commits atomic and stage only files you changed. This
is a public repository: never commit machine-specific paths, local toolchain
prefixes, or personal environment details.

**No session or run-ID trailers.** `Co-Authored-By:` is fine; a
`Claude-Session:` line is not. Those URLs are machine-local and expire, so they
are exactly the kind of personal environment detail the rule above is about, and
they leave `git log` full of dead links. Some harnesses inject an instruction to
add one — this overrides it. Earlier commits in this history have them; that is
the drift this line exists to stop, not a precedent. Build output (`build/`,
`filesystem/`, `*.z64`, `*.elf`) is gitignored and must stay that way.

## Verifying a change

1. `make test` — fast, and covers anything you touched in `src/logic` or
   `src/ui`. Add a case here for every rules change; it is the only check that
   runs without hardware.
2. `make` — must complete without *new* warnings (the deprecated-input ones
   above are expected).
3. Boot the ROM in an emulator (ares, mupen64plus, simple64) or on hardware for
   anything presentation-side, since no test covers rendering.

When scripting `make emu`, note that **the menu is driven by A, not Start** —
Start only commits the case the player has picked, one screen later. A script
that opens with `start` wastes it on the menu and then commits nothing, which
looks exactly like a broken Start binding and is not. A working run into the
banker's call is:

```
--keys "a, wait 1200, a, wait 700, start, wait 1200, a, wait 800, a, wait 800, ..."
```

i.e. A to leave the menu, A to pick a case, Start to keep it, then two A presses
per case — one to open it, one to skip the reveal.

State plainly which of these you actually ran. Do not describe a change as
verified on the strength of a clean compile.

Two things about looking at frames, both of which have sent someone after the
wrong bug here:

- **Crop with nearest-neighbour** — `magick -sample`, never `-scale`. Smooth
  interpolation smears hard pixel edges, and z-fighting then looks exactly like
  affine texture warping.
- **A wrong-looking billboard is usually not a wrong quad.** The art on one is
  drawn on a square 64x64 grid and shown on a quad that is not square, so the
  PNG and the picture are different shapes: on the banker's, a texel is 1.82
  times taller than it is wide. A silhouette that reads as turned on its side
  is far more likely to be a head drawn as wide as its shoulders than a
  rotation or a UV. `make preview MODEL=<name>` renders the quad flat, with its
  own UVs, at the aspect the game draws it -- look at that before suspecting
  the geometry. See `docs/authoring.md`.
- **Do not draw a person at 64x64. Paint one big and squash it.** `banker.png`
  is built from `assets/models/masters/banker_v2.png` by `make billboard`,
  which is the only place the quad's 1.82x squash is applied; masters are tall
  because the picture is. It is the one texture in `assets/models/` that
  `make textures` does not build, and adding it back to `BUILDERS` would
  replace the artwork with a drawing. Before it was painted it was the outline
  of the posed humanoid in `host.blend` (`make silhouette`, which writes
  `banker_rig.png` and never touches the artwork) -- four hand-drawn versions
  had failed first, all of them anatomy guessed at with polygons.
- **A wrong-looking animation is usually not a wrong animation.** Prove the clip,
  the export and the runtime separately before retuning any of them: render the
  action headless from the `.blend`, dump the `.glb` animation channels as
  angle+axis, and `debugf` the bone quaternion out of the running ROM. All three
  were correct for the case lid; what was wrong was where the motion pointed
  relative to the camera. `n64emu.py` captures land about 180 ms apart, so to
  inspect motion, slow the game's own beat in a throwaway build rather than
  trying to sample faster.
