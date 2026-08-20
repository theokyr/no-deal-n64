#ifndef SCREEN_HIGHSCORES_H
#define SCREEN_HIGHSCORES_H
#include <stdlib.h>
#include <libdragon.h>

// Deliberately empty. The table of results belongs to State, which outlives
// every screen -- state_change_screen destroys the outgoing screen before it
// creates the incoming one, so anything a screen owns is gone the moment a
// player leaves it, and a score board that forgot itself on the way back to the
// menu would be worse than not having one.
typedef struct
{
    int unused;
} ScreenHighScoresState;

ScreenHighScoresState *screen_high_scores_create();
void screen_high_scores_init(ScreenHighScoresState *pScreenState);
void screen_high_scores_destroy(ScreenHighScoresState *pScreenState);
void screen_high_scores_update(ScreenHighScoresState *pScreenState);
void screen_high_scores_draw(ScreenHighScoresState *pScreenState);
void screen_high_scores_input(ScreenHighScoresState *pScreenState, struct controller_data keys);
#endif
