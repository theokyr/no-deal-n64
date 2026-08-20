#ifndef STATE_H
#define STATE_H
#include <stdlib.h>
// #include "playing_state.h" // Removed
#include "../scene/studio.h"
#include "../screens/screen.h"
#include "../screens/screen_menu.h"
#include "../screens/screen_playing.h"
// #include "../screens/screen_playing_banker.h" // Removed
// #include "../screens/screen_game_over.h" // Removed
#include "../screens/screen_high_scores.h"
#include "../screens/screen_settings.h"

// What one finished game came to. There is no EEPROM and no controller-pak
// support anywhere in this project, so this is a *session* table: it survives
// screen changes, because State does, and it does not survive the console
// being switched off. The high scores screen says so rather than implying
// otherwise.
typedef struct
{
    int amount;     // what the player walked away with, in whole dollars
    int caseNumber; // the case they kept, which is the number on its front
    bool tookDeal;  // as against opening their own case at the end
    bool junk;      // their case held a joke item, so they took nothing
} SessionResult;

#define STATE_SCORE_COUNT 5

typedef struct
{
    Screen currentScreen;

    // Best first, longest-standing first among equals, at most five. Anything
    // that does not make the table is dropped: a session board that scrolls is
    // a board nobody reads.
    SessionResult scores[STATE_SCORE_COUNT];
    int scoreCount;
    int gamesPlayed;

    // The set, loaded once for the whole run rather than per screen.
    //
    // It used to live in ScreenMenuState, which meant that pressing Start --
    // which destroys the outgoing screen before creating the incoming one --
    // threw away twenty loaded models and reloaded them. Screens differ only in
    // where the camera is, so the set outlives all of them.
    Studio studio;
    bool studioLoaded;

    ScreenMenuState *screenMenuState;
    ScreenPlayingState *screenPlayingState;
    // ScreenPlayingBankerState *screenPlayingBankerState; // Removed
    // ScreenGameOverState *screenGameOverState; // Removed
    ScreenHighScoresState *screenHighScoresState;
    ScreenSettingsState *screenSettingsState;
} State;

State *state_create();
void state_change_screen(State *pState, Screen pNewScreen);

// Files one finished game into the session table. Safe with a NULL state, so
// the call site does not have to check.
void state_record_result(State *pState, SessionResult result);
void state_create_current_screen(State *pState);
void state_init_current_screen(State *pState);
void state_destroy_current_screen(State *pState);
void update_screen_menu_state();
void update_screen_playing_state();
void update_screen_game_over_state();
void update_screen_high_scores_state();
void update_screen_settings_state();
#endif
