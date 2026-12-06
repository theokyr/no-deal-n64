// No Deal -- game rules.
//
// This header is the game's logic layer and is deliberately free of libdragon,
// rdpq, and any other platform dependency: it is portable C that builds and
// runs on the host, which is what `make test` does. Keep it that way.
//
// Two things that used to live in the box data are NOT here, on purpose:
//   * screen positions, which are layout and belong to the view;
//   * formatted prize strings, which are display text (and carry rdpq's "$$"
//     escaping), so they belong to the presentation layer.
// Because of that, nothing in this layer allocates: a NoDealGame is a plain
// value you can memcpy, and there are no strings to own or free.
#ifndef NODEAL_H
#define NODEAL_H

#include <stdbool.h>

#define NUM_BOXES 26
#define NUM_PRIZES 22
#define NUM_TRASH_BOXES 4
#define NUM_TRASH_NAMES 50

#define MIN_ROUND 1
#define MAX_ROUND 10

// A box holds either money (prizeValue > 0, trashName NULL) or a joke item
// (prizeValue == 0, trashName set to a static string owned by the rules table).
typedef struct
{
    int number;            // 1..NUM_BOXES, what the player sees
    int prizeValue;        // 0 for a trash box
    const char *trashName; // NULL for a money box
    bool isOpen;
} NoDealBox;

typedef enum
{
    NoDealPhase_SelectingPlayerBox, // player is choosing the box they keep
    NoDealPhase_OpeningBoxes,       // player opens boxes for this round
    NoDealPhase_BankerOffer,        // an offer is on the table
    NoDealPhase_Finished            // game over, see outcome
} NoDealPhase;

typedef enum
{
    NoDealOutcome_Pending,      // still playing
    NoDealOutcome_DealAccepted, // took the money, see acceptedOffer
    NoDealOutcome_KeptBox       // went to the end with their own box
} NoDealOutcome;

typedef struct
{
    NoDealBox boxes[NUM_BOXES];

    // The player's box is never removed from the array; it is simply excluded
    // from play by index. This is why there is no second, smaller array and no
    // reallocation anywhere in the game.
    int playerBoxIndex; // -1 until chosen

    int round;               // 1..MAX_ROUND
    int boxesToOpenThisRound;
    int openedThisRound;
    int totalOpened;

    long long bankerOffer;   // current offer, valid in NoDealPhase_BankerOffer
    long long acceptedOffer; // offer taken, valid when outcome is DealAccepted

    NoDealPhase phase;
    NoDealOutcome outcome;

    unsigned rngState; // xorshift32; seeded by nodeal_init
} NoDealGame;

// --- Lifecycle -------------------------------------------------------------

// Deal a fresh game. `seed` fully determines the layout, so passing the same
// seed twice gives byte-identical games -- that is what makes this testable.
// A seed of 0 is remapped, since xorshift32 cannot escape zero.
void nodeal_init(NoDealGame *g, unsigned seed);

// --- Queries ---------------------------------------------------------------

bool nodeal_box_in_play(const NoDealGame *g, int index);
int nodeal_boxes_in_play(const NoDealGame *g);      // unopened, excluding player's
int nodeal_unopened_remaining(const NoDealGame *g); // same, including player's
const NoDealBox *nodeal_player_box(const NoDealGame *g); // NULL until chosen
int nodeal_boxes_left_this_round(const NoDealGame *g);
int nodeal_boxes_for_round(int round);

// Maps the Nth in-play box (0-based, skipping the player's) to a box index, or
// -1. Views use this to lay out the in-play grid without knowing the rules.
int nodeal_in_play_index(const NoDealGame *g, int nth);

// --- Actions ---------------------------------------------------------------
// Each returns true if the action was legal and applied. Illegal actions are
// ignored rather than asserted, so a view may call them optimistically.

bool nodeal_choose_player_box(NoDealGame *g, int index);
bool nodeal_open_box(NoDealGame *g, int index);
bool nodeal_accept_deal(NoDealGame *g);
bool nodeal_reject_deal(NoDealGame *g);

// The money values on the board, ascending. `out` must hold NUM_PRIZES ints.
//
// A board that lists what is left has to list it in order, and the table the
// game deals from is not in order -- the joke prize sits at the end of it. This
// is a query about the rules rather than a display decision, so it lives here;
// how the values are then abbreviated or coloured does not.
void nodeal_prize_ladder(int *out);

// The banker's valuation of what is still in play. Exposed for tests and for
// showing a projected offer; nodeal_* calls it automatically when an offer is
// due.
long long nodeal_calculate_offer(const NoDealGame *g);

#endif // NODEAL_H
