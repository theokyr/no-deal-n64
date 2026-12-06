#ifndef GAME_H
#define GAME_H
#include <libdragon.h>
#include "state/state.h"
// #include "state/playing_state.h" // Removed
#include "screens/screen_menu.h"
#include "screens/screen_playing.h"
// #include "screens/screen_playing_banker.h" // Removed
#include "screens/screen_high_scores.h"
#include "screens/screen_settings.h"

void game_init();
void game_init_playing_state();
void game_init_current_screen();
void game_change_screen(Screen pScreen);

// The set. Owned by State and shared by every screen, so a screen that wants 3D
// asks for it here rather than loading its own. NULL if nothing loaded, which
// every caller has to handle: a missing asset leaves the game playable in 2D.
Studio *game_studio(void);

// Drives the set for a screen that only wants the menu's camera behind it, and
// draws it. Resets the dressing, because the studio outlives every screen and
// would otherwise still be wearing whatever the last game left on it.
void game_studio_idle_update(void);
void game_studio_idle_draw(void);
// The on-screen diagnostic overlay, toggled with L on any screen: frame time,
// the real refresh rate, and what the sound layer is doing.
//
// It exists because a console has no console. The `perf:` line goes to an
// emulator's ISViewer or to a flashcart's USB link if something is listening,
// and on a television in a living room it goes nowhere -- which is exactly
// where the questions worth asking are ("is the frame rate there?", "did PAL60
// take?"), and exactly where they were being answered by eye.
void game_note_usblog(bool ok);

// The live state, for the demonstration player in src/autoplay.c, which has to
// read which beat the game is on to know what to press.
State *game_state(void);

void game_destroy_current_screen();
void game_update();
void game_draw();
void game_update_input();
void game_onNewGameStarted();
#endif
