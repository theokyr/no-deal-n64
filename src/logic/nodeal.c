#include "nodeal.h"

#include <math.h>
#include <string.h>

// The prize ladder. Every entry must be dealt, so the table size and the trash
// count together have to fill the board exactly.
static const int prizes[NUM_PRIZES] = {
    1, 5, 10, 50, 100, 200, 500, 750, 1000, 5000, 10000,
    25000, 50000, 75000, 100000, 200000, 300000, 400000,
    500000, 750000, 1000000, 1337};

_Static_assert(NUM_PRIZES + NUM_TRASH_BOXES == NUM_BOXES,
               "prize table and trash count must together fill NUM_BOXES");

static const char *const trashNames[NUM_TRASH_NAMES] = {
    "Spoon", "Toothbrush", "Rubber band", "Keychain", "Batteries", "Candles", "Stapler",
    "USB Stick", "Tissues", "Remote control", "Coins", "Chewing gum", "Tacks", "Rubber duck", "Highlighter",
    "Ruler", "Pencil", "Bottle cap", "Eraser", "Safety pin", "Screwdriver", "Mirror", "Binder clip",
    "Paper clip", "Carrot", "Apple", "Banana", "Orange", "Grapes", "Peach", "Strawberry", "Raspberry",
    "Blueberry", "Blackberry", "Cherry", "Melon", "Watermelon", "Lime", "Lemon", "Grapefruit", "Cantaloupe",
    "Honeydew", "Pear", "Pineapple", "Apricot", "Fig", "Plum", "Kiwi", "Papaya", "Mango"};

// How many boxes the player opens in each round.
static const int boxesPerRound[MAX_ROUND] = {6, 5, 4, 3, 2, 1, 1, 1, 1, 1};

_Static_assert(6 + 5 + 4 + 3 + 2 + 1 + 1 + 1 + 1 + 1 == NUM_BOXES - 1,
               "the round schedule must open every box except the player's");

// --- PRNG ------------------------------------------------------------------
// A local xorshift32 rather than rand(), so a seed reproduces a game exactly
// regardless of platform libc, and so the logic layer holds no global state.

static unsigned next_random(NoDealGame *g)
{
    unsigned x = g->rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g->rngState = x;
    return x;
}

static int random_below(NoDealGame *g, int bound)
{
    return (int)(next_random(g) % (unsigned)bound);
}

// --- Setup -----------------------------------------------------------------

static void assign_contents(NoDealGame *g)
{
    // Money boxes take the prize ladder in order; the shuffle below is what
    // randomises which box ends up holding what.
    for (int i = 0; i < NUM_PRIZES; ++i)
    {
        g->boxes[i].prizeValue = prizes[i];
        g->boxes[i].trashName = NULL;
    }

    // Trash boxes get distinct names, drawn from the whole table.
    bool nameUsed[NUM_TRASH_NAMES] = {false};
    for (int i = 0; i < NUM_TRASH_BOXES; ++i)
    {
        int nameIndex;
        do
        {
            nameIndex = random_below(g, NUM_TRASH_NAMES);
        } while (nameUsed[nameIndex]);
        nameUsed[nameIndex] = true;

        g->boxes[NUM_PRIZES + i].prizeValue = 0;
        g->boxes[NUM_PRIZES + i].trashName = trashNames[nameIndex];
    }
}

static void shuffle(NoDealGame *g)
{
    // Fisher-Yates over the whole board.
    for (int i = NUM_BOXES - 1; i > 0; --i)
    {
        int j = random_below(g, i + 1);
        NoDealBox tmp = g->boxes[i];
        g->boxes[i] = g->boxes[j];
        g->boxes[j] = tmp;
    }
}

void nodeal_init(NoDealGame *g, unsigned seed)
{
    if (!g) return;

    memset(g, 0, sizeof(*g));
    g->rngState = seed ? seed : 0x9E3779B9u; // xorshift32 cannot escape zero

    assign_contents(g);
    shuffle(g);

    // Numbers are assigned after the shuffle, so box N holds a random prize.
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        g->boxes[i].number = i + 1;
        g->boxes[i].isOpen = false;
    }

    g->playerBoxIndex = -1;
    g->round = MIN_ROUND;
    g->boxesToOpenThisRound = nodeal_boxes_for_round(MIN_ROUND);
    g->openedThisRound = 0;
    g->totalOpened = 0;
    g->bankerOffer = 0;
    g->acceptedOffer = 0;
    g->phase = NoDealPhase_SelectingPlayerBox;
    g->outcome = NoDealOutcome_Pending;
}

void nodeal_prize_ladder(int *out)
{
    if (!out) return;

    for (int i = 0; i < NUM_PRIZES; ++i) out[i] = prizes[i];

    // Insertion sort: twenty-two values, called once when a screen is created.
    for (int i = 1; i < NUM_PRIZES; ++i)
    {
        int value = out[i];
        int j = i - 1;
        while (j >= 0 && out[j] > value)
        {
            out[j + 1] = out[j];
            --j;
        }
        out[j + 1] = value;
    }
}

// --- Queries ---------------------------------------------------------------

int nodeal_boxes_for_round(int round)
{
    if (round < MIN_ROUND || round > MAX_ROUND) return 0;
    return boxesPerRound[round - MIN_ROUND];
}

bool nodeal_box_in_play(const NoDealGame *g, int index)
{
    if (!g || index < 0 || index >= NUM_BOXES) return false;
    return index != g->playerBoxIndex && !g->boxes[index].isOpen;
}

int nodeal_boxes_in_play(const NoDealGame *g)
{
    if (!g) return 0;
    int count = 0;
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        if (nodeal_box_in_play(g, i)) count++;
    }
    return count;
}

int nodeal_unopened_remaining(const NoDealGame *g)
{
    if (!g) return 0;
    int count = nodeal_boxes_in_play(g);
    if (g->playerBoxIndex >= 0) count++; // the player's box is never opened early
    return count;
}

const NoDealBox *nodeal_player_box(const NoDealGame *g)
{
    if (!g || g->playerBoxIndex < 0) return NULL;
    return &g->boxes[g->playerBoxIndex];
}

int nodeal_boxes_left_this_round(const NoDealGame *g)
{
    if (!g) return 0;
    int left = g->boxesToOpenThisRound - g->openedThisRound;
    return left > 0 ? left : 0;
}

int nodeal_in_play_index(const NoDealGame *g, int nth)
{
    if (!g || nth < 0) return -1;
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        if (i == g->playerBoxIndex) continue;
        if (nth-- == 0) return i;
    }
    return -1;
}

// --- Banker ----------------------------------------------------------------

long long nodeal_calculate_offer(const NoDealGame *g)
{
    if (!g) return 0;

    // Expected value of everything still sealed, the player's box included.
    // Trash boxes are worth 0 and are deliberately excluded from the average
    // rather than dragging it to zero.
    long long sum = 0;
    int count = 0;
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        bool sealed = !g->boxes[i].isOpen;
        if (sealed && g->boxes[i].prizeValue > 0)
        {
            sum += g->boxes[i].prizeValue;
            count++;
        }
    }

    if (count == 0) return 1; // only trash left; offer a token amount

    double expectedValue = (double)sum / count;

    // Offers start well below the average and climb toward it as the game goes
    // on, which is what makes the late rounds tense.
    double roundFactor = pow((double)g->round / MAX_ROUND, 2.0);
    double riskFactor = 0.75;
    double offer = expectedValue * roundFactor * riskFactor;

    return (long long)fmax(1.0, offer);
}

// --- Actions ---------------------------------------------------------------

bool nodeal_choose_player_box(NoDealGame *g, int index)
{
    if (!g || g->phase != NoDealPhase_SelectingPlayerBox) return false;
    if (index < 0 || index >= NUM_BOXES) return false;

    g->playerBoxIndex = index;
    g->phase = NoDealPhase_OpeningBoxes;
    g->round = MIN_ROUND;
    g->boxesToOpenThisRound = nodeal_boxes_for_round(g->round);
    g->openedThisRound = 0;
    return true;
}

bool nodeal_open_box(NoDealGame *g, int index)
{
    if (!g || g->phase != NoDealPhase_OpeningBoxes) return false;
    if (!nodeal_box_in_play(g, index)) return false;

    g->boxes[index].isOpen = true;
    g->openedThisRound++;
    g->totalOpened++;

    if (g->openedThisRound < g->boxesToOpenThisRound) return true;

    // Round complete. If the player's box is the only sealed one left the game
    // is over; otherwise the banker calls.
    if (nodeal_boxes_in_play(g) == 0)
    {
        g->phase = NoDealPhase_Finished;
        g->outcome = NoDealOutcome_KeptBox;
    }
    else
    {
        g->phase = NoDealPhase_BankerOffer;
        g->bankerOffer = nodeal_calculate_offer(g);
    }
    return true;
}

bool nodeal_accept_deal(NoDealGame *g)
{
    if (!g || g->phase != NoDealPhase_BankerOffer) return false;

    g->acceptedOffer = g->bankerOffer;
    g->phase = NoDealPhase_Finished;
    g->outcome = NoDealOutcome_DealAccepted;
    return true;
}

bool nodeal_reject_deal(NoDealGame *g)
{
    if (!g || g->phase != NoDealPhase_BankerOffer) return false;

    if (g->round >= MAX_ROUND)
    {
        g->phase = NoDealPhase_Finished;
        g->outcome = NoDealOutcome_KeptBox;
        return true;
    }

    g->round++;
    g->boxesToOpenThisRound = nodeal_boxes_for_round(g->round);
    g->openedThisRound = 0;
    g->bankerOffer = 0;
    g->phase = NoDealPhase_OpeningBoxes;
    return true;
}
