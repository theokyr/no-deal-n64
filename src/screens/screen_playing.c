#include <stdlib.h>
#include <stdbool.h>
#include <rdpq.h>

#include "screen_playing.h"
#include "../rendering.h"
#include "../game.h"
#include "../audio/sound.h"
#include "../perf.h"
#include "../ui/money.h"
#include "../fonts.h"
#include "views/playing/view_starting_box_selection.h"
#include "views/playing/view_playing.h"

// Phase timings, in frames (the game runs at the display refresh rate).
#define BANKER_OFFER_DELAY_FRAMES 150 // the whole banker beat plays over this
#define BOX_REVEAL_DELAY_FRAMES 90    // holding on an opened case
#define FINAL_REVEAL_DELAY_FRAMES 120 // the player's own case, held longer

// The first part of the banker beat, on the table rather than in his office.
//
// The phone rang for the whole of this beat while the camera was in the
// banker's office, so the one cue in the game that is a *level* -- a telephone
// ringing -- and the handset animation authored for it both happened off
// screen. The cut also landed before the player had seen what caused it.
//
// So the beat is two shots off one counter: the phone ringing on the table,
// then the cutaway, which is the man who answered it. One counter because
// every timed beat in this game is skippable and a skip has to be able to
// leave the whole thing behind without a second piece of state to unwind --
// and because src/autoplay.c waits this counter out.
#define BANKER_RING_FRAMES 45

// How long a button stays visibly held down. Input is polled after drawing, so
// a press that only lasted while the button was down would never be drawn at
// all -- the screen has already moved on by the next frame.
#define BUTTON_PRESS_FRAMES 18

static void screen_playing_change_view(ScreenPlayingState *pScreenState, PlayingView newView);

bool screen_playing_banker_ringing(const ScreenPlayingState *pScreenState)
{
    if (!pScreenState || pScreenState->view != View_BankerOffer) return false;
    return pScreenState->bankerOfferDelay >
           (BANKER_OFFER_DELAY_FRAMES - BANKER_RING_FRAMES);
}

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

// Puts the cursor on a slot that still holds a case. Called whenever the board
// changes under it: the slot the player just opened is a hole a frame later,
// and leaving the cursor on it would make A do nothing.
static void screen_playing_settle_cursor(ScreenPlayingState *pScreenState)
{
    bool selectable[NUM_BOXES];
    screen_playing_selectable(pScreenState, selectable);

    if (pScreenState->cursorCell >= 0 && pScreenState->cursorCell < NUM_BOXES &&
        selectable[pScreenState->cursorCell])
    {
        return;
    }

    for (int slot = 0; slot < NUM_BOXES; ++slot)
    {
        if (selectable[slot])
        {
            pScreenState->cursorCell = slot;
            return;
        }
    }
}

static void screen_playing_change_view(ScreenPlayingState *pScreenState, PlayingView newView)
{
    if (!pScreenState) return;

    pScreenState->view = newView;

    switch (newView)
    {
    case View_SelectingBox:
        break;
    case View_OpeningBoxes:
        pScreenState->revealedBoxIndex = -1;
        screen_playing_settle_cursor(pScreenState);
        // The bed comes back after every beat that interrupted it, and asking
        // for the cue that is already playing does nothing, so this is a
        // restore rather than a restart.
        sound_music(SoundMusic_Board);
        break;
    case View_BoxReveal:
        pScreenState->boxRevealDelay = BOX_REVEAL_DELAY_FRAMES;
        // The lid, then the crowd, then the sting. The hinge is one sample
        // played slightly low so a case sounds heavier than a menu.
        sound_play_at(SoundFx_Hinge, 0.92f, 0.9f);
        // The prize is known before the lid moves, which is what lets the
        // sting land with the flash rather than after it.
        {
            const int slot = pScreenState->revealedBoxIndex;
            if (slot >= 0 && slot < NUM_BOXES)
            {
                const NoDealBox *box = &pScreenState->game.boxes[slot];
                const SoundSting sting =
                    sound_reveal_sting(box->prizeValue, box->trashName != NULL);
                sound_sting(sting);
                // The crowd agrees with the sting, which is the inverted one:
                // a big number leaving the board is what makes them gasp.
                if (sting == SoundSting_RevealBad || sting == SoundSting_RevealDisaster)
                {
                    sound_play_at(SoundFx_Gasp,
                                  sting == SoundSting_RevealDisaster ? 0.94f : 1.0f, 0.85f);
                }
                else if (sting == SoundSting_RevealGood)
                {
                    sound_play_at(SoundFx_Cheer, 1.04f, 0.7f);
                }
                sound_play_at(SoundFx_Strike, 1.0f, 0.55f);
            }
        }
        break;
    case View_BankerOffer:
        pScreenState->bankerOfferDelay = BANKER_OFFER_DELAY_FRAMES;
        pScreenState->noDealConfirmNeeded = false;
        // The cutaway has its own cue and the offer has another; the second one
        // arrives when the delay runs out, in screen_playing_update.
        sound_music(SoundMusic_Banker);
        break;
    case View_FinalBoxReveal:
        pScreenState->finalRevealDelay = FINAL_REVEAL_DELAY_FRAMES;
        sound_music(SoundMusic_Final);
        break;
    case View_GameOver:
    {
        // What the player leaves with, which is either the offer they took or
        // whatever was in the case they kept -- and nothing at all if that case
        // held a joke item.
        const NoDealGame *game = &pScreenState->game;
        const NoDealBox *playerBox = nodeal_player_box(game);
        int take = 0;
        if (game->outcome == NoDealOutcome_DealAccepted)
        {
            take = (int)game->acceptedOffer;
        }
        else if (playerBox && !playerBox->trashName)
        {
            take = playerBox->prizeValue;
        }

        sound_music(SoundMusic_None);
        sound_sting(sound_ending_sting(take));
        sound_play_at(SoundFx_Cheer, take >= 10000 ? 1.0f : 0.82f,
                      take >= 10000 ? 0.95f : 0.5f);

        // The result goes on the session board. Here rather than anywhere else
        // for the same reason the ending sting is: this is the one place that
        // has already worked out what the player actually walks away with,
        // which neither the rules' outcome flag nor the case alone can say.
        state_record_result(game_state(), (SessionResult){
            .amount = take,
            .caseNumber = playerBox ? playerBox->number : 0,
            .tookDeal = game->outcome == NoDealOutcome_DealAccepted,
            .junk = playerBox && playerBox->trashName != NULL,
        });
        break;
    }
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
    screen->finalRevealDelay = 0;
    screen->boardPinned = false;
    screen->boardVisible = false;
    nodeal_prize_ladder(screen->ladder);
    screen->pressedButton = -1;
    screen->pressedButtonFrames = 0;

    // Seeded from the hardware counter, so each game deals a different board.
    nodeal_init(&screen->game, (unsigned)TICKS_READ());

    return screen;
}

void screen_playing_init(ScreenPlayingState *pScreenState)
{
    if (pScreenState == NULL) return;

    // No sprites: the cases, their numbers and the board are all geometry now,
    // and the selection marker is text drawn over the case it is on.
    screen_playing_change_view(pScreenState, View_SelectingBox);

    // Silence while the player picks the case they will keep. The menu theme
    // must not follow them in, and the board bed does not start until there is
    // a board to play under -- it arrives with View_OpeningBoxes, once the
    // choice is made. Leaving this beat quiet is what makes that entrance land.
    sound_music(SoundMusic_None);
}

void screen_playing_destroy(ScreenPlayingState *pScreenState)
{
    if (pScreenState == NULL) return;

    // The game state owns no allocations and this screen loads no assets, so
    // there is nothing to tear down beyond the struct itself.
    free(pScreenState);
}

// --- Grid mapping ----------------------------------------------------------

GridLayout screen_playing_grid(void)
{
    return (GridLayout){VIEW_GRID_NUM_ROWS, VIEW_GRID_NUM_COLS,
                        BOX_SPRITE_WIDTH, BOX_SPRITE_HEIGHT, VIEW_GRID_GAP};
}

void screen_playing_selectable(const ScreenPlayingState *pScreenState, bool *out)
{
    if (!out) return;

    for (int slot = 0; slot < NUM_BOXES; ++slot)
    {
        if (!pScreenState)
        {
            out[slot] = false;
            continue;
        }

        // Before a box is kept every box is a candidate; afterwards the rules
        // already know which are still in play, and the player's own is not.
        out[slot] = (pScreenState->game.playerBoxIndex < 0)
                        ? !pScreenState->game.boxes[slot].isOpen
                        : nodeal_box_in_play(&pScreenState->game, slot);
    }
}

// --- Dressing --------------------------------------------------------------

// Which prop comes out of a box. Money picks a stack sized to the amount, so
// the player reads roughly what they won before the number arrives; a joke
// prize picks one of the five props, chosen from the box index so that the
// same box always produces the same object within a game.
static StudioPrize screen_playing_prize_prop(const NoDealBox *box, int index)
{
    if (!box) return StudioPrize_None;

    if (box->trashName)
    {
        static const StudioPrize trash[] = {
            StudioPrize_TrashDuck, StudioPrize_TrashApple, StudioPrize_TrashBanana,
            StudioPrize_TrashSpoon, StudioPrize_TrashPencil};
        return trash[(unsigned)index % (sizeof(trash) / sizeof(trash[0]))];
    }

    if (box->prizeValue < 1000) return StudioPrize_CashSmall;
    if (box->prizeValue < 100000) return StudioPrize_CashMedium;
    return StudioPrize_CashLarge;
}

// Translates the rules into what the set should look like. This is the only
// place the two meet: src/scene/ knows nothing about NoDealGame, and everything
// it needs is in this struct.
static void screen_playing_dress(ScreenPlayingState *pScreenState, Studio *studio)
{
    StudioDressing dressing;
    studio_dressing_default(&dressing);

    const NoDealGame *game = &pScreenState->game;

    for (int slot = 0; slot < NUM_BOXES; ++slot)
    {
        // A case is in the wall unless it has been opened or taken out of it.
        dressing.caseInGrid[slot] = !game->boxes[slot].isOpen &&
                                    slot != game->playerBoxIndex;
    }


    dressing.playerCase = game->playerBoxIndex;

    // The reveal beat runs backwards on a frame counter, so progress is what
    // is left of it inverted. Driving the whole choreography -- lid, prize and
    // flash -- from one number is what makes skipping the beat coherent:
    // there is nothing to leave half finished.
    if (pScreenState->view == View_BoxReveal && pScreenState->revealedBoxIndex >= 0)
    {
        const NoDealBox *box = &game->boxes[pScreenState->revealedBoxIndex];
        dressing.revealCase = pScreenState->revealedBoxIndex;
        dressing.revealPrize = screen_playing_prize_prop(box, pScreenState->revealedBoxIndex);
        dressing.revealProgress =
            1.0f - (float)pScreenState->boxRevealDelay / (float)BOX_REVEAL_DELAY_FRAMES;
    }
    // The end of the game is the same beat in a different place: the case on
    // the table opens rather than one in the wall, and the host works it
    // instead of an assistant.
    else if (pScreenState->view == View_FinalBoxReveal && game->playerBoxIndex >= 0)
    {
        const NoDealBox *box = nodeal_player_box(game);
        dressing.revealCase = STUDIO_PLAYER_CASE_SLOT;
        dressing.revealPrize = screen_playing_prize_prop(box, game->playerBoxIndex);
        dressing.revealProgress =
            1.0f - (float)pScreenState->finalRevealDelay / (float)FINAL_REVEAL_DELAY_FRAMES;
    }
    // The results are read over the open case, so it stays open. A player who
    // took the deal never opened theirs, and it stays shut on the table.
    else if (pScreenState->view == View_GameOver &&
             game->outcome == NoDealOutcome_KeptBox && game->playerBoxIndex >= 0)
    {
        const NoDealBox *box = nodeal_player_box(game);
        dressing.revealCase = STUDIO_PLAYER_CASE_SLOT;
        dressing.revealPrize = screen_playing_prize_prop(box, game->playerBoxIndex);
        dressing.revealProgress = 1.0f;
    }

    // The ladder. Entry 0 of each board's half is the junk entry; the rest are
    // the money values ascending, so the two boards split low and high the way
    // the show's do. An amount is struck off when the case holding it has been
    // opened -- the player's own case is still in play, which is the whole
    // tension of the board.
    int junkLeft = 0;
    for (int box = 0; box < NUM_BOXES; ++box)
    {
        if (game->boxes[box].trashName && !game->boxes[box].isOpen) ++junkLeft;
    }

    for (int slot = 0; slot < STUDIO_VALUE_SLOTS; ++slot)
    {
        const int board = slot / STUDIO_VALUE_PER_BOARD;
        const int row = slot % STUDIO_VALUE_PER_BOARD;

        // Two junk entries at the foot of each board, four in total, which is
        // how many trash boxes the rules deal.
        if (row < NUM_TRASH_BOXES / 2)
        {
            dressing.valueCell[slot] = 0;
            dressing.valueTaken[slot] = (board * (NUM_TRASH_BOXES / 2) + row) >= junkLeft;
            continue;
        }

        const int ladderIndex = board * (STUDIO_VALUE_PER_BOARD - NUM_TRASH_BOXES / 2) +
                                (row - NUM_TRASH_BOXES / 2);
        if (ladderIndex >= NUM_PRIZES)
        {
            dressing.valueCell[slot] = 0;
            dressing.valueTaken[slot] = true;
            continue;
        }

        // Cell 0 is the junk entry, so the ladder starts at cell 1.
        dressing.valueCell[slot] = (unsigned char)(ladderIndex + 1);
        dressing.valueTaken[slot] = true;
        for (int box = 0; box < NUM_BOXES; ++box)
        {
            if (game->boxes[box].prizeValue == pScreenState->ladder[ladderIndex])
            {
                dressing.valueTaken[slot] = game->boxes[box].isOpen;
                break;
            }
        }
    }

    // The host presents an offer and applauds a result. He is not in shot for
    // a reveal in the wall, so that beat leaves him alone.
    switch (pScreenState->view)
    {
    case View_BankerOffer:
        dressing.hostPose = (pScreenState->bankerOfferDelay > 0) ? StudioHostPose_Idle
                                                                 : StudioHostPose_Present;
        break;
    case View_GameOver:
        dressing.hostPose = StudioHostPose_Clap;
        break;
    default:
        dressing.hostPose = StudioHostPose_Idle;
        break;
    }

    dressing.pressedButton = pScreenState->pressedButton;
    // Only for the first shot of the beat. By the time the camera is in the
    // banker's office he has picked the handset up, and a phone still ringing
    // behind him would say he had not.
    dressing.phoneRinging = screen_playing_banker_ringing(pScreenState);

    // The one cue in the game that is a level rather than an event, and it is
    // driven from the same flag the set uses to animate the handset -- so the
    // ring cannot outlive the shot, including when the player skips it. Making
    // it an event would mean finding every way the beat can end; this way there
    // is nothing to miss.
    sound_loop(SoundLoop_Ring, dressing.phoneRinging);

    // What leans out of the wall: the case the cursor is on while the player is
    // choosing, and the case being opened while the camera is in on it. On an
    // offer, nothing -- the board is background there.
    if (pScreenState->view == View_SelectingBox || pScreenState->view == View_OpeningBoxes)
    {
        dressing.highlightedCase = pScreenState->cursorCell;
    }
    else if (pScreenState->view == View_BoxReveal)
    {
        dressing.highlightedCase = pScreenState->revealedBoxIndex;
    }

    studio_set_dressing(studio, &dressing);
}

// Which camera each beat is seen through. The banker offer is two shots: the
// cutaway while he is deciding, and the table once the number is on the screen.
static StudioView screen_playing_camera(const ScreenPlayingState *pScreenState)
{
    switch (pScreenState->view)
    {
    case View_SelectingBox:
    case View_OpeningBoxes:
        return StudioView_WideGrid;
    case View_BoxReveal:
        return StudioView_CaseReveal;
    case View_BankerOffer:
        // Three shots off one counter: the phone ringing on the table, the
        // cutaway to the man who answered it, and the table again once the
        // number is on the screen. The first and the last are the same camera,
        // so the beat opens and closes in the same place.
        if (pScreenState->bankerOfferDelay <= 0) return StudioView_OfferTable;
        return screen_playing_banker_ringing(pScreenState) ? StudioView_OfferTable
                                                           : StudioView_Banker;
    case View_FinalBoxReveal:
    case View_GameOver:
        return StudioView_PlayerCase;
    }
    return StudioView_WideGrid;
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
        if (pScreenState->bankerOfferDelay > 0)
        {
            --pScreenState->bankerOfferDelay;
            if (pScreenState->bankerOfferDelay ==
                BANKER_OFFER_DELAY_FRAMES - BANKER_RING_FRAMES)
            {
                // The handset coming off the cradle, which is what the cut to
                // his office is answering. The ring loop stops on the same
                // frame, because it is driven by the same test.
                sound_play_at(SoundFx_Latch, 0.72f, 0.8f);
            }
            else if (pScreenState->bankerOfferDelay == 0)
            {
                // The cutaway is over and the number is on the table. The
                // camera swings back at the same moment, so the sting is the
                // cut.
                sound_sting(SoundSting_OfferLands);
                sound_music(SoundMusic_Offer);
            }
        }
        break;
    case View_FinalBoxReveal:
        if (pScreenState->finalRevealDelay > 0) pScreenState->finalRevealDelay--;
        break;
    default:
        break;
    }

    if (pScreenState->pressedButtonFrames > 0 && --pScreenState->pressedButtonFrames == 0)
    {
        pScreenState->pressedButton = -1;
    }

    Studio *studio = game_studio();
    if (!studio) return;

    screen_playing_dress(pScreenState, studio);
    studio_focus_case(studio, pScreenState->revealedBoxIndex);
    studio_camera_set(studio, screen_playing_camera(pScreenState));
    studio_update(studio);
}

// --- Draw ------------------------------------------------------------------

void screen_playing_draw_3d(ScreenPlayingState *pScreenState)
{
    (void)pScreenState;

    Studio *studio = game_studio();
    if (studio) studio_draw(studio);
}

// The headline. The geometry lives in screen_playing.h, because the two playing
// views draw their own titles and lines at the same baselines.
//
// There is deliberately no panel behind it. One was built, and on a television
// it turned out to cost more than it bought: a fixed rectangle two hundred
// pixels wide across the top left of the frame, sitting over the case grid and
// the crowd on every shot of the game whether the words in it needed the
// contrast or not. The display face carries a one-pixel outline of its own,
// which is exactly what it is for, and `lines` survives only as a shape
// argument so the call sites keep saying what they draw.
void screen_playing_headline(const char *title)
{
    if (!perf_part_enabled(PerfPart_Heading)) return;
    rdpq_text_printf(NULL, FONT_SIZE_H2, SCREEN_SAFE_LEFT, HEADLINE_TITLE_BASE,
                     "^00%s", title);
}

void screen_playing_draw(ScreenPlayingState *pScreenState)
{
    if (pScreenState == NULL)
    {
        rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 35, 10, "^00FATAL: NULL SCREEN STATE.");
        return;
    }

    const NoDealGame *game = &pScreenState->game;

    switch (pScreenState->view)
    {
    case View_SelectingBox:
        view_starting_box_selection_draw(pScreenState);
        break;
    case View_OpeningBoxes:
        view_playing_draw(pScreenState);
        break;
    case View_BoxReveal:
        if (pScreenState->revealedBoxIndex >= 0 && pScreenState->revealedBoxIndex < NUM_BOXES)
        {
            const NoDealBox *revealed = &game->boxes[pScreenState->revealedBoxIndex];

            screen_playing_headline("CASE");
            rdpq_text_printf(NULL, FONT_SIZE_H2, SCREEN_SAFE_LEFT + 76,
                             HEADLINE_TITLE_BASE, "^01%d", revealed->number);

            char prize[32];
            if (revealed->trashName)
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                                 HEADLINE_LINE_BASE, "^00%s", revealed->trashName);
            }
            else
            {
                money_format(prize, sizeof(prize), revealed->prizeValue);
                rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                                 HEADLINE_LINE_BASE, "^03%s", prize);
            }
        }
        break;
    case View_BankerOffer:
        if (pScreenState->bankerOfferDelay <= 0)
        {
            char offer[24];
            money_format(offer, sizeof(offer), (int)game->bankerOffer);
            screen_playing_headline("THE OFFER");
            rdpq_text_printf(NULL, FONT_SIZE_H1, SCREEN_SAFE_LEFT,
                             HEADLINE_LINE2_BASE, "^03%s", offer);
        }
        else if (screen_playing_banker_ringing(pScreenState))
        {
            screen_playing_headline("THE PHONE");
        }
        else
        {
            screen_playing_headline("THE BANKER");
        }
        break;
    case View_FinalBoxReveal:
    {
        const NoDealBox *playerBox = nodeal_player_box(game);
        screen_playing_headline("YOUR CASE");

        if (playerBox)
        {
            if (playerBox->trashName)
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                                 HEADLINE_LINE_BASE, "^02%s", playerBox->trashName);
            }
            else
            {
                char prize[32];
                money_format(prize, sizeof(prize), playerBox->prizeValue);
                rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                                 HEADLINE_LINE_BASE, "^03%s", prize);
            }
        }
        break;
    }
    case View_GameOver:
    {
        const NoDealBox *playerBox = nodeal_player_box(game);
        char value[32];

        // Anton is a 28px display face, so a heading and the line under it need
        // more than eighteen pixels between them -- at the first attempt the
        // caption and the figure sat on top of each other.
        screen_playing_headline("GAME OVER");

        if (game->outcome == NoDealOutcome_DealAccepted)
        {
            money_format(value, sizeof(value), (int)game->acceptedOffer);
            rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                             HEADLINE_LINE_BASE, "^00You took the deal");
            rdpq_text_printf(NULL, FONT_SIZE_H2, SCREEN_SAFE_LEFT,
                             HEADLINE_LINE2_BASE, "^03%s", value);
        }
        else if (playerBox && playerBox->trashName)
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                             HEADLINE_LINE_BASE, "^00Your case held");
            rdpq_text_printf(NULL, FONT_SIZE_H2, SCREEN_SAFE_LEFT,
                             HEADLINE_LINE2_BASE, "^00%s", playerBox->trashName);
        }
        else if (playerBox)
        {
            money_format(value, sizeof(value), playerBox->prizeValue);
            rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT,
                             HEADLINE_LINE_BASE, "^00Your case held");
            rdpq_text_printf(NULL, FONT_SIZE_H2, SCREEN_SAFE_LEFT,
                             HEADLINE_LINE2_BASE, "^03%s", value);
        }
        break;
    }
    }

    view_playing_draw_status(pScreenState);
    view_playing_draw_caption(pScreenState);

    // Last, over everything, because it is what the player asked to see.
    if (pScreenState->boardVisible) view_playing_draw_board(pScreenState);
}

// --- Input -----------------------------------------------------------------

static void screen_playing_press_button(ScreenPlayingState *pScreenState, int button)
{
    pScreenState->pressedButton = button;
    pScreenState->pressedButtonFrames = BUTTON_PRESS_FRAMES;
}

// R pins the board and unpins it; Z shows it for as long as it is held. Held
// state has to be read from get_keys_pressed rather than the screen's own
// keys-down, which only reports the frame a button went down.
static void screen_playing_board_input(ScreenPlayingState *pScreenState,
                                       struct controller_data keys)
{
    if (keys.c[0].R) pScreenState->boardPinned = !pScreenState->boardPinned;

    struct controller_data held = get_keys_pressed();
    pScreenState->boardVisible = pScreenState->boardPinned || held.c[0].Z;
}

void screen_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    if (pScreenState == NULL) return;

    screen_playing_board_input(pScreenState, keys);

    switch (pScreenState->view)
    {
    case View_SelectingBox:
        view_starting_box_selection_input(pScreenState, keys);
        // A highlights a box; Start commits it and begins the game.
        if (keys.c[0].start && pScreenState->pendingBoxIndex >= 0)
        {
            if (nodeal_choose_player_box(&pScreenState->game, pScreenState->pendingBoxIndex))
            {
                sound_sting(SoundSting_Commit);
                sound_play_at(SoundFx_Cheer, 1.0f, 0.6f);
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
        // Skippable, as every timed beat is: the camera moves are there to
        // give the game a pulse, not to make a player who already knows the
        // rules sit through them.
        if (pScreenState->boxRevealDelay <= 0 || keys.c[0].A || keys.c[0].start)
        {
            pScreenState->revealedBoxIndex = -1;
            screen_playing_follow_game(pScreenState);
            screen_playing_settle_cursor(pScreenState);
        }
        break;

    case View_BankerOffer:
        if (pScreenState->bankerOfferDelay > 0)
        {
            if (keys.c[0].A || keys.c[0].start || keys.c[0].B)
            {
                pScreenState->bankerOfferDelay = 0;
                // Skipping a beat must produce the same sound as sitting
                // through it; AGENTS.md's rule that every timed beat is
                // skippable is a rule about the audio too.
                sound_sting(SoundSting_OfferLands);
                sound_music(SoundMusic_Offer);
            }
            break;
        }

        if (pScreenState->noDealConfirmNeeded)
        {
            if (keys.c[0].B)
            {
                screen_playing_press_button(pScreenState, 1);
                sound_sting(SoundSting_NoDeal);
                sound_play_at(SoundFx_Latch, 0.8f, 0.9f);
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
            screen_playing_press_button(pScreenState, 0);
            sound_sting(SoundSting_Deal);
            sound_play_at(SoundFx_Latch, 0.8f, 0.9f);
            if (nodeal_accept_deal(&pScreenState->game))
            {
                // Taking the deal skips the reveal of the player's own case.
                screen_playing_change_view(pScreenState, View_GameOver);
            }
        }
        else if (keys.c[0].B)
        {
            screen_playing_press_button(pScreenState, 1);
            pScreenState->noDealConfirmNeeded = true;
        }
        break;

    case View_FinalBoxReveal:
        if (pScreenState->finalRevealDelay <= 0 || keys.c[0].A || keys.c[0].start)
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
