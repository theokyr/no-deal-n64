# v2: making the frame fit

The companion to `docs/v2-presentation.md`. That document builds the set and
ends with an open question: a PAL console ran the wide grid at 36.6 fps and
"whatever is costing 27 ms is geometry, fill rate, or both, and finding out
which is a separate piece of work". This is that work.

Everything here is measured on an EverDrive64 X7 in a PAL console. Where a
number came from an emulator it says so, and the reason it says so is section 1.

## 1. The emulator cannot answer this question

`ares` is 1.6× optimistic on frame time, which `AGENTS.md` already recorded. The
sharper version, found here, is that it is optimistic **in a particular
direction**, and the direction is the one that matters:

- **It cannot see fill rate at all.** ares renders the RDP with paraLLEl-RDP on
  the host GPU, where pixels are free. Asked to price a 320×180 framebuffer
  against a 320×240 one, ares reported the smaller frame as *277 µs slower* --
  the cost of the mode change and nothing else. The console reported it 3 ms
  cheaper in RDP time.
- **It over-weights the RSP**, which it runs as an interpreter, so anything
  vertex-heavy looks worse than it is.
- **It does not implement the RDP's performance counters.** `DP_BUSY` reads
  zero and `DP_PIPE_BUSY` reads garbage, so the one instrument that separates
  "the RDP is the bottleneck" from "the RSP is" is dead there.

So the emulator is for "does it draw" and "does it crash", exactly as before,
and every number below that matters came off a television.

## 2. How the ROM measures itself

`src/perf.c`. It splits the frame three ways and lets a running ROM take it
apart, because every upload costs a console reset and a question you cannot ask
in one session is a question you will ask three times.

**The frame, by segment.** CPU time from the MIPS count register, per phase of
the frame loop: the spin on `display_get`, the mixer, `game_update`, issuing 3D
commands, issuing 2D commands, input.

**The RDP, from its own counters.** `DP_BUSY`, `DP_PIPE_BUSY` and `DP_TMEM_BUSY`
at `0xA4100014`–`0xA410001C`, sampled once a frame at the same point in the loop
-- the RDP is still working on the previous frame when the CPU starts this one,
so any other window is a lie. Occupancy against frame time is what says whether
a frame is fill-bound.

**Work, not frame time.** The frame time is bounded below by the refresh period,
so it stops saying anything the moment a shot fits. Work is the frame with the
spin taken out. The first version of the sweep did not do this and reported
every part of the set costing an identical 1.4 ms, which was the refresh period
wearing eleven different hats.

**The sweep.** The overlay (`L`) can switch parts of the set off by hand; the
sweep does the whole walk unattended, measuring a fixed window per step and
printing a table over the cart's USB link. Two passes per session, because one
pass cannot tell a two-millisecond effect from two milliseconds of drift.

**Silence.** Every step but one is measured with the sound off. A sounding voice
costs real time -- the bank streams from the cartridge and the mixer shares the
RSP with the renderer -- and how many are sounding depends on which bar of the
arrangement is playing. A sweep step is under two seconds, so each step was
sampling a different part of the song, and that is a couple of milliseconds of
drift under every row. What the music costs is a row in the table now instead of
noise under all of them.

**Somebody to play it.** `src/autoplay.c` reads which beat the game is on and
presses what that beat wants, so a session visits all six cameras with nobody
holding a controller. It sits through the banker's cutaway because that shot is
worth measuring, skips one reveal in three because both cases are worth
measuring, and takes a deal occasionally so the ending is drawn at all.

```bash
make AUTOPLAY=1 SWEEP=1        # a ROM that plays itself and sweeps the wide grid
script -qec "UNFLoader -b -r no-deal.z64" /dev/null   # upload (cart at its menu)
script -qec "UNFLoader -b -d out.log" /dev/null       # attach to it
```

## 3. What the frame turned out to be

The first console sweep, before any of the work below:

| wide grid, PAL 50 Hz | µs of work | Δ | RDP busy |
|---|---:|---:|---:|
| baseline | 26 478 | — | 21 559 |
| no studio shell | 20 751 | +5 727 | 16 125 |
| no characters | 20 830 | +5 648 | 15 895 |
| no case numbers | 23 248 | +3 230 | 20 701 |
| no value ladder | 23 318 | +3 160 | 20 179 |
| no cases | 24 119 | +2 359 | 18 413 |
| no props | 24 649 | +1 829 | 20 406 |
| no value boards | 25 217 | +1 261 | 20 656 |

Every row's saving is matched almost exactly by a drop in RDP busy; `tmem` is a
flat quarter of a millisecond. **It is a fill-rate frame, not a geometry one.**
The studio shell is eight triangles and the most expensive thing in the game,
because it covers the screen. That single fact reorders everything: pixel count
is the lever, and it is what makes widescreen a performance feature rather than
a side quest.

## 4. What was done

In the order the measurements asked for it.

### The antialiasing nobody was getting — 4.6 ms

`t3d_frame_start` asks the RDP for `AA_STANDARD`. There are two kinds of
antialiasing on this machine: on **internal** edges, done entirely by the RDP,
and on **external** edges -- the silhouettes, the half anybody would notice --
which the RDP only *prepares* and the VI has to finish. This game calls
`display_init` with `FILTERS_RESAMPLE`, which does not finish it.

So the expensive half was being computed and thrown away. Turning it off is
4 632 µs of a 26 519 µs frame: seventeen per cent of the game, for antialiasing
on internal edges. It is a settings row (`Smoothing`) rather than a decision,
because the difference it does make is on a television and not in a table.

### Two-thirds of the bones — 1.8 ms with the animation change

The host and the show model came off a 31-joint humanoid rig, of which
`author_poses` rotates nine. The other twenty-two -- six twist bones, toes,
shoulders, an upper chest, hands, everything below the knee -- are never
keyframed, so a vertex weighted to one of them moves exactly as if it were
weighted to its parent.

A bone costs twice: a matrix built, multiplied and converted to fixed point
whenever the pose is recalculated, and -- the expensive half -- a separate
vertex load on the RSP, because a skinned part can only reference one bone at a
time. Thirty-one bones over three hundred triangles is ten triangles per load,
close to the worst batching t3d can be given.

`blender_prepare_humanoid.py --rig minimal` dissolves them, folding each one's
vertex group into its nearest surviving ancestor and re-parenting its children
past it. Both halves matter: without the weight merge the bone deforms nothing,
and without the re-parent the exporter finds vertex groups naming bones that are
not there and drops those weights, which reads as part of the character being
left behind at the origin. The characters are otherwise byte-identical -- same
triangles, same textures, same four actions.

### Half the pose updates, and none off camera

Two thirty-one bone skeletons were being recalculated sixty times a second for
two idle loops that breathe. They take turns now, one per frame at two frames'
worth of time -- thirty updates a second each, above the rate the motion was
authored to read at. Everything else that moves is a two-bone rig and stays at
full rate, the case lid included, because the lid is a beat rather than a
background. Poses are skipped entirely for anything the live camera cannot see.

### Seventy-eight matrix pushes — 0.5 ms

`scene_model_draw_all_custom` pushed and popped a matrix per copy. Across the
case grid, its numbers and the value ladder that is seventy-eight stack
operations each way per frame, for seventy-eight siblings that are all at the
same level. t3d's own header says what to do instead -- `t3d_matrix_push_pos`
once, `t3d_matrix_set` per copy, `t3d_matrix_pop` once -- and calls it "the most
efficient way to set multiple matrices at the same level".

### Three primitive colours instead of twenty-six

Each value-ladder entry set a primitive colour, and a primitive colour costs a
pipeline sync, which drains the RDP of everything still in flight. There are
only ever three colours on that board. The matrices are written in colour order
now and the callback only sets one where the group changes; an entry's position
still comes from its ladder slot, and a parallel table says which entry each
matrix is.

### A mesh worth the size it is drawn at

The two show models flanking the grid are fifty pixels tall and were carrying
299 triangles each -- two thirds of the character budget on the two characters
nobody is looking at. `showmodel_far` is the same character at 120 triangles on
the same nine-bone rig. The full mesh is still drawn in the one shot a show
model is ever large in frame, the reveal.

### Widescreen, which is two things

See section 5. Anamorphic 16:9 costs about 2 ms; the letterbox mode saves about
5 ms and is the fastest way to play this game.

## 5. Widescreen

The VI always scales the framebuffer into a 4:3 picture, so the framebuffer's
own width over height says nothing about the shape the viewer sees. A television
set to stretch pulls that 4:3 picture out to 16:9, which makes a pixel
non-square -- and the way to be correct under that stretch is to render a 16:9
frustum squeezed into the same raster, so the television's stretch undoes the
squeeze. That is anamorphic widescreen, it is what the N64 games that offered it
did, and it is a change to the projection matrix and to nothing else.

The first version of this also dropped the framebuffer to 180 lines, which is a
resolution change wearing a widescreen coat. They are separate now:
`scene_set_projection_aspect` is the shape the display will be and
`scene_set_viewport_size` is the buffer being drawn into, and in 16:9 those are
1.78 and 320×240 at the same time -- the one case
`t3d_viewport_set_projection` cannot express, because it derives the aspect
ratio from the viewport.

| Screen | Framebuffer | Cost | For |
|---|---|---:|---|
| 4:3 | 320×240 | — | what the game was built in |
| 16:9 | 320×240 | about −2 ms | a television set to stretch or full |
| 16:9 BOX | 320×180 | about +5 ms | any television; bars in the signal |

**16:9 costs because it shows more.** The vertical field of view is unchanged,
so a wider frustum pulls more of the set into shot, and on a fill-bound frame
more shot is more pixels. That is what it should do -- it widens rather than
crops, and both show models are in the wide grid where 4:3 had one and a half.

**16:9 BOX is free vertical resolution.** A 16:9 window on a 4:3 raster is only
ever 180 scanlines tall (240 × (9/16) / (3/4)), so 320×180 is the *natively
correct* height for letterbox rather than a compromise -- rendering 240 into it
is work the VI throws away on the way out.

The 2D side had to stop assuming 240 lines. Coordinates declare which edge they
are measured from: a heading stays at the top, the lower third stays against the
bottom, the menu stays centred, and the prize board and the settings list
compute their row pitch from the height they have. There is also a safe area
now, because a television throws the edges away -- the settings help text ran to
x=292 and came back off the end of a real CRT.

## 6. Where it got to

Measured during ordinary play, on a PAL console, with sound, in 4:3:

| Camera | Before | After |
|---|---:|---:|
| C1 wide grid | 36.6 fps | **48.0 fps** |
| C2 case reveal | — | 47.2 fps |
| C4 banker cutaway | — | 48.8 fps |
| C3 offer table | — | 49.9 fps |
| C5 player's case | — | 49.9 fps |

In 16:9 BOX the wide grid holds 49.92 fps with 4.3 ms of the frame spent idle.
The game has never held its refresh rate before; in letterbox it now does, and
in 4:3 it is within a frame and a half of it.

## 7. What is left, and what is known about it

### The first glyph of a frame costs 1.7 ms

This one is measured to the point of certainty and not yet fixed. The 2D pass
looked like 4.6 ms of nothing, so the sweep grew a ladder of probes: with the
HUD off it still draws one primitive, and the ladder changes what that primitive
is.

| probe | µs of work | vs nothing |
|---|---:|---:|
| no 2D at all | 20 349 | — |
| one filled rectangle | 20 188 | ~0 |
| one RGBA sprite | 20 195 | ~0 |
| one CI4 sprite (loads a TLUT) | 20 163 | ~0 |
| **one glyph** | 22 034 | **+1 685** |
| two glyphs | 22 096 | +1 685 |
| one glyph, a second font | 22 172 | +1 685 |

Two glyphs cost what one costs. A second font costs what one font costs. A
paletted sprite, which uploads a palette *and* a texture, costs nothing. So it
is not the atlas, not the TLUT, not the glyph count and not the number of fonts:
it is a fixed price paid once by the first **font** render of a frame, after t3d
has been drawing. The rest of the HUD -- five more calls across three fonts --
is about 180 µs a call on top.

The obvious theory, that the font's atlas block waits for an RDP the CPU has run
milliseconds ahead of, is tested and wrong: the `font warmed` step draws a glyph
before the 3D pass has been given anything to do, and the frame comes out
*worse*. The 3D pass always comes between the warmup and the HUD.

**The fix this points at** is to stop rendering live text in the main pass:
render each string into a small surface when it changes and blit the surface
every frame, since blits are free by the same table. The strings change rarely
-- a round number, a case number, a caption on a view change -- so the font path
would run a few times a minute instead of six times a frame.

**That was tried, and it ran into the hardware.** The cache itself worked: a
nested `rdpq_attach` onto an offscreen surface, `rdpq_text_print` into it, and
`rdpq_tex_blit` back, produced correctly rendered and correctly positioned text.
What it could not do is make the *background* of that surface transparent.

In a 16-bit colour surface the sixteenth bit is **coverage**, and the RDP writes
coverage there — not the alpha the colour combiner computed. So an offscreen
RGBA16 target comes back with every rasterised pixel opaque, and every string
arrives inside a filled rectangle of its own cleared background. Alpha compare
does not save it (the alpha it compares is not the alpha in the buffer) and
neither does a blender. Clearing the surface to magenta and watching magenta
boxes appear on screen is what settled it.

So a text cache on this machine needs a format whose alpha survives being
rendered into, which RGBA16 is not — or it needs to cache text *with* the panel
it is read against, and blit that opaquely, which works for the caption bar and
the prize board and not for the heading or the corner status lines. Whoever
picks this up next should start there rather than from the cutout.

One thing found on the way is worth keeping regardless: **`rdpq_detach` restores
the colour and Z images and does not restore the scissor.** After a nested
attach, everything drawn afterwards is clipped to the offscreen surface's
rectangle, and it presents as the entire HUD collapsing into a white box in the
middle of the screen.

### The sweep now has a ceiling

The wide grid sits at 19 966 µs against a 20 031 µs PAL frame, which means the
sweep has run out of room: any step that removes more than about a millisecond
drops the frame clean through to 12–14 ms and every row below the cliff reads
the same. Both passes agree, so these are reproducible measurements of *a frame
at its ceiling* rather than drift -- but the per-part costs on that side of the
cliff cannot be read off directly any more. A sweep with headroom (in 16:9 BOX,
or on an NTSC console) is what the next round of this wants.

### Things that turned out not to matter

Worth recording so nobody spends an evening on them:

- **The tile syncs.** `scene_atlas_window` issues an `rdpq_sync_tile()` before
  every atlas-window change, which is fifty-two RDP drains a frame across the
  case numbers and the value ladder. Removing them all (which draws the wrong
  thing -- the sync is required) is worth **160 µs**. It is not the lever it
  looks like.
- **Warming the font before the 3D pass** — see above; it makes the frame worse.
- **The filled panels behind the text**, at 35–369 µs for two full-width
  rectangles in fill mode.

### Still true, and still the biggest things

The characters and the studio shell are the two largest items and both are
mostly fill: they cost what they cover. The shell is unavoidable -- it is the
room. The characters would want either fewer pixels or fewer of them, and the
show models are already the cheapest version of themselves.

## 8. The Expansion Pak

Supported, optional, and worth exactly one thing: sounds live in RDRAM instead
of streaming off the cartridge while they play. That is a frame-time saving
rather than a capacity one.

It is conditional rather than simply on because libdragon's preload path
allocates a buffer whose total size has to land on a sixteen-byte boundary, and
an arbitrary recording dropped into `assets/sfx/` cannot be relied on to make it
-- the long note in `src/audio/sound.c` is where that was found out the first
time. A console with eight megabytes and nothing else to spend them on is the
right place to take that risk, and it is the one that can simply be played
without the pak if it ever fires.

Everything else a pak could buy, it does not. The ROM reports its own heap at
two points during boot and the answer is **868 KiB**: the set, every model and
texture, three fonts and the instrument bank together sit in a fifth of a stock
console's memory. There is no content being left out for want of RAM, and the
frame is spent in the RDP, which is not a unit that wants more RDRAM.

## 9. What is not landed, and what nobody has looked at

This pass measured a great deal and shipped some of it. The honest ledger, so
that the next person does not have to reconstruct which claims are backed by a
television and which are backed by an emulator or by nothing.

### Not landed

- **The 1.7 ms font toll.** Diagnosed to the point of certainty (section 7),
  attempted, and reverted: a cached-sprite text layer cannot have a transparent
  background, because the RDP writes coverage into a 16-bit surface's alpha bit.
  The next attempt should cache text *with* the panel behind it and blit that
  opaquely, which fits the caption bar and the prize board and not the heading
  or the corner status lines.
- **4:3 does not quite hold 50 fps.** The shipping build measures 46.8–49.8 fps
  on the menu and about 48 on the wide grid. 16:9 letterbox holds vsync with
  4.3 ms spare; plain 4:3 is roughly half a millisecond short on the heaviest
  shots, and the font toll is more than that on its own.
- **The sweep's per-part rows are at their ceiling** (section 7). Anything that
  saves more than about a millisecond drops the frame clean through to 12–14 ms
  and reads the same as everything else below the cliff. A sweep run in 16:9
  BOX, or on an NTSC console, would restore the resolution — nobody has done it.

### Measured on hardware

Frame times and every sweep table; the antialiasing saving; both widescreen
modes' cost; the bone and pose reductions; the matrix batching; the tile syncs
being worth nothing. These are the numbers in this document.

### Verified only under `ares`

- **The settings screen's 16:9 layout.** The list, the help line and the prompt
  were checked in the emulator at 320×180 and do not collide. The menu and the
  high-scores screen at 180 lines were never looked at, in either place.
- **The Expansion Pak's preloaded audio.** The preload path certainly *ran* on
  the console — every hardware session since it landed had the pak fitted and
  booted cleanly, and an unlucky file would have asserted at boot — but the
  `expansion:` line that says which branch it took has only been read out of an
  emulator log. The no-pak path is the pre-existing streaming behaviour and is
  unchanged, but has not been run since, because the pak was never removed.

### Not looked at by anybody, anywhere

- **How widescreen actually looks on a television.** Both 16:9 modes are correct
  by construction and were measured for cost, but the anamorphic one depends
  entirely on what the set does with a 4:3 signal it has been told to stretch,
  and that is not a thing an emulator or a screenshot can answer.
- **What turning the antialiasing off costs the picture.** It is 4.6 ms and it
  is off by default on the strength of the measurement alone. The `Smoothing`
  row exists precisely so the two can be compared on a CRT, and they have not
  been.
- **The low-poly show model at the value boards.** 120 triangles against 299,
  fifty pixels tall. The emulator captures that were meant to check it landed on
  the wrong cameras twice and it was never re-checked.
- **PAL60 together with either widescreen mode.** Both are runtime settings and
  neither knows about the other; there is no reason to expect trouble and no
  evidence there is none.

### Debug-only paths, correct enough to measure and not to ship behind

The profiler's probes draw deliberately wrong things — a rectangle in a mode
that may not suit it, an atlas window with its sync removed, the HUD switched
off. They are reachable only from the `L` overlay or a `SWEEP=1` build. The
autoplay demo also cycles the video mode every fifteen seconds, which is a
demonstration behaviour and not a game one.
