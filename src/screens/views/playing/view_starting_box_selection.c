#include "view_starting_box_selection.h"
#include <rdpq.h>
#include "../../../fonts.h"
#include "../../../rendering.h"
#include "../../../ui/grid.h"

// Shared by both playing views: walks the grid, blitting a box per cell and its
// number on top. Returns nothing; the caller draws the cursor afterwards.
void view_boxes_draw_grid(ScreenPlayingState *pScreenState, sprite_t *box_unsealed, sprite_t *box_sealed)
{
    const GridLayout layout = screen_playing_grid(pScreenState);
    const int cells = screen_playing_cell_count(pScreenState);

    for (int cell = 0; cell < cells; ++cell)
    {
        int boxIndex = screen_playing_box_at_cell(pScreenState, cell);
        if (boxIndex < 0) continue;

        const NoDealBox *box = &pScreenState->game.boxes[boxIndex];

        int x, y;
        if (!grid_cell_position(&layout, cell, &x, &y)) continue;

        rdpq_sprite_blit(box->isOpen ? box_unsealed : box_sealed, x, y, NULL);

        if (box->isOpen) continue; // no number on an opened box

        int textX = x + (box->number < 10 ? TEXT_BOX_OFFSET_X_ONE_DIGIT : TEXT_BOX_OFFSET_X_TWO_DIGITS);
        rdpq_text_printf(NULL, FONT_SIZE_BODY, textX, y + TEXT_BOX_OFFSET_Y, "^00%d", box->number);
    }
}

// Draws the cursor over the current cell.
void view_boxes_draw_cursor(ScreenPlayingState *pScreenState, sprite_t *cursor)
{
    const GridLayout layout = screen_playing_grid(pScreenState);
    int x, y;
    if (!grid_cell_position(&layout, pScreenState->cursorCell, &x, &y)) return;
    rdpq_sprite_blit(cursor, x + CURSOR_BOX_OFFSET_X, y + CURSOR_BOX_OFFSET_Y, NULL);
}

// Moves the cursor for whichever grid is on screen. Shared by both views.
void view_boxes_move_cursor(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    const GridLayout layout = screen_playing_grid(pScreenState);
    const int cells = screen_playing_cell_count(pScreenState);
    int cell = pScreenState->cursorCell;

    if (keys.c[0].up)         cell = grid_move_cursor(&layout, cell, cells, GridMove_Up);
    else if (keys.c[0].down)  cell = grid_move_cursor(&layout, cell, cells, GridMove_Down);
    else if (keys.c[0].left)  cell = grid_move_cursor(&layout, cell, cells, GridMove_Left);
    else if (keys.c[0].right) cell = grid_move_cursor(&layout, cell, cells, GridMove_Right);

    pScreenState->cursorCell = cell;
}

void view_starting_box_selection_draw(ScreenPlayingState *pScreenState, sprite_t *box_unsealed, sprite_t *box_sealed, sprite_t *cursor)
{
    if (!pScreenState || !box_sealed || !box_unsealed || !cursor)
    {
        rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 35, 30, "^00ERROR: Invalid sprites or state.");
        return;
    }

    rdpq_text_printf(NULL, FONT_SIZE_H2, 85, 55, "^00PLEASE SELECT A BOX");

    if (pScreenState->pendingBoxIndex >= 0)
    {
        const NoDealBox *selected = &pScreenState->game.boxes[pScreenState->pendingBoxIndex];
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 95, 170, "^00Selected Box: ");
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 205, 170, "^00%d", selected->number);
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 42, 190, "^00Press Start to begin the game!");
    }

    view_boxes_draw_grid(pScreenState, box_unsealed, box_sealed);
    view_boxes_draw_cursor(pScreenState, cursor);
}

void view_starting_box_selection_input(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    if (!pScreenState) return;

    view_boxes_move_cursor(pScreenState, keys);

    // A highlights the box under the cursor. Committing it is the screen's job,
    // on Start, so the player can change their mind first.
    if (keys.c[0].A)
    {
        int boxIndex = screen_playing_box_at_cell(pScreenState, pScreenState->cursorCell);
        if (boxIndex >= 0) pScreenState->pendingBoxIndex = boxIndex;
    }
}
