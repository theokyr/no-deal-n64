#include "view_playing.h"
#include "../../../audio/sound.h"
#include "../../../perf.h"
#include <rdpq.h>
#include "../../../fonts.h"
#include "../../../rendering.h"
#include "../../../ui/grid.h"
#include "../../../ui/money.h"

void view_playing_draw(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    if (perf_part_enabled(PerfPart_Heading))
    {
        rdpq_text_printf(NULL, FONT_SIZE_H2, 20, 50, "^00OPEN A CASE");
    }

    view_boxes_draw_cursor(pScreenState);
}

void view_playing_draw_status(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;
    if (!perf_part_enabled(PerfPart_Status)) return;

    const NoDealGame *game = &pScreenState->game;

    if (pScreenState->view == View_OpeningBoxes)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 10, 14, "^02ROUND %d", game->round);
    }

    // The number of the case the player kept, in the corner for the whole
    // game. The case itself is on the table and in shot from the wide camera,
    // but it is twenty pixels tall there and its own number is four.
    const NoDealBox *playerBox = nodeal_player_box(game);
    if (playerBox)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 234, 14, "^01YOUR CASE %d",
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
            // The latch, not the lid: this is the moment the case is unlocked.
            // The hinge follows a frame later, when the reveal beat starts and
            // the camera is in on it.
            sound_play(SoundFx_Latch);
        }
        else
        {
            // A rejected action had no sound at all, because neither call site
            // had an else branch to hang one on -- and silence there reads as a
            // dropped input rather than as a refusal.
            sound_play_at(SoundFx_Thunk, 0.7f, 0.7f);
        }
    }
}

// --- The prize board -------------------------------------------------------

#define BOARD_MARGIN 12
#define BOARD_TOP 26
#define BOARD_ROWS 13
#define BOARD_COLUMN_WIDTH 148

// Thirteen rows have to fit between the heading and the bottom edge, and in a
// widescreen mode there are sixty fewer lines to fit them in. The pitch is
// therefore computed rather than written down: at 240 it comes out at the 14
// this was authored with, and at 180 it comes out at 10, which is still two
// pixels of air around an eight-pixel face.
static int board_row_height(void)
{
    int pitch = (screen_height() - BOARD_TOP - 20) / BOARD_ROWS;
    if (pitch > 14) pitch = 14;
    if (pitch < 9) pitch = 9;
    return pitch;
}

// A flat panel behind text, so that words are read against a known colour
// rather than against whatever the camera happens to be pointing at. The set
// is dark, but it is not evenly dark, and a caption over a lit floor is
// unreadable in exactly the places it matters.
static void ui_slab(int x0, int y0, int x1, int y1)
{
    if (!perf_part_enabled(PerfPart_Slabs)) return;

    rdpq_set_mode_fill(RGBA32(10, 12, 28, 0xFF));
    rdpq_fill_rectangle(x0, y0, x1, y1);

    // Back to the state the text drawing expects. The fill mode above is a
    // different cycle type, and leaving it set turns every glyph after it into
    // a solid rectangle.
    rdpq_set_mode_standard();
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(1);
}

void view_playing_draw_board(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    const NoDealGame *game = &pScreenState->game;

    const int rowHeight = board_row_height();

    ui_slab(BOARD_MARGIN - 4, BOARD_TOP - 20,
            SCREEN_WIDTH - BOARD_MARGIN + 4,
            BOARD_TOP + BOARD_ROWS * rowHeight + 6);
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
                         BOARD_TOP + 12 + row * rowHeight,
                         taken ? "^02%s" : "^03%s", value);
    }

    // The joke prizes are not on the ladder, so they get a count of their own.
    int junk = 0;
    for (int box = 0; box < NUM_BOXES; ++box)
    {
        if (game->boxes[box].trashName && !game->boxes[box].isOpen) ++junk;
    }
    rdpq_text_printf(NULL, FONT_SIZE_SMALL, BOARD_MARGIN + BOARD_COLUMN_WIDTH,
                     BOARD_TOP + 12 + 11 * rowHeight,
                     junk ? "^00JUNK x%d" : "^02JUNK x%d", junk);

    rdpq_text_printf(NULL, FONT_SIZE_SMALL, BOARD_MARGIN,
                     BOARD_TOP + 12 + 12 * rowHeight,
                     "^02R PIN   Z HOLD");
}

// --- The caption bar -------------------------------------------------------
//
// A lower third, the way a broadcast graphic works: the host's line on the
// left and the controls on the right, in one place that is always in the same
// place. It replaced prompt text scattered over the middle of the frame, which
// in 2D sat on a plain background and in 3D sat on the set.

// Measured from the bottom edge, because that is where a lower third lives --
// it is against the bottom of the picture in both video modes, not forty-four
// lines down from wherever the top happens to be.
#define CAPTION_HEIGHT 44
#define CAPTION_LINE_UP 30
#define CAPTION_PROMPT_UP 18

void view_playing_draw_caption(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    const NoDealGame *game = &pScreenState->game;
    const char *line = "";
    const char *prompt = "";
    int count = 0;

    switch (pScreenState->view)
    {
    case View_SelectingBox:
        if (pScreenState->pendingBoxIndex >= 0)
        {
            line = "That one? Lock it in.";
            prompt = "START  KEEP IT     A  CHANGE";
        }
        else
        {
            line = "Pick a case to keep.";
            prompt = "A  CHOOSE";
        }
        break;

    case View_OpeningBoxes:
        count = nodeal_boxes_left_this_round(game);
        line = (count == 1) ? "One more to open." : NULL;
        prompt = "A  OPEN     Z  BOARD     R  PIN";
        break;

    case View_BoxReveal:
        line = "";
        prompt = "A  NEXT";
        break;

    case View_BankerOffer:
        if (pScreenState->bankerOfferDelay > 0)
        {
            line = "The banker is on the phone.";
            prompt = "A  SKIP";
        }
        else if (pScreenState->noDealConfirmNeeded)
        {
            line = "No deal? Say it again.";
            prompt = "B  NO DEAL     A  BACK";
        }
        else
        {
            line = "Deal, or no deal?";
            prompt = "START  DEAL     B  NO DEAL     Z  BOARD";
        }
        break;

    case View_FinalBoxReveal:
        line = "Let us see what you had.";
        prompt = "A  NEXT";
        break;

    case View_GameOver:
        line = (game->outcome == NoDealOutcome_DealAccepted) ? "The banker wins this one."
                                                             : "That is your game.";
        prompt = "START  MENU";
        break;
    }

    ui_slab(0, screen_bottom_y(CAPTION_HEIGHT), SCREEN_WIDTH - 1,
            screen_bottom_y(1));

    if (!perf_part_enabled(PerfPart_Caption)) return;

    // The one line that is not a constant string: how many are left this round.
    if (line == NULL)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 10, screen_bottom_y(CAPTION_LINE_UP),
                         "^00%d more to open.", count);
    }
    else if (line[0])
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 10, screen_bottom_y(CAPTION_LINE_UP),
                         "^00%s", line);
    }

    if (prompt[0])
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 10, screen_bottom_y(CAPTION_PROMPT_UP),
                         "^02%s", prompt);
    }
}
