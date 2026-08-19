#include "view_playing.h"
#include <rdpq.h>
#include "../../../fonts.h"
#include "../../../rendering.h"
#include "../../../ui/grid.h"
#include "../../../ui/money.h"

// Grid drawing, cursor drawing and cursor movement are shared with the
// selection view; see view_starting_box_selection.c.
void view_boxes_draw_grid(ScreenPlayingState *pScreenState, sprite_t *box_unsealed, sprite_t *box_sealed);
void view_boxes_draw_cursor(ScreenPlayingState *pScreenState, sprite_t *cursor);
void view_boxes_move_cursor(ScreenPlayingState *pScreenState, struct controller_data keys);

void view_playing_draw(ScreenPlayingState *pScreenState, sprite_t *box_unsealed, sprite_t *box_sealed, sprite_t *cursor)
{
    if (!pScreenState || !box_sealed || !box_unsealed || !cursor)
    {
        rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 35, 30, "^00ERROR: Invalid sprites or state.");
        return;
    }

    rdpq_text_printf(NULL, FONT_SIZE_H1, 115, 15, "^00OPEN A BOX");

    view_boxes_draw_grid(pScreenState, box_unsealed, box_sealed);

    // Show what came out of the box opened most recently, under its cell.
    const GridLayout layout = screen_playing_grid(pScreenState);
    const int cells = screen_playing_cell_count(pScreenState);
    for (int cell = 0; cell < cells; ++cell)
    {
        int boxIndex = screen_playing_box_at_cell(pScreenState, cell);
        if (boxIndex < 0 || boxIndex != pScreenState->revealedBoxIndex) continue;

        const NoDealBox *box = &pScreenState->game.boxes[boxIndex];
        int x, y;
        if (!grid_cell_position(&layout, cell, &x, &y)) continue;

        int textX = x - BOX_SPRITE_WIDTH / 2;
        int textY = y + BOX_SPRITE_HEIGHT + 5;
        if (box->trashName)
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, textX, textY, "^00%s", box->trashName);
        }
        else
        {
            char prize[32];
            money_format(prize, sizeof(prize), box->prizeValue);
            rdpq_text_printf(NULL, FONT_SIZE_BODY, textX, textY, "^00%s", prize);
        }
    }

    view_boxes_draw_cursor(pScreenState, cursor);
}

void view_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    if (!pScreenState) return;

    view_boxes_move_cursor(pScreenState, keys);

    if (keys.c[0].A)
    {
        int boxIndex = screen_playing_box_at_cell(pScreenState, pScreenState->cursorCell);
        // The rules refuse an already-open box or the player's own, so there is
        // no need to re-check that here.
        if (nodeal_open_box(&pScreenState->game, boxIndex))
        {
            pScreenState->revealedBoxIndex = boxIndex;
        }
    }
}
