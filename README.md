# "No Deal" for N64

A "Deal or No Deal" style game for the Nintendo 64, built using libdragon with the **preview** branch.

## Screenshots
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

Art is regenerated with `make models`, which needs Blender; the exported `.glb`
files are committed, so an ordinary build does not.

The build converts everything in `assets/` into the ROM filesystem (PNGs to
`.sprite` via `mksprite`, the TTF to `font.font64` via `mkfont`, and
`assets/models/*.glb` to `.t3dm` via Tiny3D's importer), packs it into a DFS
image, and links the region-free ROM `no-deal.z64`. `make clean` removes all
generated output.

## Running the Game

After building, you will have a ROM file `no-deal.z64` in the project's root directory.

*   **Emulator:** Load the ROM file into your preferred N64 emulator (e.g., Ares, Mupen64Plus, Simple64).
*   **Flashcart:** Copy the ROM file to the SD card of your N64 flashcart (e.g., EverDrive64, 64drive) and load it on your console.

Enjoy the game! 

## Credits

*   Built with [libdragon](https://github.com/DragonMinded/libdragon).
*   Font: [Pacifico](https://github.com/googlefonts/Pacifico) by the Pacifico
    Project Authors, licensed under the SIL Open Font License 1.1
    (see `assets/Pacifico-OFL.txt`).
