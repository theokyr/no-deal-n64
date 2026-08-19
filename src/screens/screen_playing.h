#ifndef SCREEN_PLAYING_H
#define SCREEN_PLAYING_H
#include <stdlib.h>
#include <stdbool.h>
#include <libdragon.h>

#include "../logic/nodeal.h"
#include "../rendering.h"
#include "../ui/grid.h"

// Grid shapes. The selection grid shows all 26 boxes; once the player has kept
// one, the remaining 25 are laid out in a 5x5.
#define VIEW_SELECTION_NUM_ROWS 4
#define VIEW_SELECTION_NUM_COLS 7
#define VIEW_SELECTION_GAP 5

#define VIEW_PLAYING_NUM_ROWS 5
#define VIEW_PLAYING_NUM_COLS 5
#define VIEW_PLAYING_GAP 20

// What the player is looking at. This is presentation only: the beats that
// exist purely to show something (a revealed box, the final box, the results)
// have no counterpart in the rules, and the rules' phases are queried from
// NoDealGame rather than mirrored here.
typedef enum
{
    View_SelectingBox,   // choosing the box to keep
    View_OpeningBoxes,   // opening boxes for the round
    View_BoxReveal,      // holding on a box that was just opened
    View_BankerOffer,    // offer on screen, deal or no deal
    View_FinalBoxReveal, // opening the player's own box
    View_GameOver        // results
} PlayingView;

typedef struct ScreenPlayingState ScreenPlayingState;
struct ScreenPlayingState
{
    NoDealGame game; // the rules; see src/logic/nodeal.h

    PlayingView view;

    // --- Presentation state -------------------------------------------------
    int cursorCell;       // cell index in the current grid, not a box index
    int pendingBoxIndex;  // box highlighted with A, committed with Start (-1 none)
    int revealedBoxIndex; // box being held on in View_BoxReveal (-1 none)
    bool noDealConfirmNeeded;
    int boxRevealDelay;   // frames left in View_BoxReveal
    int bankerOfferDelay; // frames of "Banker is thinking..."

    sprite_t *box_sealed_sprite;
    sprite_t *box_unsealed_sprite;
    sprite_t *cursor_sprite;
};

ScreenPlayingState *screen_playing_create();
void screen_playing_init(ScreenPlayingState *pScreenState);
void screen_playing_destroy(ScreenPlayingState *pScreenState);
void screen_playing_update(ScreenPlayingState *pScreenState);
void screen_playing_draw(ScreenPlayingState *pScreenState);
void screen_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys);

// Grid shape for the view currently on screen, and the box a grid cell shows
// (-1 if the cell is empty). Views use these instead of knowing the rules.
GridLayout screen_playing_grid(const ScreenPlayingState *pScreenState);
int screen_playing_box_at_cell(const ScreenPlayingState *pScreenState, int cell);
int screen_playing_cell_count(const ScreenPlayingState *pScreenState);

#endif
