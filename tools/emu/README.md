# Running the ROM headlessly

`tools/emu/n64emu.py` boots a ROM in [ares](https://ares-emu.net/) on an X server
created for that run, captures frames, scripts controller input, and writes a
machine-readable verdict. It exists so an agent can see what the game actually
draws instead of guessing, and so a build can be checked without a person
watching a window.

Nothing touches the desktop session: the emulator lives on its own Xvfb display,
opens no audio device, takes no focus, and is handed a throwaway settings file
inside the run directory — the user's own `~/.local/share/ares/settings.bml` is
never read or written.

```bash
make emu                                  # boot the built ROM, capture frames
tools/emu/n64emu.py --doctor              # check the host has what we need
tools/emu/n64emu.py --shot-at 1,4,8 --seconds 9
tools/emu/n64emu.py --keys "start, wait 500, down x3, a, shot"
tools/emu/n64emu.py path/to/other.z64 --elf path/to/other.elf
```

Requires `ares`, `Xvfb`, `xdotool` and ImageMagick (`import`, `magick`); a Vulkan
driver, because ares renders the RDP with Vulkan; and, optionally, the libdragon
toolchain so crash addresses can be resolved to functions. `--doctor` checks all
of it.

## What a run produces

Each run writes a directory under `tools/emu/runs/` (git-ignored):

| File | What it is |
|---|---|
| `result.json` | The verdict. Parse this. |
| `shot-*.png` | Captured frames. |
| `rom.log` | **The ROM's own `debugf()` output** (see ISViewer below). |
| `ares.log` | Everything the emulator printed. |
| `settings.bml`, `ares-command.txt` | Exactly how ares was invoked. |

`result.json` carries `status` (`ok`, `frozen`, `assertion`, `died`,
`no-window`), the engine used, per-shot measurements, the ROM's last 40 lines of
output, and — if the emulator froze on a bad access — the guest PC resolved to a
function and source line. Exit status is 0 for a clean run, 2 for a run that
froze, asserted, died, or never drew anything, 3 for a broken host setup.

## Telling "it drew" from "it did not"

A colour count cannot do this. An N64 displaying a framebuffer nobody wrote shows
uninitialised RDRAM, which has *thousands* of colours — richer than the game's
own output. What separates them is that the noise changes on nearly every pixel,
so each frame is scored by the mean difference between neighbouring pixels:

| Frame | Score |
|---|---|
| Unwritten framebuffer (a hung RDP) | ~0.07 |
| Real 2D menu, or a 3D scene | 0.003 – 0.008 |

Anything above `0.03` is reported as `looks_unrendered`, and a run where *every*
frame looks unrendered exits non-zero. It is a heuristic about noise, not a claim
that the picture is correct — look at the PNG before believing a frame is right.

## Controller input

`--keys` takes a small script; waits are milliseconds:

```
--keys "wait 1200, start, wait 500, down x3, a, hold right 400, shot"
```

Buttons: `a b start z l r`, `up down left right` (D-pad), `cup cdown cleft
cright`, `sup sdown sleft sright` (analog stick). `shot` captures at that point
in the script, `hold <button> <ms>` holds one down, `<button> xN` repeats a tap.

Input is injected with `xdotool` into the private display. ares reads the
keyboard with `XQueryKeymap` on the root window rather than through X events,
which is why this works with no window manager and no focused window — and why a
tap has to be *held* for at least one emulated frame (default 120 ms) rather than
sent as an instantaneous keypress.

## Notes on ares, learned the hard way

- **Input bindings.** ares stores each mapped input as up to three `;`-separated
  assignments of the form `0x{deviceID:x}/{groupID}/{inputID}`. Its X11 keyboard
  driver never calls `setID()`/`setIdentifier()`, so the device id is `0`, and a
  `HID::Keyboard` has one group (`0`). `inputID` is the key's index in the table
  built by `InputKeyboardXlib::initialize()` — count `keys.push_back()` calls
  from zero. Hence `0x0/0/89` for Return. The table in `n64emu.py` was derived
  from ares v148 `ruby/input/keyboard/xlib.cpp`.
- **Hotkeys do not fire** when the window has no focus, so ares' own
  `CaptureScreenshot` and `QuitEmulator` hotkeys are unusable headlessly even
  with bindings set. Frames are captured with `import` instead, and the emulator
  is stopped by signalling its process group.
- **`Input/Defocus` must be `Allow`.** With no window manager the window never
  gains focus, and ares pauses a defocused emulator by default.
- **`Paths/*` need a trailing separator** — ares concatenates without adding one,
  so `Paths/Home=/tmp/run/home` creates `/tmp/run/homeNintendo 64.sys`.
- **ISViewer works out of the box, and it is the most useful thing here.** ares
  implements the N64's ISViewer debug port, so a ROM that calls
  `debug_init_isviewer()` has every `debugf()` — including libdragon's assertion
  text and RSP crash dumps — printed to ares' stdout, which lands in `rom.log`.
  `src/main.c` calls it; that is a no-op on hardware without an IS-Viewer.
- **`--engine auto`** runs the recompiler and retries with the interpreter if
  ares' recompiler asserts. A recompiler assertion has, so far, always been a
  *downstream symptom* of the ROM going wrong rather than an emulator bug worth
  working around — treat it as a signal, not noise.
- **`[unusual]` lines** are ares reporting suspicious guest behaviour (unmapped
  accesses, PI reads during DMA). They are collected into `result.json`; they are
  frequently the first sign of a real bug.

## What this cannot tell you

Timing, not game state, is what a scripted run reproduces. Two runs of the same
`--keys` script reach the same millisecond, not the same situation: the game
seeds its RNG from the hardware counter, so the board differs every boot. Compare
*images* only on screens that are deterministic and take no input (the menu), and
use scripted runs to prove a path does not crash rather than to diff pixels.

Nor is it real hardware. ares is accurate, but the RDP hang documented in
AGENTS.md was reproducible here only because it was severe; subtler mistakes
(TMEM overruns, CPU/RSP races that depend on real timing) can pass here and fail
on a console.
