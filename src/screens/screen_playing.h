#ifndef SCREEN_PLAYING_H
#define SCREEN_PLAYING_H
#include <stdlib.h>
#include <stdbool.h>
#include <libdragon.h>

#include "../logic/nodeal.h"
#include "../rendering.h"
#include "../scene/studio.h"
#include "../ui/grid.h"

// The board, as one shape for the whole game.
//
// There used to be two: a 4x7 selection grid of all 26 boxes, and a 5x5 grid of
// the 25 left after the player kept one, which renumbered every cell whenever a
// box was opened. In 3D a case is a physical object standing in a physical
// place, so its slot is fixed for the whole game and an opened one leaves a
// hole. That means cell index, box index and case slot are all the same number,
// and the 4x7 layout with 26 cells is already the 7/7/7/5 the set is built to.
#define VIEW_GRID_NUM_ROWS 4
#define VIEW_GRID_NUM_COLS 7
#define VIEW_GRID_GAP 5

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
    int cursorCell;       // grid slot, which is also a box index
    int pendingBoxIndex;  // box highlighted with A, committed with Start (-1 none)
    int revealedBoxIndex; // box being held on in View_BoxReveal (-1 none)
    bool noDealConfirmNeeded;
    int boxRevealDelay;   // frames left in View_BoxReveal
    int bankerOfferDelay; // frames of the banker cutaway
    int finalRevealDelay; // frames of the player's own case opening

    // Which button is shown held down, and for how many more frames. The press
    // has to outlive the input that caused it, because input is polled after
    // drawing and the screen changes on the same frame.
    int pressedButton;
    int pressedButtonFrames;

    // The money values on the board, ascending. Fetched once when the screen
    // is created, because it is the same twenty-two numbers every game.
    int ladder[NUM_PRIZES];

    // The full 2D prize board: R sticks it on screen, Z shows it while held.
    // Both, because the two are different jobs -- a glance mid-decision, and a
    // long look before committing to one.
    bool boardPinned;
    bool boardVisible;
};

ScreenPlayingState *screen_playing_create();
void screen_playing_init(ScreenPlayingState *pScreenState);
void screen_playing_destroy(ScreenPlayingState *pScreenState);
void screen_playing_update(ScreenPlayingState *pScreenState);
void screen_playing_draw_3d(ScreenPlayingState *pScreenState);
void screen_playing_draw(ScreenPlayingState *pScreenState);
void screen_playing_input(ScreenPlayingState *pScreenState, struct controller_data keys);

// The grid the cursor moves in. One shape for every view, so this takes no
// state beyond the layout constants -- kept as a function because the views
// pass it to src/ui/grid.c.
GridLayout screen_playing_grid(void);

// Whether the cursor may land on a slot: a box that is still in play and is not
// the player's own. Indexed by slot, which is also the box index.
void screen_playing_selectable(const ScreenPlayingState *pScreenState, bool *out);

// The headline block: a panel at the top left of the frame, a heading in the
// display face, and room for up to two lines under it.
//
// The panel is the point of it. The reveal camera is close enough that the
// left value board fills the first sixty pixels of the frame, and the case
// number and its prize were drawn straight over that column of amounts -- two
// sets of digits in the same place, neither of them readable. The rectangle is
// a fixed one rather than one measured from the words, because the 2D pass
// claims depth and therefore has to draw the panel *before* the text it sits
// behind: its size cannot depend on what has not been laid out yet.
//
// The geometry is here rather than in the .c because the two playing views
// draw their own titles and lines into the same rectangle.
#define HEADLINE_LEFT (SCREEN_SAFE_LEFT - 8)
#define HEADLINE_RIGHT 214
#define HEADLINE_TOP 32
#define HEADLINE_TITLE_BASE 58
#define HEADLINE_LINE_BASE 82
#define HEADLINE_LINE2_BASE 112

void screen_playing_headline(const char *title, int lines);

// Whether the banker beat is still on its first shot -- the phone ringing on
// the table, before the cut to his office. The camera, the set dressing and
// the caption all key off this one test, so the three cannot disagree about
// which half of the beat is playing.
bool screen_playing_banker_ringing(const ScreenPlayingState *pScreenState);

// Draws the full prize board over everything else. Nothing else on screen has
// room to list twenty-six amounts legibly, and the value boards on the set are
// four texels tall.
void view_playing_draw_board(ScreenPlayingState *pScreenState);

#endif
