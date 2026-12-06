#ifndef VIEW_PLAYING_H
#define VIEW_PLAYING_H
#include <stdlib.h>
#include <libdragon.h>

#include "../../screen_playing.h"

// Cursor drawing and cursor movement are shared with the selection view.
#include "view_starting_box_selection.h"

void view_playing_draw(ScreenPlayingState *pScreenState);
void view_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys);

// The persistent corner readout: round, cases left to open this round, and the
// number of the case the player kept. Drawn on every view, so it lives here
// rather than being repeated per beat.
void view_playing_draw_status(ScreenPlayingState *pScreenState);

// The lower third: what the host is saying, and what the buttons do. Drawn on
// every view, so every prompt in the game is in one place and in one style.
void view_playing_draw_caption(ScreenPlayingState *pScreenState);

#endif
