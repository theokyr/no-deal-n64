#include "view_playing.h"
#include <rdpq.h>
#include "../../../fonts.h"
#include "../../../rendering.h"
#include "../../../ui/grid.h"
#include "../../../ui/money.h"

void view_playing_draw(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    rdpq_text_printf(NULL, FONT_SIZE_H2, 20, 34, "^00OPEN A CASE");

    view_boxes_draw_cursor(pScreenState);
}

void view_playing_draw_status(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    const NoDealGame *game = &pScreenState->game;

    if (pScreenState->view == View_OpeningBoxes)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 10, 226, "^00ROUND %d  %d TO OPEN",
                         game->round, nodeal_boxes_left_this_round(game));
    }

    const NoDealBox *playerBox = nodeal_player_box(game);
    if (playerBox)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 234, 226, "^01YOUR CASE %d",
                         playerBox->number);
    }
}

void view_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    if (!pScreenState) return;

    view_boxes_move_cursor(pScreenState, keys);

    if (keys.c[0].A)
    {
        // The rules refuse an already-open case or the player's own, so there
        // is no need to re-check that here.
        if (nodeal_open_box(&pScreenState->game, pScreenState->cursorCell))
        {
            pScreenState->revealedBoxIndex = pScreenState->cursorCell;
        }
    }
}
