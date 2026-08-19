# AGENTS.md

Guidance for AI coding agents (and humans) working on **No Deal** — a "Deal or No
Deal" game for the Nintendo 64, written in C against
[libdragon](https://github.com/DragonMinded/libdragon)'s **`preview`** branch.

Read this before changing code. The project is small (~2k lines of C) but it has
several conventions that are invisible until you break them.

## Build

```bash
make            # -> no-deal.z64 (region-free)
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

## Layout

| Path | Role |
|---|---|
| `src/main.c` | Frame loop only. Almost never needs to change. |
| `src/game.c/.h` | Init, and the top-level dispatch to the active screen. |
| `src/state/state.c/.h` | `State`: which screen is active + one state pointer per screen. |
| `src/state/box.c/.h` | The 26 boxes: prizes, trash items, shuffling, grid positions. |
| `src/screens/screen_*.c/.h` | One screen each: menu, playing, high scores, settings. |
| `src/screens/views/playing/view_*.c/.h` | Sub-views of the playing screen (grid rendering + cursor input). |
| `src/rendering.h` | `SCREEN_WIDTH` / `SCREEN_HEIGHT` (320x240). |
| `src/fonts.h` | Font id and the `FONT_SIZE_*` aliases. |
| `assets/` | Source art (PNG/PSD) and the TTF. Checked in. |
| `filesystem/` | **Generated** ROM filesystem. Never commit or edit; `make clean` deletes it. |

## The frame loop

`main.c` runs, every frame, in this order:

1. spin on `display_get()`
2. `rdpq_attach_clear()` — **this clears the framebuffer**, so screens must not
3. `game_update()` → `screen_*_update()`
4. `game_draw()` → `screen_*_draw()`
5. `rdpq_detach_show()` (this also handles vsync — never add `wait_ms`)
6. `game_update_input()` → `screen_*_input()`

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
`PlayingPhase` (`Phase_StartingBoxSelection` → `Phase_Playing` →
`Phase_BoxReveal` → `Phase_BankerOffer` → `Phase_FinalBoxReveal` →
`Phase_GameOver`, with `Phase_DealAccepted` as a shortcut to game over).
`update`, `draw`, and `input` each switch on the phase; the two grid-heavy
phases delegate to `view_starting_box_selection_*` and `view_playing_*`.

Two things about that split are load-bearing:

- **Views mutate `ScreenPlayingState` directly** and return nothing. Phase
  transitions are inferred afterwards by diffing the state: e.g.
  `screen_playing_input` snapshots `openedBoxesCurrentRound`, calls
  `view_playing_input`, and moves to `Phase_BoxReveal` if the counter grew. If
  you add an action to a view, the phase change belongs in
  `screen_playing_input`, not in the view.
- **All phase setup goes in `screen_playing_change_phase`**, keyed on the new
  phase (and sometimes the old one — re-entering `Phase_Playing` from
  `Phase_BoxReveal` deliberately preserves the cursor and skips round setup).
  Never assign `currentPhase` directly to advance the game.

The box array is rebuilt once, mid-game: on the first entry to `Phase_Playing`,
`screen_playing_prepare_playing_boxes` copies the 26 boxes down to the 25 that
are still in play, moving the player's pick into `playerBox`. Indices are
therefore only comparable *within* a phase — `playerBoxIndex` refers to the
pre-split array and is meaningless afterwards.

## Conventions that will bite you

**Every `rdpq_text_printf` starts with `^00`.** That is rdpq's style selector
(style 0 = white, style 1 = yellow, both registered in `game_init`). Text
without it inherits whatever style ran last.

**Escape `$` as `$$` in text.** rdpq treats `$` as a font-selection escape, so
prize strings are built as `"$$%d"` in `format_prize_display_name`. Money
strings printed any other way will eat characters.

**`FONT_SIZE_H1` / `H2` / `BODY` / `DEBUG` are not sizes.** All four alias the
same registered font id (`FONT_ID_PACIFICO`, id 1) — only one font is loaded, at
one size. They are semantic markers for a future multi-font setup. Changing
apparent text size today means changing `--size` in the Makefile's `mkfont` rule
or registering a second font.

**Never pass a user string as the format argument.** Use
`rdpq_text_printf(..., "^00%s", str)`, never `"^00" str`.

**Prize name ownership is mixed.** Trash boxes point at static strings in
`trashNames`; money boxes hold `strdup`'d strings. This is why
`screen_playing_destroy` frees the box *array* but not the names, and why
`prepare_playing_boxes` nulls each name it transfers before freeing the old
array. Touching box lifetime means reading all of `box.c` and
`screen_playing_prepare_playing_boxes` together, or you get a double free.

**The input type is the deprecated one.** `struct controller_data` from
`controller_init` / `controller_scan` / `get_keys_down` threads through every
screen and view signature; the build warns about it. Migrating to the modern
`joypad_*` API is a legitimate improvement but it is a **cross-cutting** change
— every `_input` function's signature at once, not one file.

**Buttons:** A selects/opens, B goes back, Start confirms. On the banker offer,
Start is Deal and B is No Deal, and No Deal requires a second B press to
confirm (`noDealConfirmNeeded`).

## Assets

The ROM filesystem is generated from `assets/` by the Makefile — PNGs become
`.sprite` via `mksprite`, `Pacifico-Regular.ttf` becomes `font.font64` via
`mkfont` (note the rename; the code loads `rom://font.font64`). Drop a new PNG
in `assets/` and it is packed automatically; no Makefile edit needed. Load with
`sprite_load("rom://name.sprite")` and free with `sprite_free`.

`.psd` files are the editable originals and are not part of the build. The
stale `assets/*.sprite` files predate the pipeline and are ignored — sprites are
always regenerated from the PNGs.

The bundled Pacifico font is SIL OFL 1.1; keep `assets/Pacifico-OFL.txt`
alongside it and preserve the README credit if you touch the font.

## Known hazards

Real defects found by reading the code. Do not "helpfully" paper over them
mid-task, but do not assume they are intentional either.

- **Selection-grid overflow.** `VIEW_SELECTION_NUM_ROWS * NUM_COLS` is 4x7 = 28,
  but `boxes` holds `NUM_BOXES` = 26. `boxes_recalculate_positions` writes 28
  entries, overrunning the array by two `Box` structs. Fixing it means either a
  grid that fits 26 or bounding the loop by `NUM_BOXES`. (The playing grid, 5x5
  = 25 = `NUM_BOXES_PLAYING`, is exact.)
- **One prize is unreachable.** `prizes[]` has 22 entries but only 21 boxes get
  money (26 minus 5 trash), so the last value (`1337`) is never dealt.
- **`reveal_counter` is a function-local `static`** inside a switch case in
  `screen_playing_input` — it is process-global state, reset on use.
- **`Phase_DealAccepted` is handled twice**, in both `change_phase` and `input`,
  and both copies force `Phase_GameOver` directly.
- Several `sprintf` targets are sized to the exact maximum (`formattedValue[12]`
  holds precisely `$$1,000,000`). Widen the buffer before widening the text.
- `screen_menu.c` keeps its `ferentinos` sprite in a file-scope global rather
  than in `ScreenMenuState`, unlike every other screen. New screens should
  follow `screen_playing` and put sprites in the state struct.
- The `update_screen_*_state()` functions in `state.c` and several
  `game_*` prototypes in `game.h` are empty or unimplemented leftovers.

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
prefixes, or personal environment details. Build output (`build/`,
`filesystem/`, `*.z64`, `*.elf`) is gitignored and must stay that way.

## Verifying a change

There is no test suite. `make` must complete without new warnings, and the ROM
should be booted in an emulator (ares, mupen64plus, simple64) or on hardware to
confirm behaviour. State that you did not run the ROM if you did not.
