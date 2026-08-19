#ifndef VIEW_PLAYING_H
#define VIEW_PLAYING_H
#include <stdlib.h>
#include <libdragon.h>

#include "../../screen_playing.h"

// Offsets shared with the selection view live there; this view only needs the
// same cursor/text placement, so it reuses those names via that header.
#include "view_starting_box_selection.h"

void view_playing_draw(ScreenPlayingState *pScreenState, sprite_t *box_unsealed, sprite_t *box_sealed, sprite_t *cursor);
void view_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys);

#endif
