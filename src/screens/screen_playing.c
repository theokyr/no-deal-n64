#include <stdlib.h>
#include <stdbool.h>
#include <rdpq.h>

#include "screen_playing.h"
#include "../rendering.h"
#include "../game.h"
#include "../ui/money.h"
#include "../fonts.h"
#include "views/playing/view_starting_box_selection.h"
#include "views/playing/view_playing.h"

// Phase timings, in frames (the game runs at the display refresh rate).
#define BANKER_OFFER_DELAY_FRAMES 120 // ~2s of "Banker is thinking..."
#define BOX_REVEAL_DELAY_FRAMES 60    // ~1s holding on an opened box

static void screen_playing_change_view(ScreenPlayingState *pScreenState, PlayingView newView);

// Advances the presentation to wherever the rules have got to. Called after any
// action that can end a round, so there is exactly one place that maps a game
// phase onto a view.
static void screen_playing_follow_game(ScreenPlayingState *pScreenState)
{
    switch (pScreenState->game.phase)
    {
    case NoDealPhase_SelectingPlayerBox:
        screen_playing_change_view(pScreenState, View_SelectingBox);
        break;
    case NoDealPhase_OpeningBoxes:
        screen_playing_change_view(pScreenState, View_OpeningBoxes);
        break;
    case NoDealPhase_BankerOffer:
        screen_playing_change_view(pScreenState, View_BankerOffer);
        break;
    case NoDealPhase_Finished:
        // The player's own box has not been shown yet, so linger on it before
        // the results.
        screen_playing_change_view(pScreenState, View_FinalBoxReveal);
        break;
    }
}

static void screen_playing_change_view(ScreenPlayingState *pScreenState, PlayingView newView)
{
    if (!pScreenState) return;

    PlayingView oldView = pScreenState->view;
    pScreenState->view = newView;

    switch (newView)
    {
    case View_SelectingBox:
        pScreenState->cursorCell = 0;
        break;
    case View_OpeningBoxes:
        pScreenState->revealedBoxIndex = -1;
        // Entering the in-play grid for the first time changes the grid shape,
        // so the cursor has to come back inside it.
        if (oldView == View_SelectingBox) pScreenState->cursorCell = 0;
        break;
    case View_BoxReveal:
        pScreenState->boxRevealDelay = BOX_REVEAL_DELAY_FRAMES;
        break;
    case View_BankerOffer:
        pScreenState->bankerOfferDelay = BANKER_OFFER_DELAY_FRAMES;
        pScreenState->noDealConfirmNeeded = false;
        break;
    case View_FinalBoxReveal:
    case View_GameOver:
        break;
    }
}

ScreenPlayingState *screen_playing_create()
{
    ScreenPlayingState *screen = (ScreenPlayingState *)malloc(sizeof(*screen));
    if (!screen) return NULL;

    screen->view = View_SelectingBox;
    screen->cursorCell = 0;
    screen->pendingBoxIndex = -1;
    screen->revealedBoxIndex = -1;
    screen->noDealConfirmNeeded = false;
    screen->boxRevealDelay = 0;
    screen->bankerOfferDelay = 0;

    screen->box_sealed_sprite = NULL;
    screen->box_unsealed_sprite = NULL;
    screen->cursor_sprite = NULL;

    // Seeded from the hardware counter, so each game deals a different board.
    nodeal_init(&screen->game, (unsigned)TICKS_READ());

    return screen;
}

void screen_playing_init(ScreenPlayingState *pScreenState)
{
    if (pScreenState == NULL) return;

    pScreenState->box_sealed_sprite = sprite_load("rom://box_sealed.sprite");
    pScreenState->box_unsealed_sprite = sprite_load("rom://box_unsealed.sprite");
    pScreenState->cursor_sprite = sprite_load("rom://cursor.sprite");

    if (!pScreenState->box_sealed_sprite || !pScreenState->box_unsealed_sprite || !pScreenState->cursor_sprite)
    {
        debugf("Failed to load one or more sprites\n");
        screen_playing_change_view(pScreenState, View_GameOver);
        return;
    }

    screen_playing_change_view(pScreenState, View_SelectingBox);
}

void screen_playing_destroy(ScreenPlayingState *pScreenState)
{
    if (pScreenState == NULL) return;

    // The game state owns no allocations, so there is nothing to tear down
    // beyond the sprites and the struct itself.
    if (pScreenState->box_sealed_sprite) sprite_free(pScreenState->box_sealed_sprite);
    if (pScreenState->box_unsealed_sprite) sprite_free(pScreenState->box_unsealed_sprite);
    if (pScreenState->cursor_sprite) sprite_free(pScreenState->cursor_sprite);

    free(pScreenState);
}

// --- Grid mapping ----------------------------------------------------------

GridLayout screen_playing_grid(const ScreenPlayingState *pScreenState)
{
    if (pScreenState && pScreenState->view != View_SelectingBox)
    {
        return (GridLayout){VIEW_PLAYING_NUM_ROWS, VIEW_PLAYING_NUM_COLS,
                            BOX_SPRITE_WIDTH, BOX_SPRITE_HEIGHT, VIEW_PLAYING_GAP};
    }
    return (GridLayout){VIEW_SELECTION_NUM_ROWS, VIEW_SELECTION_NUM_COLS,
                        BOX_SPRITE_WIDTH, BOX_SPRITE_HEIGHT, VIEW_SELECTION_GAP};
}

int screen_playing_cell_count(const ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return 0;
    // Before a box is kept every box is on the board; afterwards the kept box
    // leaves the grid.
    return (pScreenState->view == View_SelectingBox) ? NUM_BOXES : NUM_BOXES - 1;
}

int screen_playing_box_at_cell(const ScreenPlayingState *pScreenState, int cell)
{
    if (!pScreenState || cell < 0) return -1;
    if (pScreenState->view == View_SelectingBox)
    {
        return (cell < NUM_BOXES) ? cell : -1;
    }
    return nodeal_in_play_index(&pScreenState->game, cell);
}

// --- Update ----------------------------------------------------------------

void screen_playing_update(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    switch (pScreenState->view)
    {
    case View_BoxReveal:
        if (pScreenState->boxRevealDelay > 0) pScreenState->boxRevealDelay--;
        break;
    case View_BankerOffer:
        if (pScreenState->bankerOfferDelay > 0) pScreenState->bankerOfferDelay--;
        break;
    default:
        break;
    }
}

// --- Draw ------------------------------------------------------------------

void screen_playing_draw(ScreenPlayingState *pScreenState)
{
    if (pScreenState == NULL)
    {
        rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 35, 10, "^00FATAL: NULL SCREEN STATE.");
        return;
    }

    if (!pScreenState->box_sealed_sprite || !pScreenState->box_unsealed_sprite || !pScreenState->cursor_sprite)
    {
        rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 35, 30, "^00ERROR: Sprites not loaded.");
        return;
    }

    const NoDealGame *game = &pScreenState->game;

    switch (pScreenState->view)
    {
    case View_SelectingBox:
        view_starting_box_selection_draw(pScreenState, pScreenState->box_unsealed_sprite,
                                        pScreenState->box_sealed_sprite, pScreenState->cursor_sprite);
        break;
    case View_OpeningBoxes:
        view_playing_draw(pScreenState, pScreenState->box_unsealed_sprite,
                          pScreenState->box_sealed_sprite, pScreenState->cursor_sprite);
        break;
    case View_BoxReveal:
        if (pScreenState->revealedBoxIndex >= 0 && pScreenState->revealedBoxIndex < NUM_BOXES)
        {
            const NoDealBox *revealed = &game->boxes[pScreenState->revealedBoxIndex];

            int centerX = SCREEN_WIDTH / 2 - BOX_SPRITE_WIDTH;
            int centerY = SCREEN_HEIGHT / 2 - BOX_SPRITE_HEIGHT;

            rdpq_sprite_blit(pScreenState->box_unsealed_sprite, centerX, centerY, NULL);
            rdpq_text_printf(NULL, FONT_SIZE_BODY, centerX, centerY - 20, "^00#%d", revealed->number);

            char prize[32];
            if (revealed->trashName)
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_WIDTH / 2 - 40,
                                 centerY + BOX_SPRITE_HEIGHT + 20, "^00%s", revealed->trashName);
            }
            else
            {
                money_format(prize, sizeof(prize), revealed->prizeValue);
                rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_WIDTH / 2 - 40,
                                 centerY + BOX_SPRITE_HEIGHT + 20, "^00%s", prize);
            }
        }
        break;
    case View_BankerOffer:
        rdpq_text_printf(NULL, FONT_SIZE_H2, 85, 55, "^00BANKER OFFER");

        if (pScreenState->bankerOfferDelay <= 0)
        {
            char offer[24];
            money_format(offer, sizeof(offer), (int)game->bankerOffer);
            rdpq_text_printf(NULL, FONT_SIZE_BODY, 100, 100, "^00%s", offer);

            if (pScreenState->noDealConfirmNeeded)
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, 35, 150, "^00Press B again to confirm NO DEAL");
            }
            else
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, 35, 150, "^00Deal (START) or No Deal (B)?");
            }
        }
        else
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, 65, 150, "^00Banker is thinking...");
        }
        break;
    case View_FinalBoxReveal:
    {
        rdpq_text_printf(NULL, FONT_SIZE_H2, 80, 55, "^00REVEALING YOUR BOX...");

        const NoDealBox *playerBox = nodeal_player_box(game);
        if (playerBox)
        {
            int boxX = (SCREEN_WIDTH - BOX_SPRITE_WIDTH) / 2;
            int boxY = 90;
            rdpq_sprite_blit(pScreenState->box_unsealed_sprite, boxX, boxY, NULL);

            if (playerBox->trashName)
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, boxX - 10, boxY + BOX_SPRITE_HEIGHT + 10,
                                 "^00%s", playerBox->trashName);
            }
            else
            {
                char prize[32];
                money_format(prize, sizeof(prize), playerBox->prizeValue);
                rdpq_text_printf(NULL, FONT_SIZE_BODY, boxX - 10, boxY + BOX_SPRITE_HEIGHT + 10,
                                 "^00%s", prize);
            }
        }
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 70, 160, "^00Press A/Start to continue");
        break;
    }
    case View_GameOver:
    {
        rdpq_text_printf(NULL, FONT_SIZE_H1, 100, 80, "^00GAME OVER");

        const NoDealBox *playerBox = nodeal_player_box(game);
        char value[32];

        if (game->outcome == NoDealOutcome_DealAccepted)
        {
            money_format(value, sizeof(value), (int)game->acceptedOffer);
            rdpq_text_printf(NULL, FONT_SIZE_BODY, 50, 120, "^00You accepted the offer: %s", value);
        }
        else if (playerBox)
        {
            if (playerBox->trashName)
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, 50, 120, "^00Your box contained: %s",
                                 playerBox->trashName);
            }
            else
            {
                money_format(value, sizeof(value), playerBox->prizeValue);
                rdpq_text_printf(NULL, FONT_SIZE_BODY, 50, 120, "^00Your box contained: %s", value);
            }
        }
        else
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, 50, 120, "^00Game finished.");
        }
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 70, 160, "^00Press Start/B to return");
        break;
    }
    }

    // Common HUD.
    if (pScreenState->view == View_OpeningBoxes)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 10, 220, "^00Round: %d Boxes To Open: %d",
                         game->round, nodeal_boxes_left_this_round(game));
    }

    const NoDealBox *playerBox = nodeal_player_box(game);
    if (playerBox)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 230, 10, "^00Your Box: %d", playerBox->number);
    }
}

// --- Input -----------------------------------------------------------------

void screen_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    if (pScreenState == NULL) return;

    switch (pScreenState->view)
    {
    case View_SelectingBox:
        view_starting_box_selection_input(pScreenState, keys);
        // A highlights a box; Start commits it and begins the game.
        if (keys.c[0].start && pScreenState->pendingBoxIndex >= 0)
        {
            if (nodeal_choose_player_box(&pScreenState->game, pScreenState->pendingBoxIndex))
            {
                screen_playing_follow_game(pScreenState);
            }
        }
        break;

    case View_OpeningBoxes:
    {
        int openedBefore = pScreenState->game.totalOpened;
        view_playing_input(pScreenState, keys);

        // The view opens boxes through the rules; a newly opened one is what
        // sends us to the reveal beat.
        if (pScreenState->game.totalOpened > openedBefore)
        {
            screen_playing_change_view(pScreenState, View_BoxReveal);
        }
        break;
    }

    case View_BoxReveal:
        if (pScreenState->boxRevealDelay <= 0 || keys.c[0].A || keys.c[0].start)
        {
            pScreenState->revealedBoxIndex = -1;
            screen_playing_follow_game(pScreenState);
        }
        break;

    case View_BankerOffer:
        if (pScreenState->bankerOfferDelay > 0) break;

        if (pScreenState->noDealConfirmNeeded)
        {
            if (keys.c[0].B)
            {
                if (nodeal_reject_deal(&pScreenState->game))
                {
                    pScreenState->noDealConfirmNeeded = false;
                    screen_playing_follow_game(pScreenState);
                }
            }
            else if (keys.c[0].A || keys.c[0].start)
            {
                pScreenState->noDealConfirmNeeded = false;
            }
        }
        else if (keys.c[0].start)
        {
            if (nodeal_accept_deal(&pScreenState->game))
            {
                // Taking the deal skips straight to the results.
                screen_playing_change_view(pScreenState, View_GameOver);
            }
        }
        else if (keys.c[0].B)
        {
            pScreenState->noDealConfirmNeeded = true;
        }
        break;

    case View_FinalBoxReveal:
        if (keys.c[0].A || keys.c[0].start)
        {
            screen_playing_change_view(pScreenState, View_GameOver);
        }
        break;

    case View_GameOver:
        if (keys.c[0].start || keys.c[0].B)
        {
            game_change_screen(ScreenMenu);
        }
        break;
    }
}
