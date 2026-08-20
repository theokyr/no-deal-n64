# "No Deal" for N64

A "Deal or No Deal" style game for the Nintendo 64, built using libdragon with the **preview** branch.

## Screenshots

The `v2` branch rebuilds the presentation as a 3D television studio, drawn
behind the existing 2D interface:

![The v2 menu](docs/img/no-deal-v2-menu.png "The studio set behind the menu")

The 2D game underneath it:

![No Deal Main Menu](https://github.com/theokyr/no-deal-n64/raw/master/docs/img/no-deal-1.png "No Deal Main Menu")
![No Deal Gameplay](https://github.com/theokyr/no-deal-n64/raw/master/docs/img/no-deal-2.png "No Deal Gameplay")

## Features

*   Classic Deal or No Deal gameplay.
*   Select your box and open the others round by round.
*   Receive offers from the Banker based on the remaining values.
*   Decide: Deal or No Deal?

## Building

### 1. Install the libdragon toolchain (preview branch)

This project needs the `mips64-elf` toolchain plus libdragon's `preview` branch
installed into a common prefix (`$N64_INST`).

**Option A — the libdragon CLI (Docker):** follow
[the official installation guide](https://github.com/DragonMinded/libdragon#getting-started-how-to-build-a-rom),
then build with `libdragon make` instead of `make`.

**Option B — a native install.** Grab the prebuilt toolchain from the official
image and build libdragon on top of it:

```bash
# 1. Extract the mips64-elf toolchain into a prefix of your choice
export N64_INST="$HOME/.local/n64_inst"
mkdir -p "$N64_INST"
docker run --rm -v "$N64_INST:/out" ghcr.io/dragonminded/libdragon:latest \
    bash -c 'cp -a /n64_toolchain/. /out/'

# 2. Build and install libdragon (preview) into the same prefix
git clone --depth 1 -b preview https://github.com/DragonMinded/libdragon.git
cd libdragon && ./build.sh
```

### 2. Install Tiny3D

The 3D scenes are rendered with [Tiny3D](https://github.com/HailToDodongo/tiny3d),
which installs alongside libdragon into the same prefix:

```bash
git clone https://github.com/HailToDodongo/tiny3d.git
cd tiny3d && ./build.sh
```

Tiny3D has no releases and tracks libdragon's `preview` branch, so upgrade the
two together rather than separately. See `docs/v2-presentation.md` for the
commits this tree is built against.

### 3. Build the ROM

```bash
make
```

That's it — no environment setup required. The Makefile discovers the toolchain
automatically, checking `$N64_INST` first and then the usual prefixes
(`~/.local/n64_inst`, `~/n64_inst`, `/opt/libdragon`, `/opt/n64_inst`,
`/usr/local/n64_inst`, `/n64_toolchain`). If yours lives somewhere else, either
export `N64_INST` or pass it inline:

```bash
make N64_INST=/path/to/n64_inst
```

Run the test suite with `make test`. It builds the game rules with the host
compiler and needs no N64 toolchain at all.

The build converts everything in `assets/` into the ROM filesystem (PNGs to
`.sprite` via `mksprite`, the three TTFs to `display`/`ui`/`small.font64` via
`mkfont`, and
`assets/models/*.glb` to `.t3dm` via Tiny3D's importer), packs it into a DFS
image, and links the region-free ROM `no-deal.z64`. `make clean` removes all
generated output.

### Working on the art

The exported `.glb` files and the textures are committed, so an ordinary build
needs neither Blender nor Python. Three targets regenerate them, in increasing
order of how much hand work they discard:

| Command | Does | Needs |
|---|---|---|
| `make models` | every `.blend` → `.glb`, after editing art | Blender |
| `make textures` | regenerates the placeholder model textures | Python + Pillow |
| `make sprites` | regenerates the 2D UI sprites (the button glyphs) | Python + Pillow |
| `make blends` | regenerates every `.blend` from scratch — **destructive** | Blender |
| `make songs` | merges Ableton's per-part MIDI into one file per song | Python |
| `make bank` | trims a SoundFont to the instruments the songs play | Python |
| `make auditions` | renders the music through candidate SoundFonts | fluidsynth + ffmpeg |

### Working on the sound

The game has no audio yet. [`docs/v2-audio.md`](docs/v2-audio.md) is the plan —
music as Standard MIDI played through a SoundFont bank, sound effects as one-shot
samples reused at different pitches — and the authoring pipeline it describes is
already built: write parts in Ableton, export them as MIDI clips into
`assets/music/<song>/`, and run `make songs`.

**Read [`docs/authoring.md`](docs/authoring.md) before changing a model.** It is
short, and it covers the three things a `.blend` has to carry for the pipeline
to work at all — a Fast64-compatible material, a 64×64 sixteen-colour texture,
and an armature for anything that moves — along with what happens when it does
not. `docs/v2-presentation.md` is the design behind it: renderer choice,
verified hardware limits, cameras, and milestones.

### Checking a build without watching it

```bash
make emu
```

boots the ROM in [ares](https://ares-emu.net/) on a private X server, captures
frames, and writes a machine-readable verdict plus the ROM's own `debugf()`
output. See [`tools/emu/README.md`](tools/emu/README.md).

## Running the Game

After building, you will have a ROM file `no-deal.z64` in the project's root directory.

*   **Emulator:** Load the ROM file into your preferred N64 emulator (e.g., Ares, Mupen64Plus, Simple64).
*   **Flashcart:** Copy the ROM file to the SD card of your N64 flashcart (e.g., EverDrive64, 64drive) and load it on your console.

Enjoy the game! 

## Credits

*   Built with [libdragon](https://github.com/DragonMinded/libdragon).
*   Display font: [Anton](https://github.com/googlefonts/AntonFont) by the
    Anton Project Authors, licensed under the SIL Open Font License 1.1
    (see `assets/Anton-OFL.txt`).
*   UI font: [Pixel Operator](https://notabug.org/HarvettFox96/ttf-pixeloperator)
    by Jayvee Enaguas, released under CC0 1.0
    (see `assets/PixelOperator-CC0.txt`).
