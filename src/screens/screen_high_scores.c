#include "screen_high_scores.h"
#include "../game.h"
#include "../audio/sound.h"
#include "../screens/screen.h"
#include <rdpq.h>
#include "../fonts.h"
#include "../rendering.h"

// Define font ID (assuming it's 1 as set in game.c)
// #define FONT_PACIFICO 1

ScreenHighScoresState *screen_high_scores_create()
{
    ScreenHighScoresState *screen = (ScreenHighScoresState *)malloc(sizeof(*screen));
    // No state needed currently
    return screen;
}

void screen_high_scores_init(ScreenHighScoresState *pScreenState)
{
    // Nothing to init
}

void screen_high_scores_destroy(ScreenHighScoresState *pScreenState)
{
    free(pScreenState);
}

void screen_high_scores_update(ScreenHighScoresState *pScreenState)
{
    // Nothing to update
}

void screen_high_scores_draw(ScreenHighScoresState *pScreenState)
{
    (void)pScreenState;

    rdpq_text_printf(NULL, FONT_SIZE_H1, 20, 44, "^00HIGH SCORES");
    rdpq_text_printf(NULL, FONT_SIZE_BODY, 20, 72, "^02Not implemented yet");
    rdpq_text_printf(NULL, FONT_SIZE_SMALL, 20, screen_bottom_y(14), "^00B  BACK");
}

void screen_high_scores_input(ScreenHighScoresState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].B)
    {
        sound_play_at(SoundFx_Thunk, 1.0f, 0.9f);
        game_change_screen(ScreenMenu);
    }
}
