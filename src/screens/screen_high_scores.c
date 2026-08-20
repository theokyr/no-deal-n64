#include "screen_high_scores.h"
#include "../game.h"
#include "../audio/sound.h"
#include "../screens/screen.h"
#include <rdpq.h>
#include "../fonts.h"
#include "../rendering.h"
#include "../ui/money.h"
#include "../ui/panel.h"
#include "../ui/prompt.h"

ScreenHighScoresState *screen_high_scores_create()
{
    ScreenHighScoresState *screen = (ScreenHighScoresState *)malloc(sizeof(*screen));
    // No state of its own: the table belongs to State, which is what lets it
    // outlive the screen that shows it. This is a view over it.
    return screen;
}

void screen_high_scores_init(ScreenHighScoresState *pScreenState)
{
    (void)pScreenState;
}

void screen_high_scores_destroy(ScreenHighScoresState *pScreenState)
{
    free(pScreenState);
}

void screen_high_scores_update(ScreenHighScoresState *pScreenState)
{
    (void)pScreenState;
}

// How each result was arrived at, in the width a column has. "Deal" and
// "case n" are different endings and the board is not worth reading if it does
// not say which one happened.
static const char *result_note(const SessionResult *result, char *buffer, size_t size)
{
    if (result->tookDeal) return "took the deal";
    if (result->junk) return "kept the junk";
    snprintf(buffer, size, "kept case %d", result->caseNumber);
    return buffer;
}

void screen_high_scores_draw(ScreenHighScoresState *pScreenState)
{
    (void)pScreenState;

    const State *state = game_state();
    const bool tall = screen_height() >= SCREEN_HEIGHT;
    const int headingY = tall ? 44 : 34;
    const int listTop = headingY + 24;
    // Room for the footnote *and* the prompt strip below the last row. With
    // only the strip accounted for, a 180-line frame put the footnote at y=150
    // against a strip that starts at 150, and the strip -- drawn later, in a
    // pass that claims depth rather than sorting -- covered it.
    const int listBottom = screen_bottom_y(UI_PROMPT_BAR_HEIGHT + 20);

    int pitch = (listBottom - listTop) / STATE_SCORE_COUNT;
    if (pitch > 22) pitch = 22;
    if (pitch < 14) pitch = 14;

    // One panel over the heading, the table and the footnote, so the three
    // read as one card rather than as a card with a caption fallen off it.
    const int footnoteY = listTop + STATE_SCORE_COUNT * pitch + 12;
    ui_panel_accent(12, headingY - 28, SCREEN_WIDTH - 12, footnoteY + 4);
    rdpq_text_printf(NULL, FONT_SIZE_H1, SCREEN_SAFE_LEFT, headingY, "^00HIGH SCORES");

    const int count = state ? state->scoreCount : 0;
    if (count == 0)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT, listTop + pitch,
                         "^02No games finished yet.");
    }

    for (int i = 0; i < count; ++i)
    {
        const SessionResult *result = &state->scores[i];
        const int y = listTop + (i + 1) * pitch - pitch / 3;

        char amount[24];
        money_format(amount, sizeof(amount), result->amount);

        char note[24];
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, SCREEN_SAFE_LEFT, y, "^02%d", i + 1);
        rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT + 16, y,
                         result->amount > 0 ? "^03%s" : "^02%s", amount);
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, SCREEN_SAFE_LEFT + 130, y, "^02%s",
                         result_note(result, note, sizeof(note)));
    }

    // Said plainly rather than left to be discovered. There is no EEPROM and no
    // controller-pak support anywhere in this game, so a board that looked
    // permanent would be lying about what happens when the console goes off.
    rdpq_text_printf(NULL, FONT_SIZE_SMALL, SCREEN_SAFE_LEFT, footnoteY,
                     "^02%d PLAYED THIS SESSION   NOTHING IS SAVED",
                     state ? state->gamesPlayed : 0);

    ui_prompt_bar();
    static const UiPrompt prompts[] = {{UiButton_B, "BACK"}};
    ui_prompt_row(SCREEN_SAFE_LEFT, screen_bottom_y(UI_PROMPT_BAR_BASELINE), prompts, 1);
}

void screen_high_scores_input(ScreenHighScoresState *pScreenState, struct controller_data keys)
{
    (void)pScreenState;

    if (keys.c[0].B || keys.c[0].start)
    {
        sound_play_at(SoundFx_Thunk, 1.0f, 0.9f);
        game_change_screen(ScreenMenu);
    }
}
