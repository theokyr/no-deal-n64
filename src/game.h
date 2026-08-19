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
void game_destroy_current_screen();
void game_update();
void game_draw();
void game_update_input();
void game_onNewGameStarted();
#endif
