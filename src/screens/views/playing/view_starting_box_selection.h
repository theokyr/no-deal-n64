#ifndef VIEW_STARTING_BOX_SELECTION_H
#define VIEW_STARTING_BOX_SELECTION_H
#include <stdlib.h>
#include <libdragon.h>

#include "../../screen_playing.h"

// Where the selected case's number floats, relative to the projected front of
// the case: above it, clear of the case above in the grid.
#define CURSOR_LABEL_OFFSET_Y (-20)

// The arrowhead drawn under the number, pointing down at the case. Three rules
// of decreasing width, because a filled triangle is not a primitive here and
// three rectangles are cheaper than a textured quad would be.
#define CURSOR_CARET_ROWS 4

void view_starting_box_selection_draw(ScreenPlayingState *pScreenState);
void view_starting_box_selection_input(ScreenPlayingState *pScreenState, struct controller_data keys);

// Shared by both playing views.
//
// The marker is the case's own number, drawn in 2D over the 3D case: it is
// legible at any distance, which a perspective-correct marker is not, and the
// number baked into the case is only four texels wide from the master shot. It
// replaced a 16x16 mouse-pointer sprite left over from the 2D game.
void view_boxes_draw_cursor(ScreenPlayingState *pScreenState);
void view_boxes_move_cursor(ScreenPlayingState *pScreenState, struct controller_data keys);

#endif
