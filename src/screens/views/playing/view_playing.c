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

// --- The prize board -------------------------------------------------------

#define BOARD_MARGIN 12
#define BOARD_TOP 26
#define BOARD_ROW_HEIGHT 14
#define BOARD_ROWS 13
#define BOARD_COLUMN_WIDTH 148

// A slab behind the board, so twenty-six small numbers are read against a flat
// colour rather than against whatever the camera happens to be looking at.
static void board_backdrop(void)
{
    rdpq_set_mode_fill(RGBA32(10, 12, 28, 0xFF));
    rdpq_fill_rectangle(BOARD_MARGIN - 4, BOARD_TOP - 20,
                        SCREEN_WIDTH - BOARD_MARGIN + 4,
                        BOARD_TOP + BOARD_ROWS * BOARD_ROW_HEIGHT + 6);

    // Back to the state the text drawing expects. rdpq tracks this itself, but
    // the fill mode above is a different cycle type and leaving it set makes
    // every glyph after it a solid rectangle.
    rdpq_set_mode_standard();
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(1);
}

void view_playing_draw_board(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    const NoDealGame *game = &pScreenState->game;

    board_backdrop();
    rdpq_text_printf(NULL, FONT_SIZE_H2, BOARD_MARGIN, BOARD_TOP - 4, "^00IN PLAY");

    // The ladder, split down the middle: cheap on the left, big on the right,
    // each amount struck off when the case holding it has been opened.
    for (int i = 0; i < NUM_PRIZES; ++i)
    {
        bool taken = true;
        for (int box = 0; box < NUM_BOXES; ++box)
        {
            if (game->boxes[box].prizeValue == pScreenState->ladder[i])
            {
                taken = game->boxes[box].isOpen;
                break;
            }
        }

        const int column = (i < (NUM_PRIZES + 1) / 2) ? 0 : 1;
        const int row = (column == 0) ? i : i - (NUM_PRIZES + 1) / 2;

        char value[24];
        money_format(value, sizeof(value), pScreenState->ladder[i]);
        rdpq_text_printf(NULL, FONT_SIZE_SMALL,
                         BOARD_MARGIN + column * BOARD_COLUMN_WIDTH,
                         BOARD_TOP + 12 + row * BOARD_ROW_HEIGHT,
                         taken ? "^02%s" : "^03%s", value);
    }

    // The joke prizes are not on the ladder, so they get a count of their own.
    int junk = 0;
    for (int box = 0; box < NUM_BOXES; ++box)
    {
        if (game->boxes[box].trashName && !game->boxes[box].isOpen) ++junk;
    }
    rdpq_text_printf(NULL, FONT_SIZE_SMALL, BOARD_MARGIN + BOARD_COLUMN_WIDTH,
                     BOARD_TOP + 12 + 11 * BOARD_ROW_HEIGHT,
                     junk ? "^00JUNK x%d" : "^02JUNK x%d", junk);

    rdpq_text_printf(NULL, FONT_SIZE_SMALL, BOARD_MARGIN,
                     BOARD_TOP + 12 + 12 * BOARD_ROW_HEIGHT,
                     "^02R PIN   Z HOLD");
}
