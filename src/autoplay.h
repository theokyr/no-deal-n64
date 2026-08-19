#ifndef AUTOPLAY_H
#define AUTOPLAY_H

#include <stdbool.h>
#include <libdragon.h>

// A demonstration player, for the console sessions the profiler exists for.
//
// Every performance question this game has is per-camera (see the table in
// docs/v2-presentation.md section 3), and reaching all six cameras means
// playing a whole game: picking a case, opening twenty-odd of them, taking a
// call from the banker, refusing it, and opening your own at the end. Done by
// hand that is a person standing in front of a television with a controller and
// a notebook, for every build. Done by this, it is a ROM you switch on.
//
// It is a *player*, not a script of key codes. It reads which screen and which
// beat the game is on and presses what that beat wants, so it cannot fall out
// of step the way a fixed `--keys` list does the moment a delay changes -- and
// it plays for ever, looping back through the menu, so a session is as long as
// you leave it on.
//
// It deliberately does nothing while the profiler's sweep is running: the sweep
// needs one shot held still for the length of it, and the two views the game
// waits for input in (the board, and choosing a case) are exactly the shots
// worth sweeping.

// Compile-time default, so a ROM can be built that plays itself from boot for a
// hardware session: `make AUTOPLAY=1`.
#ifndef NODEAL_AUTOPLAY
#define NODEAL_AUTOPLAY 0
#endif

// And one that, having played itself as far as the wide grid, runs the
// profiler's sweep there before carrying on: `make AUTOPLAY=1 SWEEP=1`. That
// is a whole hardware session with nobody holding anything -- switch the
// console on, read the table off the cart's USB link -- and the wide grid is
// the shot the sweep is for, because it is the one that misses.
#ifndef NODEAL_AUTOSWEEP
#define NODEAL_AUTOSWEEP 0
#endif

void autoplay_init(void);

bool autoplay_enabled(void);
void autoplay_set(bool on);

// Called from game_update_input with the real controller state. Returns the
// keys the game should act on: the player's own when autoplay is off, and the
// synthesised press when it is on.
//
// Real input is merged rather than replaced, so a person can still take over --
// and the L overlay still works, which is the point of running this at all.
struct controller_data autoplay_keys(struct controller_data keys);

#endif // AUTOPLAY_H
