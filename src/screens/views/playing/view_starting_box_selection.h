#ifndef VIEW_STARTING_BOX_SELECTION_H
#define VIEW_STARTING_BOX_SELECTION_H
#include <stdlib.h>
#include <libdragon.h>

#include "../../screen_playing.h"

#define CURSOR_BOX_OFFSET_X 15
#define CURSOR_BOX_OFFSET_Y 10

#define TEXT_BOX_OFFSET_X_ONE_DIGIT 9
#define TEXT_BOX_OFFSET_X_TWO_DIGITS 6
#define TEXT_BOX_OFFSET_Y 4

void view_starting_box_selection_draw(ScreenPlayingState *pScreenState, sprite_t *box_unsealed, sprite_t *box_sealed, sprite_t *cursor);
void view_starting_box_selection_input(ScreenPlayingState *pScreenState, struct controller_data keys);

#endif
