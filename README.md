# no deal

A "Deal or No Deal" style game for the Nintendo 64. Twenty-six cases, one banker,
and a television studio that a 1996 console has to draw fifty times a second.

It's written in C against [libdragon](https://github.com/DragonMinded/libdragon)'s
`preview` branch, renders its set with
[Tiny3D](https://github.com/HailToDodongo/tiny3d), and runs on real hardware.
Every frame time in the docs came off a PAL console and an EverDrive, not an
emulator.

![The menu, with the host and the set behind it](docs/img/v2-menu.png "The menu")

## what it looks like

| | |
|---|---|
| ![Picking a case](docs/img/v2-pick.png "Pick your case") | ![A case being opened](docs/img/v2-reveal.png "Case 3") |
| ![The banker on the phone](docs/img/v2-banker.png "The banker") | ![The banker's offer](docs/img/v2-offer.png "The offer") |

The 2D version it grew out of is still in the history, and still looks like this:

![The 2D game](docs/img/no-deal-2.png "v1")

## what's in it

- The full game. Pick a case, open the others round by round, take the
  banker's offer or don't. There are joke items in some of the cases, because
  there were in the first version and nobody had the heart to take them out.
- A 3D studio with six cameras, lighting per shot, and cuts that blend instead
  of snapping. The banker phones in from his office, which is its own shot.
- Music and sound. Seventeen cues written in Ableton, played as MIDI through a
  trimmed SoundFont, plus twelve sound effects pitched around to cover about
  thirty moments.
- 4:3, 16:9 anamorphic and 16:9 letterboxed, PAL60 on PAL consoles, and a
  switch for the antialiasing if you'd rather have the frame time back.
- High scores, for as long as the console stays on. There's no save.
- Expansion Pak support, which is worth less than you'd think: the game fits in
  4 MB with room to spare, so the pak just keeps the sound effects in RAM
  instead of streaming them off the cart. It plays the same either way.

## controls

| Button | Does |
|---|---|
| A | select, open a case, skip a reveal |
| B | back. On an offer, No Deal (press it twice, it asks) |
| Start | lock in your case. On an offer, Deal |
| Z (hold) / R (toggle) | show the prize board |
| C buttons | on the menu, walk through all six cameras |

## building

You need the `mips64-elf` toolchain, libdragon `preview` and Tiny3D, all
installed into one prefix (`$N64_INST`). Stable libdragon won't do; the code
leans on `rdpq` and friends.

### 1. toolchain and libdragon

**With Docker:** follow libdragon's
[getting started guide](https://github.com/DragonMinded/libdragon#getting-started-how-to-build-a-rom)
and build with `libdragon make` instead of `make`.

**Native:** pull the prebuilt toolchain out of the official image and build
libdragon on top of it.

```bash
export N64_INST="$HOME/.local/n64_inst"
mkdir -p "$N64_INST"
docker run --rm -v "$N64_INST:/out" ghcr.io/dragonminded/libdragon:latest \
    bash -c 'cp -a /n64_toolchain/. /out/'

git clone --depth 1 -b preview https://github.com/DragonMinded/libdragon.git
cd libdragon && ./build.sh
```

### 2. Tiny3D

```bash
git clone https://github.com/HailToDodongo/tiny3d.git
cd tiny3d && ./build.sh
```

Tiny3D has no releases and follows libdragon `preview` around, so upgrade the two
together. [`docs/v2-presentation.md`](docs/v2-presentation.md) pins the commits
this tree is known to build against.

### 3. the ROM

```bash
make
```

That's it. The Makefile finds the toolchain on its own: `$N64_INST` first, then
`~/.local/n64_inst`, `~/n64_inst`, `/opt/libdragon`, `/opt/n64_inst`,
`/usr/local/n64_inst` and `/n64_toolchain`. Somewhere else, say so:

```bash
make N64_INST=/path/to/n64_inst
```

You get a region-free `no-deal.z64` in the repo root. `make clean` throws away
everything generated.

Blender and Python are not needed for a normal build. The exported models,
textures, merged MIDI and the trimmed SoundFont are all committed.

## running it

- **Emulator:** [ares](https://ares-emu.net/) is the one this is tested on.
  Others will probably work.
- **Console:** copy the ROM to a flashcart (EverDrive64, 64drive, SummerCart64)
  and boot it.

Emulators are fine for "does it draw". They're not fine for "is it fast": ares
runs about 1.6x optimistic, and it can't see fill rate at all. If you're
changing anything about rendering, it's not done until it's run on a console.

## checking your work

```bash
make test           # the game rules, built with the host compiler, no N64 needed
make emu            # boot the ROM headless in ares, script input, capture frames
make deploy         # build, reboot the console to the cart menu over USB, upload
```

`make emu` runs on its own X server and never touches your desktop. It writes a
JSON verdict, screenshots and the ROM's own `debugf()` log; see
[`tools/emu/README.md`](tools/emu/README.md). The screenshots above came out of it.

`make deploy` is for an EverDrive64 X7. The ROM listens on the USB cable for a
`reboot` and drops back to the cart menu, so a new build goes on without anyone
getting up to press reset. See [`docs/devlink.md`](docs/devlink.md).

## working on the art and sound

| Command | Does | Needs |
|---|---|---|
| `make models` | every `.blend` to `.glb`, after editing art | Blender |
| `make preview MODEL=banker` | renders one model flat, to look at | Blender |
| `make textures` | regenerates the placeholder model textures | Python + Pillow |
| `make sprites` | regenerates the controller button glyphs | Python + Pillow |
| `make songs` | merges Ableton's per-part MIDI into one file per song | Python |
| `make bank` | trims the SoundFonts down to what the songs play | Python |
| `make auditions` | renders the music through candidate SoundFonts | fluidsynth + ffmpeg |
| `make blends` | rebuilds every `.blend` from scratch. **Destroys hand edits.** | Blender |

Read [`docs/authoring.md`](docs/authoring.md) before touching a model. It's short,
and it covers the three things a `.blend` must have for the pipeline to work at
all. Most of the ways to get it wrong produce no error, just nothing on screen.

## the docs

| File | What it is |
|---|---|
| [`AGENTS.md`](AGENTS.md) | How the code is laid out, and the conventions that bite. Read it before changing code. |
| [`docs/v2-presentation.md`](docs/v2-presentation.md) | The 3D design: why Tiny3D, hardware limits, cameras, milestones. |
| [`docs/v2-audio.md`](docs/v2-audio.md) | The sound: engine choice, channel budget, the cue sheet, SoundFont auditions. |
| [`docs/v2-performance.md`](docs/v2-performance.md) | Where the frame actually goes, measured on a console. Read before optimising. |
| [`docs/authoring.md`](docs/authoring.md) | What a model needs to survive the pipeline. |
| [`docs/devlink.md`](docs/devlink.md) | Uploading to the console without touching it. |

## credits

- Built with [libdragon](https://github.com/DragonMinded/libdragon) and
  [Tiny3D](https://github.com/HailToDodongo/tiny3d).
- Display font: [Anton](https://github.com/googlefonts/AntonFont) by the Anton
  Project Authors, SIL Open Font License 1.1 (`assets/Anton-OFL.txt`).
- UI font: [Pixel Operator](https://notabug.org/HarvettFox96/ttf-pixeloperator)
  by Jayvee Enaguas, CC0 1.0 (`assets/PixelOperator-CC0.txt`).
- Instruments in `assets/music/nodeal.sf2` are trimmed from JNS GM v2, Chaos
  Bank and the RKHive AWE ROM GM synth bank, all CC0 or permissively licensed.
  How they were picked is in [`docs/v2-audio.md`](docs/v2-audio.md).
- The sound effects are synthesised by `tools/gen_sfx.py`. Nobody recorded them.

## license

MIT. See [`LICENSE.md`](LICENSE.md).
