// Host-side tests for the game rules. Built and run by `make test`; needs only
// a host C compiler, because src/logic/ has no platform dependencies.
#include "../src/logic/nodeal.h"
#include "../src/ui/money.h"
#include "../src/ui/grid.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        checks++;                                                         \
        if (!(cond)) {                                                    \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define CHECK_STR(actual, expected)                                            \
    do {                                                                       \
        checks++;                                                              \
        if (strcmp((actual), (expected)) != 0) {                               \
            printf("  FAIL %s:%d: got \"%s\", want \"%s\"\n",                   \
                   __FILE__, __LINE__, (actual), (expected));                  \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static void test_deal_fills_the_board(void)
{
    NoDealGame g;
    nodeal_init(&g, 12345);

    int money = 0, trash = 0;
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        if (g.boxes[i].prizeValue > 0) money++;
        else { trash++; CHECK(g.boxes[i].trashName != NULL); }
        CHECK(g.boxes[i].number == i + 1);
        CHECK(!g.boxes[i].isOpen);
    }
    CHECK(money == NUM_PRIZES);
    CHECK(trash == NUM_TRASH_BOXES);
    CHECK(g.phase == NoDealPhase_SelectingPlayerBox);
    CHECK(g.playerBoxIndex == -1);
}

static void test_every_prize_is_dealt(void)
{
    // The regression that motivated this: 1337 sat past the end of the dealt
    // range and never appeared in a game.
    NoDealGame g;
    nodeal_init(&g, 999);

    bool found1337 = false, foundMillion = false, foundOne = false;
    long long total = 0;
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        if (g.boxes[i].prizeValue == 1337) found1337 = true;
        if (g.boxes[i].prizeValue == 1000000) foundMillion = true;
        if (g.boxes[i].prizeValue == 1) foundOne = true;
        total += g.boxes[i].prizeValue;
    }
    CHECK(found1337);
    CHECK(foundMillion);
    CHECK(foundOne);
    CHECK(total == 1 + 5 + 10 + 50 + 100 + 200 + 500 + 750 + 1000 + 5000 + 10000 +
                       25000 + 50000 + 75000 + 100000 + 200000 + 300000 + 400000 +
                       500000 + 750000 + 1000000 + 1337);
}

static void test_trash_names_are_distinct(void)
{
    for (unsigned seed = 1; seed <= 200; ++seed)
    {
        NoDealGame g;
        nodeal_init(&g, seed);
        for (int i = 0; i < NUM_BOXES; ++i)
        {
            if (!g.boxes[i].trashName) continue;
            for (int j = i + 1; j < NUM_BOXES; ++j)
            {
                if (!g.boxes[j].trashName) continue;
                CHECK(strcmp(g.boxes[i].trashName, g.boxes[j].trashName) != 0);
            }
        }
    }
}

static void test_seeding_is_deterministic_and_varies(void)
{
    NoDealGame a, b, c;
    nodeal_init(&a, 4242);
    nodeal_init(&b, 4242);
    nodeal_init(&c, 4243);

    CHECK(memcmp(&a, &b, sizeof(a)) == 0); // same seed, identical board

    // Different seeds must actually shuffle differently. (The pre-v2 bug was an
    // unseeded rand(), which made every playthrough identical.)
    bool differs = false;
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        if (a.boxes[i].prizeValue != c.boxes[i].prizeValue) differs = true;
    }
    CHECK(differs);

    // A zero seed must still produce a valid, shuffled board.
    NoDealGame z;
    nodeal_init(&z, 0);
    CHECK(z.rngState != 0);
}

static void test_round_schedule_opens_every_box(void)
{
    int total = 0;
    for (int r = MIN_ROUND; r <= MAX_ROUND; ++r) total += nodeal_boxes_for_round(r);
    CHECK(total == NUM_BOXES - 1); // all but the player's
    CHECK(nodeal_boxes_for_round(0) == 0);
    CHECK(nodeal_boxes_for_round(MAX_ROUND + 1) == 0);
}

static void test_player_box_is_excluded_from_play(void)
{
    NoDealGame g;
    nodeal_init(&g, 7);
    CHECK(nodeal_player_box(&g) == NULL);

    CHECK(nodeal_choose_player_box(&g, 5));
    CHECK(g.phase == NoDealPhase_OpeningBoxes);
    CHECK(nodeal_player_box(&g) == &g.boxes[5]);
    CHECK(!nodeal_box_in_play(&g, 5));
    CHECK(nodeal_boxes_in_play(&g) == NUM_BOXES - 1);

    // The player's box can never be opened, however hard a view asks.
    CHECK(!nodeal_open_box(&g, 5));
    CHECK(!g.boxes[5].isOpen);

    // Choosing again, out of phase, is refused.
    CHECK(!nodeal_choose_player_box(&g, 9));
    CHECK(g.playerBoxIndex == 5);

    // in_play_index skips the player's box.
    CHECK(nodeal_in_play_index(&g, 0) == 0);
    CHECK(nodeal_in_play_index(&g, 5) == 6);
    CHECK(nodeal_in_play_index(&g, NUM_BOXES - 2) == NUM_BOXES - 1);
    CHECK(nodeal_in_play_index(&g, NUM_BOXES - 1) == -1);
}

static void test_illegal_actions_are_refused(void)
{
    NoDealGame g;
    nodeal_init(&g, 11);

    CHECK(!nodeal_open_box(&g, 0));     // wrong phase
    CHECK(!nodeal_accept_deal(&g));     // no offer on the table
    CHECK(!nodeal_reject_deal(&g));
    CHECK(!nodeal_choose_player_box(&g, -1));
    CHECK(!nodeal_choose_player_box(&g, NUM_BOXES));

    CHECK(nodeal_choose_player_box(&g, 0));
    CHECK(!nodeal_open_box(&g, NUM_BOXES)); // out of range
    CHECK(nodeal_open_box(&g, 1));
    CHECK(!nodeal_open_box(&g, 1));         // already open
}

static void test_round_completion_triggers_offer(void)
{
    NoDealGame g;
    nodeal_init(&g, 31337);
    nodeal_choose_player_box(&g, 0);

    CHECK(g.boxesToOpenThisRound == 6);
    for (int i = 1; i <= 6; ++i)
    {
        CHECK(nodeal_boxes_left_this_round(&g) == 6 - (i - 1));
        CHECK(nodeal_open_box(&g, i));
    }
    CHECK(g.phase == NoDealPhase_BankerOffer);
    CHECK(g.bankerOffer > 0);
    CHECK(g.totalOpened == 6);

    // Rejecting advances the round and resets the per-round counter.
    CHECK(nodeal_reject_deal(&g));
    CHECK(g.phase == NoDealPhase_OpeningBoxes);
    CHECK(g.round == 2);
    CHECK(g.openedThisRound == 0);
    CHECK(g.boxesToOpenThisRound == 5);
}

static void test_accepting_a_deal_ends_the_game(void)
{
    NoDealGame g;
    nodeal_init(&g, 555);
    nodeal_choose_player_box(&g, 0);
    for (int i = 1; i <= 6; ++i) nodeal_open_box(&g, i);

    long long offer = g.bankerOffer;
    CHECK(nodeal_accept_deal(&g));
    CHECK(g.phase == NoDealPhase_Finished);
    CHECK(g.outcome == NoDealOutcome_DealAccepted);
    CHECK(g.acceptedOffer == offer);

    CHECK(!nodeal_open_box(&g, 7)); // nothing works after the end
    CHECK(!nodeal_accept_deal(&g));
}

static void test_full_game_to_the_last_box(void)
{
    // Play every round out, always rejecting, and confirm the game ends with
    // the player holding their own box and exactly one box unopened.
    NoDealGame g;
    nodeal_init(&g, 24680);
    nodeal_choose_player_box(&g, 13);

    int guard = 0;
    while (g.phase != NoDealPhase_Finished && guard++ < 1000)
    {
        if (g.phase == NoDealPhase_BankerOffer)
        {
            CHECK(nodeal_reject_deal(&g));
            continue;
        }
        // Open the first in-play box we can find.
        int target = -1;
        for (int i = 0; i < NUM_BOXES; ++i)
        {
            if (nodeal_box_in_play(&g, i)) { target = i; break; }
        }
        CHECK(target >= 0);
        CHECK(nodeal_open_box(&g, target));
    }

    CHECK(g.phase == NoDealPhase_Finished);
    CHECK(g.outcome == NoDealOutcome_KeptBox);
    CHECK(g.totalOpened == NUM_BOXES - 1);
    CHECK(nodeal_boxes_in_play(&g) == 0);
    CHECK(nodeal_unopened_remaining(&g) == 1); // only the player's
    CHECK(!g.boxes[13].isOpen);
    CHECK(guard < 1000); // no infinite loop
}

static void test_offer_grows_over_the_game(void)
{
    // Same board, same sealed values, later round => bigger offer, because the
    // banker's round factor climbs. This pins the intended feel of the formula.
    NoDealGame early;
    nodeal_init(&early, 8080);
    nodeal_choose_player_box(&early, 0);
    for (int i = 1; i <= 6; ++i) nodeal_open_box(&early, i);
    long long earlyOffer = early.bankerOffer;

    NoDealGame late = early;
    late.round = MAX_ROUND;
    long long lateOffer = nodeal_calculate_offer(&late);

    CHECK(lateOffer > earlyOffer);
    CHECK(earlyOffer >= 1);

    // With only trash sealed the banker still offers something payable.
    NoDealGame trashOnly;
    nodeal_init(&trashOnly, 1);
    for (int i = 0; i < NUM_BOXES; ++i)
    {
        if (trashOnly.boxes[i].prizeValue > 0) trashOnly.boxes[i].isOpen = true;
    }
    CHECK(nodeal_calculate_offer(&trashOnly) == 1);
}

static void test_money_formatting(void)
{
    char buf[32];
    money_format(buf, sizeof(buf), 1);           CHECK_STR(buf, "$$1");
    money_format(buf, sizeof(buf), 999);         CHECK_STR(buf, "$$999");
    money_format(buf, sizeof(buf), 1000);        CHECK_STR(buf, "$$1,000");
    money_format(buf, sizeof(buf), 1337);        CHECK_STR(buf, "$$1,337");
    money_format(buf, sizeof(buf), 999999);      CHECK_STR(buf, "$$999,999");
    money_format(buf, sizeof(buf), 1000000);     CHECK_STR(buf, "$$1,000,000");
    money_format(buf, sizeof(buf), 0);           CHECK_STR(buf, "$$0");
    // The longest output must fit the buffers the HUD uses.
    money_format(buf, sizeof(buf), 1000000);     CHECK(strlen(buf) == 11);
}

static void test_grid_layout_and_cursor(void)
{
    GridLayout selection = {4, 7, 24, 16, 5};
    int x = -1, y = -1;

    CHECK(grid_cell_position(&selection, 0, &x, &y));
    int firstX = x, firstY = y;
    CHECK(grid_cell_position(&selection, 1, &x, &y));
    CHECK(x == firstX + 24 + 5); // one cell to the right
    CHECK(y == firstY);
    CHECK(grid_cell_position(&selection, 7, &x, &y));
    CHECK(x == firstX);
    CHECK(y == firstY + 16 + 5); // next row

    // Out of grid.
    CHECK(!grid_cell_position(&selection, 28, &x, &y));
    CHECK(!grid_cell_position(&selection, -1, &x, &y));

    // The 4x7 grid has 28 cells but only 26 boxes. A move onto one of the two
    // spare cells carries on in the same direction rather than stopping: the
    // cursor keeps moving, and the ragged end of the last row is not a wall.
    CHECK(grid_move_cursor(&selection, 21, NUM_BOXES, GridMove_Right) == 22);
    CHECK(grid_move_cursor(&selection, 25, NUM_BOXES, GridMove_Right) == 21); // over 26, 27, wraps
    CHECK(grid_move_cursor(&selection, 19, NUM_BOXES, GridMove_Down) == 5);   // over 26, wraps

    // Wrapping.
    CHECK(grid_move_cursor(&selection, 0, NUM_BOXES, GridMove_Left) == 6);
    CHECK(grid_move_cursor(&selection, 0, NUM_BOXES, GridMove_Up) == 21);
    CHECK(grid_move_cursor(&selection, 6, NUM_BOXES, GridMove_Right) == 0);

    GridLayout playing = {5, 5, 24, 16, 20};
    CHECK(grid_move_cursor(&playing, 24, 25, GridMove_Right) == 20);
    CHECK(grid_move_cursor(&playing, 24, 25, GridMove_Down) == 4);
}

static void test_money_short_and_ladder(void)
{
    char buffer[16];

    money_format_short(buffer, sizeof(buffer), 1);
    CHECK(strcmp(buffer, "$1") == 0);
    money_format_short(buffer, sizeof(buffer), 750);
    CHECK(strcmp(buffer, "$750") == 0);
    money_format_short(buffer, sizeof(buffer), 25000);
    CHECK(strcmp(buffer, "$25K") == 0);
    money_format_short(buffer, sizeof(buffer), 1000000);
    CHECK(strcmp(buffer, "$1M") == 0);

    // Not a round number, so it is not abbreviated into a wrong one.
    money_format_short(buffer, sizeof(buffer), 1337);
    CHECK(strcmp(buffer, "$1337") == 0);

    // Nothing this prints is wider than five characters, which is what the
    // value board's texture cell holds.
    int ladder[NUM_PRIZES];
    nodeal_prize_ladder(ladder);
    for (int i = 0; i < NUM_PRIZES; ++i)
    {
        money_format_short(buffer, sizeof(buffer), ladder[i]);
        CHECK(strlen(buffer) <= 5);
    }

    // Ascending, and the same multiset the game deals from.
    for (int i = 1; i < NUM_PRIZES; ++i) CHECK(ladder[i - 1] < ladder[i]);

    NoDealGame game;
    nodeal_init(&game, 99);
    for (int i = 0; i < NUM_PRIZES; ++i)
    {
        bool found = false;
        for (int box = 0; box < NUM_BOXES; ++box)
        {
            if (game.boxes[box].prizeValue == ladder[i]) found = true;
        }
        CHECK(found);
    }
}

static void test_grid_cursor_skips_gaps(void)
{
    // The 3D board keeps a case in the same slot for the whole game, so an
    // opened one leaves a permanent hole. By the last round most of the board
    // is holes, and a cursor that stops at the first one is unusable.
    GridLayout grid = {4, 7, 24, 16, 5};
    bool open[NUM_BOXES];
    for (int i = 0; i < NUM_BOXES; ++i) open[i] = true;

    // A run of holes is stepped over in one press.
    open[3] = open[4] = open[5] = false;
    CHECK(grid_move_cursor_masked(&grid, 2, NUM_BOXES, GridMove_Right, open) == 6);
    CHECK(grid_move_cursor_masked(&grid, 6, NUM_BOXES, GridMove_Left, open) == 2);

    // Vertically too.
    for (int i = 0; i < NUM_BOXES; ++i) open[i] = true;
    open[12] = false;
    CHECK(grid_move_cursor_masked(&grid, 5, NUM_BOXES, GridMove_Down, open) == 19);

    // The ragged last row is the same kind of gap: the fourth row has five
    // cells, so down from 19 passes over the cell that would be 26 and wraps
    // to the top of the column.
    for (int i = 0; i < NUM_BOXES; ++i) open[i] = true;
    CHECK(grid_move_cursor_masked(&grid, 19, NUM_BOXES, GridMove_Down, open) == 5);

    // One case left: every direction finds it, and it is never the cursor's
    // own cell that is returned by accident.
    for (int i = 0; i < NUM_BOXES; ++i) open[i] = false;
    open[17] = true;
    CHECK(grid_move_cursor_masked(&grid, 17, NUM_BOXES, GridMove_Right, open) == 17);
    CHECK(grid_move_cursor_masked(&grid, 17, NUM_BOXES, GridMove_Up, open) == 17);

    // Nothing selectable at all terminates rather than walking the wrap for
    // ever, and leaves the cursor where it was.
    for (int i = 0; i < NUM_BOXES; ++i) open[i] = false;
    CHECK(grid_move_cursor_masked(&grid, 9, NUM_BOXES, GridMove_Down, open) == 9);
    CHECK(grid_move_cursor_masked(&grid, 9, NUM_BOXES, GridMove_Left, open) == 9);

    // A NULL mask is exactly grid_move_cursor.
    CHECK(grid_move_cursor_masked(&grid, 0, NUM_BOXES, GridMove_Left, NULL) ==
          grid_move_cursor(&grid, 0, NUM_BOXES, GridMove_Left));
}

int main(void)
{
    struct { const char *name; void (*fn)(void); } tests[] = {
        {"deal fills the board", test_deal_fills_the_board},
        {"every prize is dealt", test_every_prize_is_dealt},
        {"trash names are distinct", test_trash_names_are_distinct},
        {"seeding is deterministic and varies", test_seeding_is_deterministic_and_varies},
        {"round schedule opens every box", test_round_schedule_opens_every_box},
        {"player box is excluded from play", test_player_box_is_excluded_from_play},
        {"illegal actions are refused", test_illegal_actions_are_refused},
        {"round completion triggers offer", test_round_completion_triggers_offer},
        {"accepting a deal ends the game", test_accepting_a_deal_ends_the_game},
        {"full game to the last box", test_full_game_to_the_last_box},
        {"offer grows over the game", test_offer_grows_over_the_game},
        {"money formatting", test_money_formatting},
        {"grid layout and cursor", test_grid_layout_and_cursor},
        {"grid cursor skips gaps", test_grid_cursor_skips_gaps},
        {"short money and the ladder", test_money_short_and_ladder},
    };

    for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i)
    {
        int before = failures;
        tests[i].fn();
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", tests[i].name);
    }

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
