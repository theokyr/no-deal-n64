#include "view_playing.h"
#include "../../../audio/sound.h"
#include "../../../perf.h"
#include "../../../scene/scene.h"
#include <rdpq.h>
#include "../../../fonts.h"
#include "../../../rendering.h"
#include "../../../ui/grid.h"
#include "../../../ui/money.h"
#include "../../../ui/panel.h"
#include "../../../ui/prompt.h"

void view_playing_draw(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    screen_playing_headline("OPEN A CASE", 0);

    view_boxes_draw_cursor(pScreenState);
}

// The corner readouts sit against the top of the frame, where four of the six
// cameras have a lit wall. A word that has to be read gets something to be read
// against, the same way the lower third does -- these two panels are the whole
// of it, and they are sized to the words rather than run across the frame.
#define STATUS_BASELINE 14
#define STATUS_PANEL_TOP 3
#define STATUS_PANEL_BOTTOM 17

void view_playing_draw_status(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;
    if (!perf_part_enabled(PerfPart_Status)) return;

    const NoDealGame *game = &pScreenState->game;

    if (pScreenState->view == View_OpeningBoxes)
    {
        ui_panel(SCREEN_SAFE_LEFT - 6, STATUS_PANEL_TOP,
                 SCREEN_SAFE_LEFT + 48, STATUS_PANEL_BOTTOM);
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, SCREEN_SAFE_LEFT, STATUS_BASELINE,
                         "^02ROUND %d", game->round);
    }

    // The number of the case the player kept, in the corner for the whole
    // game. The case itself is on the table and in shot from the wide camera,
    // but it is twenty pixels tall there and its own number is four.
    const NoDealBox *playerBox = nodeal_player_box(game);
    if (playerBox)
    {
        // Right-aligned against the safe area rather than at a fixed x: the
        // help text on the settings screen came back off the end of a real CRT
        // for exactly this reason, and this line is two characters longer.
        const int right = SCREEN_SAFE_RIGHT;
        const int left = right - 66;
        ui_panel(left - 6, STATUS_PANEL_TOP, right + 4, STATUS_PANEL_BOTTOM);
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, left, STATUS_BASELINE,
                         "^01YOUR CASE %d", playerBox->number);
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

void view_playing_draw_board(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    const NoDealGame *game = &pScreenState->game;

    const int rowHeight = board_row_height();

    ui_panel_accent(BOARD_MARGIN - 4, BOARD_TOP - 20,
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

    static const UiPrompt boardPrompts[] = {
        {UiButton_R, "PIN"},
        {UiButton_Z, "HOLD"},
    };
    ui_prompt_row(BOARD_MARGIN, BOARD_TOP + 12 + 12 * rowHeight, boardPrompts, 2);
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
#define CAPTION_PROMPT_UP 16

void view_playing_draw_caption(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    const NoDealGame *game = &pScreenState->game;
    const char *line = "";
    int count = 0;

    // The controls for this beat. Written as glyph-and-word pairs rather than
    // as a string, because a player finds the blue button on the pad by its
    // colour before they have read anything -- see src/ui/prompt.h.
    UiPrompt prompts[UI_PROMPT_MAX];
    int promptCount = 0;

    switch (pScreenState->view)
    {
    case View_SelectingBox:
        if (pScreenState->pendingBoxIndex >= 0)
        {
            line = "That one? Lock it in.";
            prompts[promptCount++] = (UiPrompt){UiButton_Start, "KEEP IT"};
            prompts[promptCount++] = (UiPrompt){UiButton_Dpad, "CHANGE"};
        }
        else
        {
            line = "Pick a case to keep.";
            prompts[promptCount++] = (UiPrompt){UiButton_Dpad, "MOVE"};
            prompts[promptCount++] = (UiPrompt){UiButton_A, "CHOOSE"};
        }
        break;

    case View_OpeningBoxes:
        count = nodeal_boxes_left_this_round(game);
        line = (count == 1) ? "One more to open." : NULL;
        prompts[promptCount++] = (UiPrompt){UiButton_A, "OPEN"};
        prompts[promptCount++] = (UiPrompt){UiButton_Z, "BOARD"};
        prompts[promptCount++] = (UiPrompt){UiButton_R, "PIN"};
        break;

    case View_BoxReveal:
        line = "";
        prompts[promptCount++] = (UiPrompt){UiButton_A, "NEXT"};
        break;

    case View_BankerOffer:
        if (pScreenState->bankerOfferDelay > 0)
        {
            // Two beats, and the caption says which one this is: the phone
            // ringing on the table, then the man deciding. See
            // screen_playing_camera.
            line = screen_playing_banker_ringing(pScreenState)
                       ? "That will be the banker."
                       : "He is working out a number.";
            prompts[promptCount++] = (UiPrompt){UiButton_A, "SKIP"};
        }
        else if (pScreenState->noDealConfirmNeeded)
        {
            line = "No deal? Say it again.";
            prompts[promptCount++] = (UiPrompt){UiButton_B, "NO DEAL"};
            prompts[promptCount++] = (UiPrompt){UiButton_A, "BACK"};
        }
        else
        {
            line = "Deal, or no deal?";
            prompts[promptCount++] = (UiPrompt){UiButton_Start, "DEAL"};
            prompts[promptCount++] = (UiPrompt){UiButton_B, "NO DEAL"};
            prompts[promptCount++] = (UiPrompt){UiButton_Z, "BOARD"};
        }
        break;

    case View_FinalBoxReveal:
        line = "Let us see what you had.";
        prompts[promptCount++] = (UiPrompt){UiButton_A, "NEXT"};
        break;

    case View_GameOver:
        line = (game->outcome == NoDealOutcome_DealAccepted) ? "The banker wins this one."
                                                             : "That is your game.";
        prompts[promptCount++] = (UiPrompt){UiButton_Start, "MENU"};
        break;
    }

    ui_panel_accent(0, screen_bottom_y(CAPTION_HEIGHT), SCREEN_WIDTH - 1,
                    screen_bottom_y(1));

    if (!perf_part_enabled(PerfPart_Caption)) return;

    // The one line that is not a constant string: how many are left this round.
    if (line == NULL)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                         screen_bottom_y(CAPTION_LINE_UP),
                         "^00%d more to open.", count);
    }
    else if (line[0])
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                         screen_bottom_y(CAPTION_LINE_UP), "^00%s", line);
    }

    ui_prompt_row(SCREEN_SAFE_LEFT, screen_bottom_y(CAPTION_PROMPT_UP),
                  prompts, promptCount);
}
