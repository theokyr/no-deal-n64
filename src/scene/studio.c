#include "studio.h"

#include <math.h>
#include <string.h>

#include "../perf.h"

// Positions in this file are written in metres, the same units the .blend
// files are authored in, and converted once on the way into a matrix. Writing
// them in scene units instead would mean every coordinate in the set being a
// multiple of 64 that has to be divided back out to be understood.
#define M(value) ((value) * SCENE_UNITS_PER_BLENDER_UNIT)

#define DEGREES(value) ((value) * (float)M_PI / 180.0f)

// Blender is Z-up and the exporter converts to Y-up, so a Blender +Y (further
// into the set) becomes a scene -Z. Everything below is already in scene axes:
// +X right, +Y up, +Z towards the viewer. The back wall is at z = -5.
#define STUDIO_BACK_Z (-5.0f)

// The table top, so the props standing on it do not have to repeat the number.
#define TABLE_TOP_Y 0.795f

// Which cameras a placement appears in. Everything on the set is in shot from
// somewhere, and almost nothing is in shot from everywhere -- the banker
// cutaway looks at a corner that contains no cases, no table and no host, so
// paying for them there is pure waste. This mask is the main lever on the
// triangle budget of docs/v2-presentation.md section 3.
#define V(view) (1u << (StudioView_##view))
#define V_ALL ((1u << StudioView_Count) - 1u)

// The set itself, minus the banker's corner: the four cameras that look at the
// studio floor.
#define V_STUDIO_FLOOR (V(Menu) | V(WideGrid) | V(CaseReveal) | V(OfferTable) | V(PlayerCase))

typedef struct
{
    StudioModelId model;
    float position[3];        // metres, scene axes
    float rotationDegrees[3]; // XYZ Euler
    float scale;
    uint32_t views;
} StudioPlacement;

// One row per copy of a model that appears on the set. A model with no row
// here is loaded but never drawn, which is how a work-in-progress asset stays
// out of the frame without being deleted.
static const StudioPlacement placements[] = {
    {StudioModel_Studio, {0.0f, 0.0f, 0.0f}, {0, 0, 0}, 1.0f, V_ALL},

    // Value boards flank the case grid, angled in towards the camera.
    {StudioModel_ValueBoard, {-3.7f, 0.4f, -3.1f}, {0, 22, 0}, 1.0f, V_STUDIO_FLOOR},
    {StudioModel_ValueBoard, {3.7f, 0.4f, -3.1f}, {0, -22, 0}, 1.0f, V_STUDIO_FLOOR},

    // The offer table, stage right and pushed back, with everything that
    // lives on it. Its position is chosen against the 2D menu, which occupies
    // the left third of the screen: the set is dressed so that what is worth
    // looking at lands in the part of the frame the text leaves alone.
    {StudioModel_Table, {2.9f, 0.0f, -0.9f}, {0, -22, 0}, 1.0f, V_STUDIO_FLOOR},
    // A quarter of a unit nearer the camera than the buttons, and a quarter
    // larger than it was authored. The banker beat opens on this prop for
    // three quarters of a second, and at its true size from the offer camera
    // it is a dark object the width of a thumbnail behind the host -- a shot
    // captioned "that will be the banker" with no visible telephone in it. An
    // oversized prop is what a television set does about exactly this.
    {StudioModel_Phone, {2.66f, TABLE_TOP_Y, -0.52f}, {0, -22, 0}, 1.25f, V_STUDIO_FLOOR},
    {StudioModel_Button, {3.12f, TABLE_TOP_Y, -0.54f}, {0, -22, 0}, 1.0f, V_STUDIO_FLOOR},
    {StudioModel_Button, {3.42f, TABLE_TOP_Y, -0.66f}, {0, -22, 0}, 1.0f, V_STUDIO_FLOOR},

    // Menu dressing. The open case and the loose prizes make the set look
    // lived-in behind the title, and are in nobody's way there; during a game
    // the table has the player's own case on it instead and these would be
    // clutter around the one prop that matters.
    {StudioModel_CaseOpen, {2.30f, TABLE_TOP_Y, -1.12f}, {0, -14, 0}, 1.0f, V(Menu)},
    {StudioModel_CashSmall, {2.92f, TABLE_TOP_Y, -1.04f}, {0, -30, 0}, 1.0f, V(Menu)},
    {StudioModel_CashMedium, {3.35f, TABLE_TOP_Y, -0.98f}, {0, -18, 0}, 1.0f, V(Menu)},
    {StudioModel_TrashSpoon, {2.18f, TABLE_TOP_Y, -0.40f}, {0, 0, 0}, 1.0f, V(Menu)},
    {StudioModel_TrashPencil, {2.38f, TABLE_TOP_Y, -0.34f}, {0, 0, 0}, 1.0f, V(Menu)},
    {StudioModel_TrashDuck, {2.82f, TABLE_TOP_Y, -0.30f}, {0, 0, 0}, 1.0f, V(Menu)},
    {StudioModel_TrashApple, {3.12f, TABLE_TOP_Y, -0.26f}, {0, 0, 0}, 1.0f, V(Menu)},
    {StudioModel_TrashBanana, {3.42f, TABLE_TOP_Y, -0.30f}, {0, 0, 0}, 1.0f, V(Menu)},

    // The host stands in two different places, because the menu and the game
    // want opposite things from him. On the menu he is the subject, so he is
    // centre frame and close. In play he would be standing in front of the
    // board the player is trying to read, so he moves stage right to the table
    // he actually works at -- which is also where he needs to be for the offer
    // camera to see him and the buttons in the same shot.
    {StudioModel_Host, {1.15f, 0.0f, 1.35f}, {0, -34, 0}, 1.0f, V(Menu)},
    {StudioModel_Host, {1.95f, 0.0f, 0.70f}, {0, -26, 0}, 1.0f,
     V(WideGrid) | V(CaseReveal) | V(OfferTable) | V(PlayerCase)},

    // Two show models beside the grid. One mesh, one texture, two matrices.
    //
    // Only one of them is on the menu, and the large cash stack has gone from it
    // entirely. The menu was the most expensive shot in the game -- it is the
    // one place that drew the whole inventory at once, which was a test of the
    // asset pipeline rather than a composition -- and it was the shot with the
    // least room for the music to fit into. On the menu the host is the subject
    // and stands centre-left, so the model that stayed is the one on the far
    // side of him; during a game they flank the grid and both are needed for
    // the symmetry to read.
    //
    // These two are the *far* mesh: the same character at a hundred and twenty
    // triangles instead of two hundred and ninety-nine. They stand at the value
    // boards, about fifty pixels tall, and a console session priced the three
    // characters at 10.6 ms of a 22.9 ms frame -- of which four milliseconds is
    // not the RDP, which means it is vertices. The one place a show model is
    // ever large in frame is the reveal, and that shot draws the full mesh
    // (studio_place_reveal), so the detail is spent where it can be seen.
    {StudioModel_ShowModelFar, {-4.0f, 0.0f, -2.1f}, {0, 28, 0}, 1.0f,
     V(WideGrid)},
    {StudioModel_ShowModelFar, {4.0f, 0.0f, -2.1f}, {0, -28, 0}, 1.0f,
     V(Menu) | V(WideGrid)},

    // The banker's window, cut into the left wall: the office backdrop sits
    // just inside the wall and the silhouette just in front of it, so the
    // cutaway is a camera move rather than a scene change.
    //
    // "Just inside" was a tenth of a Blender unit, which is six scene units,
    // and on real hardware the backdrop fought the audience painted on the wall
    // behind it. Under emulation it does not -- the depth precision of an
    // emulated RDP is kinder than the real one's, whose sixteen bits are not
    // spread evenly across the range -- so this is a hardware-only defect and
    // it is the second of its kind here, after the case number plate. The rule
    // AGENTS.md draws from that one holds: clearance is measured in scene units,
    // and it wants to be tens of them, not a fraction of a Blender unit that
    // looks right in the viewport.
    //
    // A quarter of a unit further into the room is two or three pixels at this
    // distance and changes no framing.
    {StudioModel_BankerOffice, {-5.65f, 0.35f, -1.6f}, {0, 90, 0}, 0.62f,
     V(Menu) | V(WideGrid) | V(Banker)},
    {StudioModel_Banker, {-5.30f, 0.55f, -1.6f}, {0, 90, 0}, 0.72f,
     V(Menu) | V(WideGrid) | V(Banker)},
};

#define PLACEMENT_COUNT ((int)(sizeof(placements) / sizeof(placements[0])))

// Where the two value boards stand, and how the ladder is laid out on them.
// These have to follow the two StudioModel_ValueBoard rows above: the entries
// are placed in the boards' own frame and rotated with them.
#define VALUE_BOARD_X 3.7f
#define VALUE_BOARD_Y 0.4f
#define VALUE_BOARD_Z (-3.1f)
#define VALUE_BOARD_YAW 22.0f

// The panel is 3.2 tall; thirteen entries share it with a margin top and
// bottom. The small offset towards the camera is what keeps an entry from
// z-fighting with the panel it is printed on.
#define VALUE_SLOT_FIRST 0.24f
#define VALUE_SLOT_PITCH 0.235f
#define VALUE_SLOT_LIFT 0.02f

// Live entries are lit, spent ones are nearly out. The two halves of the
// ladder are different colours for the same reason the show does it: the shape
// of what is left is readable from across a room even when the digits are not.
static const color_t valueColorLow = {0x5C, 0xC8, 0xF0, 0xFF};
static const color_t valueColorHigh = {0xFF, 0x6A, 0x4A, 0xFF};
static const color_t valueColorTaken = {0x2A, 0x2E, 0x40, 0xFF};

// The cases are in shot from every camera that looks at the studio floor: even
// the reveal and the offer have the grid somewhere behind them.
#define V_CASES V_STUDIO_FLOOR

// Where the 26 cases go: four rows of 7, 7, 7 and 5, centred and rising.
#define CASE_COLUMNS 7
#define CASE_SPACING_X 0.60f
#define CASE_SPACING_Y 0.46f
#define CASE_BASE_Y 0.62f
#define CASE_Z (-3.0f)

static const int caseRowLengths[] = {7, 7, 7, 5};

// Case N is where a player looking for case N expects it: numbering runs left
// to right along the top row and down, exactly as the cursor's own 4x7 grid in
// src/ui/grid.c indexes it.
//
// Two things here have to agree with that grid or the D-pad goes somewhere
// other than where it points. The rows count *down* from the top, because grid
// row 0 is the top row and a row index is a y offset upwards. And every row is
// laid out on the same column pitch rather than being centred, so the short
// last row sits under the columns it shares indices with -- centring it looks
// tidier and puts case 22 visually under column 2 while the cursor treats it
// as column 0.
#define CASE_ROW_COUNT ((int)(sizeof(caseRowLengths) / sizeof(caseRowLengths[0])))

static void case_position(int index, float outPosition[3])
{
    int row = 0;
    int column = index;
    while (column >= caseRowLengths[row])
    {
        column -= caseRowLengths[row];
        ++row;
    }

    const float gridWidth = (CASE_COLUMNS - 1) * CASE_SPACING_X;
    outPosition[0] = column * CASE_SPACING_X - gridWidth * 0.5f;
    outPosition[1] = CASE_BASE_Y + (CASE_ROW_COUNT - 1 - row) * CASE_SPACING_Y;
    outPosition[2] = CASE_Z;
}

// Where the case the player keeps ends up: on the offer table, beside the
// phone and the deal buttons, the way the show does it.
static const float playerCasePosition[3] = {2.34f, TABLE_TOP_Y, -1.04f};
#define PLAYER_CASE_ROTATION_Y (-22.0f)

// The number decal stands on the case's front face, in its upper half. The
// case is 0.11 thick and 0.34 tall (tools/blender_build_assets.py), so the
// offset has to clear half the thickness -- and then some.
//
// "And then some" is the whole point. At 0.062 the decal stood four tenths of
// a scene unit proud of the face, which sounds like clearance and is not: the
// depth buffer is 16 bits spread over the whole view range, and at four metres
// that gap is far below what it can tell apart. The two surfaces then fought,
// and because a quad is two triangles the winner changed across the diagonal
// -- so every case in the grid appeared to be sheared in half. It reads as a
// geometry bug and is a depth-precision one.
#define CASE_NUMBER_OFFSET_Y 0.20f
#define CASE_NUMBER_OFFSET_Z 0.095f

// How far a pressed button sinks. The dome is about 0.05 tall, so this is
// most of its travel without burying it in the table.
#define BUTTON_PRESS_DEPTH 0.022f

// How far the case under the cursor leans out of the grid. Small on purpose:
// enough to separate it from its neighbours, not enough to break the wall.
#define CASE_HIGHLIGHT_LIFT 0.09f
#define CASE_HIGHLIGHT_OUT 0.17f

static const char *const modelPaths[StudioModel_Count] = {
    [StudioModel_Studio] = "rom:/studio.t3dm",
    [StudioModel_ValueBoard] = "rom:/valueboard.t3dm",
    [StudioModel_ValueSlot] = "rom:/valueslot.t3dm",
    [StudioModel_CaseClosed] = "rom:/case_closed.t3dm",
    [StudioModel_CaseOpen] = "rom:/case_open.t3dm",
    [StudioModel_CaseReveal] = "rom:/case_reveal.t3dm",
    [StudioModel_CaseNumber] = "rom:/casenumber.t3dm",
    [StudioModel_PopBurst] = "rom:/popburst.t3dm",
    [StudioModel_Table] = "rom:/table.t3dm",
    [StudioModel_Phone] = "rom:/phone.t3dm",
    [StudioModel_Button] = "rom:/button.t3dm",
    [StudioModel_Host] = "rom:/host.t3dm",
    [StudioModel_ShowModel] = "rom:/showmodel.t3dm",
    [StudioModel_ShowModelFar] = "rom:/showmodel_far.t3dm",
    [StudioModel_Banker] = "rom:/banker.t3dm",
    [StudioModel_BankerOffice] = "rom:/bankeroffice.t3dm",
    [StudioModel_CashSmall] = "rom:/cash_s.t3dm",
    [StudioModel_CashMedium] = "rom:/cash_m.t3dm",
    [StudioModel_CashLarge] = "rom:/cash_l.t3dm",
    [StudioModel_TrashDuck] = "rom:/trash_duck.t3dm",
    [StudioModel_TrashApple] = "rom:/trash_apple.t3dm",
    [StudioModel_TrashBanana] = "rom:/trash_banana.t3dm",
    [StudioModel_TrashSpoon] = "rom:/trash_spoon.t3dm",
    [StudioModel_TrashPencil] = "rom:/trash_pencil.t3dm",
};

// Which model stands in for each prize, and how big it is inside a case. The
// cash stacks are authored at the size they are on the table, which is wider
// than a case, so a prize in a case is scaled down to fit through the lid.
typedef struct
{
    StudioModelId model;
    float scale;
} StudioPrizeProp;

static const StudioPrizeProp prizeProps[StudioPrize_Count] = {
    [StudioPrize_None] = {StudioModel_Count, 0.0f},
    [StudioPrize_CashSmall] = {StudioModel_CashSmall, 0.85f},
    [StudioPrize_CashMedium] = {StudioModel_CashMedium, 0.55f},
    [StudioPrize_CashLarge] = {StudioModel_CashLarge, 0.40f},
    [StudioPrize_TrashDuck] = {StudioModel_TrashDuck, 0.80f},
    [StudioPrize_TrashApple] = {StudioModel_TrashApple, 0.80f},
    [StudioPrize_TrashBanana] = {StudioModel_TrashBanana, 0.80f},
    [StudioPrize_TrashSpoon] = {StudioModel_TrashSpoon, 0.80f},
    [StudioPrize_TrashPencil] = {StudioModel_TrashPencil, 0.80f},
};

// The reveal, in fractions of the beat. The lid is already swinging when the
// prize starts to rise, and the flash lands on the frame the prize clears the
// case rather than at the start -- the bang goes with the thing appearing, not
// with the lid moving.
#define REVEAL_RISE_START 0.38f
#define REVEAL_RISE_END 0.68f
#define REVEAL_BURST_START 0.46f
#define REVEAL_BURST_GROW 0.22f
#define REVEAL_BURST_END 0.92f

// The flash travels the same line as the prize but takes half again as long
// over it, so the prize pulls away from it. Two things moving out of the same
// hole at the same speed are one thing; at different speeds they separate in
// depth, and on a screen with no other depth cue at this distance that
// parallax is most of what sells the prize as coming *out* rather than as
// appearing in front.
#define REVEAL_BURST_TRAVEL 0.46f

// The prize ends up clear above the open case rather than sitting in it: a
// prop the size of a fist inside a case the size of a hand is unreadable at
// this distance, and the lid needs somewhere to be seen.
// A case is 0.34 tall and the rows are 0.46 apart, so the prize has only
// about a tenth of a unit of clear air above the case before it is standing in
// the row above and looks like it came out of the wrong one.
#define REVEAL_PRIZE_BASE 0.06f

// The prize comes *out* of the case rather than up out of it, because the lid
// now falls forward and the case opens towards the viewer -- a prize rising
// vertically out of a case whose lid is lying flat in front of it is climbing
// out of the back of its own lid. So the travel is mostly along Z, with just
// enough lift to clear the lip.
#define REVEAL_PRIZE_LIFT 0.07f
#define REVEAL_PRIZE_OUT 0.34f
#define REVEAL_BURST_OUT 0.13f

// The prize starts at the back of the case, not the middle of it. Two reasons.
// At 0.17 it floated clear of the closed lid entirely and was visible before
// anything had opened, which gave the reveal away. And at 0.015 it still began
// its travel level with the lid's hinge, so the two passed through each other
// while the lid was still swinging down. Starting behind the hinge gives it the
// length of the case to get moving before it reaches anything.
#define REVEAL_PRIZE_DEPTH (-0.035f)
// Deliberately not much bigger than the case. A flash that fills the frame
// hides the thing it is meant to be drawing attention to, which is what the
// first version of it did.
#define REVEAL_BURST_SIZE 0.46f

// How far the assistant stands from the case she is opening, and how far below
// it she is. The cases are a wall two and a half metres tall and nobody can
// reach the top row, so she is placed relative to the case rather than on the
// floor: her chest arrives at whichever case is being opened. The reveal
// camera is tight enough that her feet are never in shot, which is the only
// reason this is allowed to be a lie.
#define ASSISTANT_SIDE_OFFSET (-0.80f)
#define ASSISTANT_DROP 1.10f
#define ASSISTANT_FRONT_OFFSET 0.34f
#define ASSISTANT_FLOOR (-0.40f)

static float clampf(float value, float low, float high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

// 0 before `from`, 1 after `to`, smoothly in between.
static float ramp(float value, float from, float to)
{
    if (to <= from) return (value >= to) ? 1.0f : 0.0f;
    float t = clampf((value - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// --- Placement ------------------------------------------------------------

static void studio_place_cases(Studio *pStudio);
static SceneLighting studio_light_for(StudioView view);
static void studio_place_values(Studio *pStudio);
static void studio_place_reveal(Studio *pStudio);

static void set_instance(Studio *pStudio, StudioModelId model, int index,
                         const float positionMetres[3],
                         const float rotationDegrees[3], float scale)
{
    const float position[3] = {
        M(positionMetres[0]), M(positionMetres[1]), M(positionMetres[2])};
    const float rotation[3] = {
        DEGREES(rotationDegrees[0]), DEGREES(rotationDegrees[1]),
        DEGREES(rotationDegrees[2])};
    scene_instance_set(&pStudio->placements[model], index, position, rotation, scale);
}

// Matrices are per framebuffer, so every placement has to be rewritten each
// frame into the slot that frame owns. The set is static, so this is a memcpy's
// worth of work rather than a simulation.
static void studio_place_everything(Studio *pStudio)
{
    int used[StudioModel_Count] = {0};
    const uint32_t viewBit = 1u << pStudio->view;

    for (int i = 0; i < PLACEMENT_COUNT; ++i)
    {
        const StudioPlacement *placement = &placements[i];
        if (!(placement->views & viewBit)) continue;

        int index = used[placement->model]++;
        float position[3] = {placement->position[0], placement->position[1],
                             placement->position[2]};

        // A pressed button sinks into the table. It is done here, on the
        // matrix, rather than with the dome's Press action, because both
        // buttons are copies of one model and therefore share one skeleton --
        // posing the bone would press them both.
        if (placement->model == StudioModel_Button &&
            index == pStudio->dressing.pressedButton)
        {
            position[1] -= BUTTON_PRESS_DEPTH;
        }

        set_instance(pStudio, placement->model, index, position,
                     placement->rotationDegrees, placement->scale);
    }

    for (int i = 0; i < StudioModel_Count; ++i)
    {
        if (i == StudioModel_CaseClosed || i == StudioModel_CaseNumber) continue;
        scene_instances_set_visible(&pStudio->placements[i], used[i]);
    }

    studio_place_cases(pStudio);
    studio_place_values(pStudio);
    studio_place_reveal(pStudio);
}

// Twenty-six entries across the two boards, in the boards' own frame.
static void studio_place_values(Studio *pStudio)
{
    // Not on the menu. There is no game in progress there, so every amount is
    // live and the ladder says nothing -- and the menu is the one camera that
    // draws the entire inventory at once, which made it the only one in the
    // game that missed sixty frames a second. The panels stay; the ladder on
    // them does not.
    const uint32_t viewBit = 1u << pStudio->view;
    if (!(V_STUDIO_FLOOR & viewBit) || pStudio->view == StudioView_Menu)
    {
        scene_instances_set_visible(&pStudio->placements[StudioModel_ValueSlot], 0);
        return;
    }

    // Written in colour order rather than in board order.
    //
    // The callback that draws these has to say two things per entry: which
    // amount it shows, and whether it is still in play. The first is a tile
    // window and is different for all twenty-six. The second is one of three
    // primitive colours -- struck off, cheap half, big half -- and grouped,
    // the colour changes only where the group does, which is three commands
    // instead of twenty-six.
    //
    // This was written believing a primitive colour costs a pipeline sync. It
    // does not; see scene_prim_color. The ordering is kept because it is free
    // and three commands beat twenty-six, not because it is worth two dozen
    // RDP drains.
    //
    // Nothing about the board moves, because an entry's *position* still comes
    // from its ladder slot; only the order the matrices are written in changes,
    // and valueOrder is what tells the callback which entry each one is.
    int drawn = 0;
    for (int group = 0; group < 3; ++group)
    {
        for (int slot = 0; slot < STUDIO_VALUE_SLOTS; ++slot)
        {
            const int board = slot / STUDIO_VALUE_PER_BOARD;
            const int belongs = pStudio->dressing.valueTaken[slot] ? 0 : (board + 1);
            if (belongs != group) continue;

            const int row = slot % STUDIO_VALUE_PER_BOARD;
            const float side = (board == 0) ? -1.0f : 1.0f;
            const float yaw = DEGREES(-side * VALUE_BOARD_YAW);

            // The entry sits on the panel's face, so it is offset along the
            // panel's own normal and then turned with it.
            const float position[3] = {
                side * VALUE_BOARD_X + VALUE_SLOT_LIFT * sinf(yaw),
                VALUE_BOARD_Y + VALUE_SLOT_FIRST + row * VALUE_SLOT_PITCH,
                VALUE_BOARD_Z + VALUE_SLOT_LIFT * cosf(yaw),
            };
            const float rotation[3] = {0.0f, -side * VALUE_BOARD_YAW, 0.0f};

            set_instance(pStudio, StudioModel_ValueSlot, drawn, position, rotation, 1.0f);
            pStudio->valueOrder[drawn] = (unsigned char)slot;
            ++drawn;
        }
    }

    scene_instances_set_visible(&pStudio->placements[StudioModel_ValueSlot], drawn);
}

// The case being opened, the prize coming out of it, the flash behind that,
// and the assistant working it. All four are one instance each and only exist
// during the reveal beat, so everything here starts by hiding them.
static void studio_place_reveal(Studio *pStudio)
{
    const StudioDressing *dressing = &pStudio->dressing;

    scene_instances_set_visible(&pStudio->placements[StudioModel_CaseReveal], 0);
    scene_instances_set_visible(&pStudio->placements[StudioModel_PopBurst], 0);

    // Two places a case can open: in the wall, and on the table at the end.
    // They share every part of this except where the case is and who is
    // standing next to it.
    const bool inGrid = dressing->revealCase >= 0 &&
                        dressing->revealCase < STUDIO_CASE_COUNT &&
                        pStudio->view == StudioView_CaseReveal;
    const bool onTable = dressing->revealCase == STUDIO_PLAYER_CASE_SLOT &&
                         pStudio->view == StudioView_PlayerCase;
    if (!inGrid && !onTable) return;

    float base[3];
    float facing = 0.0f;
    if (onTable)
    {
        base[0] = playerCasePosition[0];
        base[1] = playerCasePosition[1];
        base[2] = playerCasePosition[2];
        facing = PLAYER_CASE_ROTATION_Y;
    }
    else
    {
        case_position(dressing->revealCase, base);
        base[1] += CASE_HIGHLIGHT_LIFT;
        base[2] += CASE_HIGHLIGHT_OUT;
    }

    // The opening case stands in the slot the static one has just vacated. The
    // grid stops drawing that slot for the length of the beat -- the rules mark
    // the box open the instant it is opened, and this is what fills the hole --
    // so the swap happens on the frame the camera cuts and is invisible.
    // Drawing both would put a closed case in front of the one opening.
    set_instance(pStudio, StudioModel_CaseReveal, 0, base, (float[3]){0, facing, 0}, 1.0f);
    scene_instances_set_visible(&pStudio->placements[StudioModel_CaseReveal], 1);

    const float progress = clampf(dressing->revealProgress, 0.0f, 1.0f);

    // The prize rises out of the case and stays up.
    const StudioPrizeProp *prop = &prizeProps[dressing->revealPrize];
    if (dressing->revealPrize != StudioPrize_None && prop->model < StudioModel_Count)
    {
        const float rise = ramp(progress, REVEAL_RISE_START, REVEAL_RISE_END);
        const float position[3] = {
            base[0],
            base[1] + REVEAL_PRIZE_BASE + rise * REVEAL_PRIZE_LIFT,
            base[2] + REVEAL_PRIZE_DEPTH + rise * REVEAL_PRIZE_OUT,
        };
        set_instance(pStudio, prop->model, 0, position, (float[3]){0, 0, 0}, prop->scale);
        scene_instances_set_visible(&pStudio->placements[prop->model], 1);
    }

    // The flash, behind the prize and turned to face the camera. It grows
    // quickly, holds, and is gone before the beat ends -- there is no alpha
    // blending on the RDP without sorting triangles, so it cannot fade.
    if (progress > REVEAL_BURST_START && progress < REVEAL_BURST_END)
    {
        const float grow = ramp(progress, REVEAL_BURST_START,
                                REVEAL_BURST_START + REVEAL_BURST_GROW);
        // Same line as the prize, further back along it.
        const float trail = ramp(progress, REVEAL_BURST_START,
                                 REVEAL_BURST_START + REVEAL_BURST_TRAVEL);
        const float position[3] = {
            base[0],
            base[1] + REVEAL_PRIZE_BASE + 0.02f + trail * REVEAL_PRIZE_LIFT * 0.5f,
            base[2] + REVEAL_PRIZE_DEPTH + trail * REVEAL_BURST_OUT,
        };

        // Yaw towards the eye. Our cameras are near enough level that turning
        // about Y alone is indistinguishable from a full billboard, and it
        // keeps the quad standing upright.
        const float yaw = atan2f(pStudio->appliedShot.eye[0] - position[0],
                                 pStudio->appliedShot.eye[2] - position[2]);
        const float rotation[3] = {0.0f, yaw * 180.0f / (float)M_PI, 0.0f};

        set_instance(pStudio, StudioModel_PopBurst, 0, position, rotation,
                     REVEAL_BURST_SIZE * (0.25f + grow * 0.75f));
        scene_instances_set_visible(&pStudio->placements[StudioModel_PopBurst], 1);
    }

    // On the table it is the host's moment, and he is already standing there.
    if (onTable) return;

    // One assistant, beside the case, instead of the two standing at the value
    // boards. Both copies share one skeleton, so if both were drawn they would
    // both play the reveal -- one of them at nothing.
    const float assistant[3] = {
        base[0] + ASSISTANT_SIDE_OFFSET,
        clampf(base[1] - ASSISTANT_DROP, ASSISTANT_FLOOR, 100.0f),
        base[2] + ASSISTANT_FRONT_OFFSET,
    };
    // Facing the case she is opening. The case is up and to her right, and the
    // camera is behind her right shoulder, so this is a three-quarter view of
    // someone working -- which is what selling a prop looks like. The value is
    // not obvious from the axes: a positive Y rotation turns the model towards
    // screen left here, so aiming at something on the right is a large
    // negative angle rather than a small positive one.
    set_instance(pStudio, StudioModel_ShowModel, 0, assistant,
                 (float[3]){0, -113, 0}, 1.0f);
    scene_instances_set_visible(&pStudio->placements[StudioModel_ShowModel], 1);
}

// The case grid. Every case that is still in the game is written into the
// front of the instance array and counted; the rest are simply not drawn, and
// the parallel caseNumber table is what lets the number callback still know
// which number each surviving matrix belongs to.
static void studio_place_cases(Studio *pStudio)
{
    const uint32_t viewBit = 1u << pStudio->view;
    if (!(V_CASES & viewBit))
    {
        scene_instances_set_visible(&pStudio->placements[StudioModel_CaseClosed], 0);
        scene_instances_set_visible(&pStudio->placements[StudioModel_CaseNumber], 0);
        return;
    }

    const StudioDressing *dressing = &pStudio->dressing;

    int drawn = 0;
    for (int slot = 0; slot < STUDIO_CASE_COUNT; ++slot)
    {
        if (!dressing->caseInGrid[slot]) continue;

        float position[3];
        case_position(slot, position);

        if (slot == dressing->highlightedCase)
        {
            position[1] += CASE_HIGHLIGHT_LIFT;
            position[2] += CASE_HIGHLIGHT_OUT;
        }

        set_instance(pStudio, StudioModel_CaseClosed, drawn, position,
                     (float[3]){0, 0, 0}, 1.0f);

        position[1] += CASE_NUMBER_OFFSET_Y;
        position[2] += CASE_NUMBER_OFFSET_Z;
        set_instance(pStudio, StudioModel_CaseNumber, drawn, position,
                     (float[3]){0, 0, 0}, 1.0f);

        pStudio->caseNumber[drawn] = slot + 1;
        ++drawn;
    }

    // The case the player kept, on the table. It is the same model and the
    // same number decal as any other case; only the matrix differs, which is
    // why it costs one more instance rather than another asset.
    const bool playerCaseOpening = dressing->revealCase == STUDIO_PLAYER_CASE_SLOT;
    if (dressing->playerCase >= 0 && dressing->playerCase < STUDIO_CASE_COUNT &&
        !playerCaseOpening)
    {
        float position[3] = {playerCasePosition[0], playerCasePosition[1],
                             playerCasePosition[2]};
        const float rotation[3] = {0, PLAYER_CASE_ROTATION_Y, 0};

        set_instance(pStudio, StudioModel_CaseClosed, drawn, position, rotation, 1.0f);

        position[1] += CASE_NUMBER_OFFSET_Y;
        position[2] += CASE_NUMBER_OFFSET_Z;
        set_instance(pStudio, StudioModel_CaseNumber, drawn, position, rotation, 1.0f);

        pStudio->caseNumber[drawn] = dressing->playerCase + 1;
        ++drawn;
    }

    scene_instances_set_visible(&pStudio->placements[StudioModel_CaseClosed], drawn);
    scene_instances_set_visible(&pStudio->placements[StudioModel_CaseNumber], drawn);
}

// --- Lifetime -------------------------------------------------------------

static int placement_count_for(StudioModelId model)
{
    if (model == StudioModel_CaseClosed || model == StudioModel_CaseNumber)
    {
        return STUDIO_CASE_SLOTS;
    }

    // The reveal props are placed by studio_place_reveal rather than by a row
    // in the table, because where they go depends on which case is opening.
    // The full-detail show model is one of them now: she has no row of her own
    // and exists only for the one shot she is close enough to be worth it in.
    if (model == StudioModel_CaseReveal || model == StudioModel_PopBurst ||
        model == StudioModel_ShowModel)
    {
        return 1;
    }
    if (model == StudioModel_ValueSlot)
    {
        return STUDIO_VALUE_SLOTS;
    }

    int count = 0;
    for (int i = 0; i < PLACEMENT_COUNT; ++i)
    {
        if (placements[i].model == model) ++count;
    }
    return count;
}

bool studio_init(Studio *pStudio)
{
    if (!pStudio) return false;
    memset(pStudio, 0, sizeof(*pStudio));

    pStudio->focusCase = -1;
    pStudio->openingCase = -1;
    studio_dressing_default(&pStudio->dressing);

    int loaded = 0;
    for (int i = 0; i < StudioModel_Count; ++i)
    {
        int count = placement_count_for((StudioModelId)i);
        if (count == 0) continue;

        if (!scene_model_load(&pStudio->models[i], modelPaths[i]))
        {
            // Deliberately not fatal. An artist mid-way through replacing an
            // asset gets a set with a hole in it rather than a black screen.
            debugf("studio: missing %s\n", modelPaths[i]);
            continue;
        }
        if (!scene_instances_init(&pStudio->placements[i], count))
        {
            debugf("studio: out of memory placing %s\n", modelPaths[i]);
            scene_model_free(&pStudio->models[i]);
            continue;
        }
        // Worth the ROM space: when an asset silently fails to appear, this
        // line is the difference between "which of twenty models is it" and a
        // one-frame answer. Captured by tools/emu/n64emu.py as rom.log.
        debugf("studio: %-24s x%-3d %s %lu anim(s)\n", modelPaths[i], count,
               pStudio->models[i].skinned ? "rigged " : "static ",
               t3d_model_get_animation_count(pStudio->models[i].model));
        ++loaded;
    }

    if (loaded == 0)
    {
        debugf("studio: nothing loaded\n");
        return false;
    }

    scene_anim_start(&pStudio->models[StudioModel_Host],
                     &pStudio->hostIdle, "Idle", true);
    scene_anim_start(&pStudio->models[StudioModel_ShowModel],
                     &pStudio->showModelIdle, "Idle", true);
    scene_anim_start(&pStudio->models[StudioModel_ShowModelFar],
                     &pStudio->showModelFarIdle, "Idle", true);
    scene_anim_start(&pStudio->models[StudioModel_Phone],
                     &pStudio->phoneRing, "Ring", true);
    scene_anim_start(&pStudio->models[StudioModel_Banker],
                     &pStudio->bankerIdle, "Idle", true);
    // A one-shot: it plays once per reveal and holds its last pose, and
    // scene_anim_rewind starts it again. It must not loop -- the clip is
    // shorter than the beat, so a looping lid would slam shut again while the
    // camera is still on it.
    scene_anim_start(&pStudio->models[StudioModel_CaseReveal],
                     &pStudio->caseOpen, "Open", false);

    // The camera starts where it is, not somewhere else: without this the
    // first frame blends in from an all-zero shot inside the floor.
    pStudio->view = StudioView_Menu;
    pStudio->cutFrame = STUDIO_CUT_FRAMES;
    pStudio->cutFromLight = studio_light_for(StudioView_Menu);

    pStudio->ready = true;
    return true;
}

void studio_free(Studio *pStudio)
{
    if (!pStudio) return;

    scene_anim_stop(&pStudio->hostIdle);
    scene_anim_stop(&pStudio->showModelIdle);
    scene_anim_stop(&pStudio->showModelFarIdle);
    scene_anim_stop(&pStudio->phoneRing);
    scene_anim_stop(&pStudio->bankerIdle);
    scene_anim_stop(&pStudio->caseOpen);

    for (int i = 0; i < StudioModel_Count; ++i)
    {
        scene_instances_free(&pStudio->placements[i]);
        scene_model_free(&pStudio->models[i]);
    }
    pStudio->ready = false;
}

// --- Camera ---------------------------------------------------------------

// Every camera drifts. A completely still shot of a still set looks like a
// paused game, and the drift costs two sines a frame -- but it is deliberately
// under a tenth of a metre, because this is a camera that is meant to be
// looking rather than moving.
#define DRIFT_PERIOD 0.31f

static float drift(const Studio *pStudio, float amplitude, float phase)
{
    return amplitude * sinf(pStudio->orbit * DRIFT_PERIOD + phase);
}

// --- The menu's framings ---------------------------------------------------
//
// The menu is one StudioView and four shots. One slow orbit is a screensaver
// by the third time a player sees it, and it is also the only camera in the
// game that has to hold interest with nothing happening on the set. Each shot
// is held for about five and a half seconds and then cut to the next, through
// the same twelve-frame blend a view change uses.
//
// Every framing has to respect what is placed for V(Menu), which is not the
// whole set: the left-hand show model and the large cash stack were taken off
// the menu for frame time and are still off it. So the shots favour the middle
// and the stage-right side, where the host, the table and its dressing are.
#define MENU_SHOT_FRAMES 330
#define MENU_SHOT_COUNT 4

// C6a: the original slow arc across the front of the set. It never swings round
// the back, because the set has three walls and no fourth one.
#define MENU_ORBIT_RADIUS 7.4f
#define MENU_ORBIT_SWEEP_DEGREES 20.0f
#define MENU_ORBIT_HEIGHT 2.5f

static void shot_menu_orbit(const Studio *pStudio, StudioShot *out)
{
    float angle = DEGREES(MENU_ORBIT_SWEEP_DEGREES) * sinf(pStudio->orbit);

    const float targetX = 0.0f, targetY = 1.15f, targetZ = -1.6f;

    out->eye[0] = targetX + sinf(angle) * MENU_ORBIT_RADIUS;
    out->eye[1] = MENU_ORBIT_HEIGHT;
    out->eye[2] = targetZ + cosf(angle) * MENU_ORBIT_RADIUS;
    out->target[0] = targetX;
    out->target[1] = targetY;
    out->target[2] = targetZ;
    out->fov = 60.0f;
}

// C6b: low and close on the offer table, where the loose dressing is -- an open
// case, two cash stacks and five joke prizes that are otherwise only ever seen
// for a second at a time coming out of a case.
static void shot_menu_table(const Studio *pStudio, StudioShot *out)
{
    // Above the table top and round to the far side of it, which is two
    // separate lessons. At eye height 1.06 the camera was under the lip, so
    // half the frame was the slab's front edge and the props were seen from
    // below -- a shot of a table rather than of what is on it. And at x = 1.05
    // it was standing on the host, who is at x = 1.15 on the menu: he arrived
    // as a red smear down one side of the frame, half a metre from the lens.
    out->eye[0] = 3.95f + drift(pStudio, 0.07f, 0.0f);
    out->eye[1] = 1.46f + drift(pStudio, 0.03f, 1.3f);
    out->eye[2] = 2.15f;
    out->target[0] = 2.92f;
    out->target[1] = 0.92f;
    out->target[2] = -0.88f;
    out->fov = 44.0f;
}

// C6c: high and pushed back, sliding along the wall of cases. The crowd sits
// above the board and this is the only shot in the game that gives it the top
// half of the frame.
static void shot_menu_board(const Studio *pStudio, StudioShot *out)
{
    // In front of the host, not behind him. On the menu he stands at z = 1.35
    // and the first version of this put the camera at 1.10 -- a quarter of a
    // metre behind his back -- so the shot was a man's shoulder with a board
    // somewhere behind it.
    out->eye[0] = 0.30f + drift(pStudio, 0.45f, 0.0f);
    out->eye[1] = 2.85f + drift(pStudio, 0.05f, 2.1f);
    out->eye[2] = 3.60f;
    out->target[0] = 0.55f;
    out->target[1] = 1.70f;
    out->target[2] = -3.00f;
    out->fov = 52.0f;
}

// C6d: a three-quarter on the host, from his left, so he lands right of the
// frame's centre with the 2D menu down the other side.
static void shot_menu_host(const Studio *pStudio, StudioShot *out)
{
    out->eye[0] = -1.05f + drift(pStudio, 0.05f, 0.7f);
    out->eye[1] = 1.62f + drift(pStudio, 0.03f, 1.9f);
    out->eye[2] = 3.75f;
    out->target[0] = 1.18f;
    out->target[1] = 1.16f;
    out->target[2] = 1.34f;
    out->fov = 44.0f;
}

static void shot_menu(const Studio *pStudio, StudioShot *out)
{
    switch (pStudio->menuShot)
    {
    case 1:  shot_menu_table(pStudio, out); break;
    case 2:  shot_menu_board(pStudio, out); break;
    case 3:  shot_menu_host(pStudio, out); break;
    case 0:
    default: shot_menu_orbit(pStudio, out); break;
    }
}

// C1 WIDE_GRID: the working camera, and the one the player spends the game
// looking through. Framed to hold the grid, both value boards and the offer
// table at once, because the player's own case sits on that table from the
// moment they pick it and has to stay in shot.
static void shot_wide_grid(const Studio *pStudio, StudioShot *out)
{
    out->eye[0] = 0.45f + drift(pStudio, 0.12f, 0.0f);
    out->eye[1] = 1.95f + drift(pStudio, 0.04f, 1.7f);
    out->eye[2] = 3.30f;
    out->target[0] = 0.55f;
    out->target[1] = 1.38f;
    out->target[2] = -2.30f;
    out->fov = 56.0f;
}

// C2 CASE_MEDIUM: in on one case, from slightly above and to the side so the
// lid has somewhere to open into.
static void shot_case_reveal(const Studio *pStudio, StudioShot *out)
{
    float position[3] = {0.0f, 1.2f, CASE_Z};
    if (pStudio->focusCase >= 0 && pStudio->focusCase < STUDIO_CASE_COUNT)
    {
        case_position(pStudio->focusCase, position);
    }

    // A two-shot: the assistant stands to the left of the case, so the frame
    // has to hold a person and a briefcase at once. Framed on the gap between
    // them rather than on either.
    out->eye[0] = position[0] + 0.80f + drift(pStudio, 0.04f, 0.0f);
    out->eye[1] = position[1] + 0.56f;
    out->eye[2] = position[2] + 4.10f;
    out->target[0] = position[0] - 0.24f;
    out->target[1] = position[1] + 0.04f;
    out->target[2] = position[2];
    out->fov = 40.0f;
}

// C3 OFFER_TABLE: the table, the phone, the two buttons and the host behind
// them. The player's own case is on the left of this frame.
//
// It is two framings, and which one is live is a ramp rather than a switch.
// The wide one is the offer itself. The tight one is the telephone, for the
// first shot of the banker beat -- and it exists because from the wide framing
// the phone is a dark object the size of a thumbnail behind the host, so a beat
// captioned "that will be the banker" showed a ringing telephone that nobody
// could find. See Studio.phoneShot for why it eases rather than cuts.
static void shot_offer_table(const Studio *pStudio, StudioShot *out)
{
    // High enough to clear the host's head: he plays Present here, which puts
    // an arm above it, and a camera at chest height crops both.
    StudioShot wide;
    wide.eye[0] = 3.25f;
    wide.eye[1] = 1.86f;
    wide.eye[2] = 2.70f;
    wide.target[0] = 2.35f;
    wide.target[1] = 0.98f;
    wide.target[2] = -0.75f;
    wide.fov = 52.0f;

    // In on the handset, with the host at the left edge of the frame -- it is
    // his telephone and the shot is better for having a person in it.
    StudioShot phone;
    phone.eye[0] = 2.05f;
    phone.eye[1] = 1.58f;
    phone.eye[2] = 1.42f;
    phone.target[0] = 2.62f;
    phone.target[1] = 0.90f;
    phone.target[2] = -0.48f;
    phone.fov = 42.0f;

    // ramp() rather than ease(): same smoothstep, and it is declared above.
    const float t = ramp(pStudio->phoneShot, 0.0f, 1.0f);
    for (int i = 0; i < 3; ++i)
    {
        out->eye[i] = wide.eye[i] + (phone.eye[i] - wide.eye[i]) * t;
        out->target[i] = wide.target[i] + (phone.target[i] - wide.target[i]) * t;
    }
    out->fov = wide.fov + (phone.fov - wide.fov) * t;

    out->eye[0] += drift(pStudio, 0.06f, 0.6f);
    out->eye[1] += drift(pStudio, 0.03f, 2.2f);
}

// C4 BANKER_CUTAWAY: the one camera with a scripted move rather than a drift.
// It creeps in on the silhouette over the length of the shot, which is the
// whole tonal point of it -- and the reason it is worth the extra geometry
// sitting behind the wall.
//
// The shot is the second half of the banker beat rather than all of it: the
// first forty-five frames are the telephone ringing on the contestant's table
// (BANKER_RING_FRAMES in screen_playing.c). The creep has to complete in what
// is left or it stops before it arrives, which reads as the camera losing
// interest.
#define BANKER_DOLLY_FRAMES 105.0f

static void shot_banker(const Studio *pStudio, StudioShot *out)
{
    float t = (float)pStudio->viewFrames / BANKER_DOLLY_FRAMES;
    if (t > 1.0f) t = 1.0f;

    out->eye[0] = -3.10f - t * 0.60f;
    out->eye[1] = 1.48f - t * 0.16f;
    out->eye[2] = -1.05f - t * 0.18f;
    out->target[0] = -5.62f;
    out->target[1] = 1.12f;
    out->target[2] = -1.60f;
    out->fov = 56.0f - t * 7.0f;
}

// C5 PLAYER_CASE_HERO: the player's own case on the table, close.
static void shot_player_case(const Studio *pStudio, StudioShot *out)
{
    out->eye[0] = playerCasePosition[0] - 0.06f + drift(pStudio, 0.04f, 1.1f);
    out->eye[1] = playerCasePosition[1] + 0.54f;
    out->eye[2] = playerCasePosition[2] + 1.85f;
    out->target[0] = playerCasePosition[0] + 0.04f;
    out->target[1] = playerCasePosition[1] + 0.17f;
    out->target[2] = playerCasePosition[2];
    out->fov = 44.0f;
}

// --- Lighting per camera ---------------------------------------------------
//
// docs/v2-presentation.md section 10 had this as open question 7: everything
// was lit by one fixed key and a lot of ambient, set once in scene_frame_begin
// and never touched. A game show set is the most theatrically lit room there
// is, and a single front key renders it as a car park with furniture in it.
//
// Two lights now, and a mood per camera. The key is warm and from the front
// left, which is where the lamps on the back wall are painted; the fill is
// cool, comes from the other side, and exists so that the shadow half of a
// character is a colour rather than a flat block of ambient. Ambient comes
// down to make room for both -- the old value did most of the lighting by
// itself, which is why nothing on the set had a lit side and a dark side.
//
// The banker's corner is the one that is not the studio at all: a cold, dim
// office lit through a window from behind the man in it. Almost nothing there
// is lit geometry -- the backdrop and the silhouette are both `shaded=False`
// -- so what this actually changes is the wall around them and the desk. It is
// written down anyway, because the cut into and out of that corner blends
// through it and the room either side does change colour.
static SceneLighting studio_light_for(StudioView view)
{
    switch (view)
    {
    case StudioView_CaseReveal:
        // Tight on one case, and the case is the subject: a harder key across
        // it so the lid has a lit face and a dark one while it swings.
        return (SceneLighting){
            .ambient = {84, 86, 110, 0xFF},
            .key = {0xFF, 0xF6, 0xE2, 0xFF},
            .keyDirection = {0.55f, -0.62f, -0.55f},
            .fill = {70, 92, 150, 0xFF},
            .fillDirection = {-0.75f, -0.15f, 0.45f},
        };

    case StudioView_PlayerCase:
        return (SceneLighting){
            .ambient = {90, 90, 112, 0xFF},
            .key = {0xFF, 0xF4, 0xE0, 0xFF},
            .keyDirection = {0.30f, -0.70f, -0.62f},
            .fill = {66, 84, 138, 0xFF},
            .fillDirection = {-0.72f, -0.20f, 0.42f},
        };

    case StudioView_Banker:
        return (SceneLighting){
            .ambient = {46, 50, 74, 0xFF},
            .key = {150, 178, 220, 0xFF},
            .keyDirection = {0.92f, -0.30f, 0.10f},
            .fill = {44, 38, 48, 0xFF},
            .fillDirection = {-0.50f, -0.30f, 0.60f},
        };

    case StudioView_Menu:
        // The front of house, and the one shot with no game under it, so it
        // can afford the most contrast.
        return (SceneLighting){
            .ambient = {88, 88, 112, 0xFF},
            .key = {0xFF, 0xEE, 0xD6, 0xFF},
            .keyDirection = {0.35f, -0.75f, -0.55f},
            .fill = {62, 82, 142, 0xFF},
            .fillDirection = {-0.65f, -0.25f, 0.50f},
        };

    case StudioView_WideGrid:
    case StudioView_OfferTable:
    case StudioView_Count:
    default:
        return (SceneLighting){
            .ambient = {94, 94, 116, 0xFF},
            .key = {0xFF, 0xF2, 0xDC, 0xFF},
            .keyDirection = {0.40f, -0.80f, -0.45f},
            .fill = {58, 76, 132, 0xFF},
            .fillDirection = {-0.70f, -0.20f, 0.55f},
        };
    }
}

static uint8_t mix_channel(uint8_t from, uint8_t to, float t)
{
    return (uint8_t)((float)from + ((float)to - (float)from) * t);
}

static color_t mix_color(color_t from, color_t to, float t)
{
    return (color_t){mix_channel(from.r, to.r, t), mix_channel(from.g, to.g, t),
                     mix_channel(from.b, to.b, t), 0xFF};
}

static SceneLighting mix_lighting(const SceneLighting *from, const SceneLighting *to,
                                  float t)
{
    SceneLighting out;
    out.ambient = mix_color(from->ambient, to->ambient, t);
    out.key = mix_color(from->key, to->key, t);
    out.fill = mix_color(from->fill, to->fill, t);
    for (int i = 0; i < 3; ++i)
    {
        out.keyDirection[i] =
            from->keyDirection[i] + (to->keyDirection[i] - from->keyDirection[i]) * t;
        out.fillDirection[i] =
            from->fillDirection[i] + (to->fillDirection[i] - from->fillDirection[i]) * t;
    }
    return out;
}

static void studio_shot_for(const Studio *pStudio, StudioView view, StudioShot *out)
{
    switch (view)
    {
    case StudioView_WideGrid:   shot_wide_grid(pStudio, out); break;
    case StudioView_CaseReveal: shot_case_reveal(pStudio, out); break;
    case StudioView_OfferTable: shot_offer_table(pStudio, out); break;
    case StudioView_Banker:     shot_banker(pStudio, out); break;
    case StudioView_PlayerCase: shot_player_case(pStudio, out); break;
    case StudioView_Menu:
    case StudioView_Count:
    default:                    shot_menu(pStudio, out); break;
    }
}

// Starts a blend from wherever the camera and the lighting are now. A cut that
// interrupts a cut therefore snaps to the interrupted blend's current position,
// which is close enough at twelve frames not to be visible and avoids keeping a
// second shot around to interpolate from.
//
// Called before the thing that changes -- the view, or which of the menu's
// framings is live -- because it reads the outgoing one.
static void studio_begin_cut(Studio *pStudio)
{
    studio_shot_for(pStudio, pStudio->view, &pStudio->cutFrom);
    pStudio->cutFromLight = studio_light_for(pStudio->view);
    pStudio->cutFrame = 0;
    pStudio->viewFrames = 0;
}

void studio_camera_set(Studio *pStudio, StudioView view)
{
    if (!pStudio || view < 0 || view >= StudioView_Count) return;
    if (pStudio->view == view) return;

    studio_begin_cut(pStudio);
    pStudio->view = view;
}

// The menu's framings, on a timer. Only while the menu camera is the live one;
// every other view is one shot and is cut to by a screen.
static void studio_menu_shot_update(Studio *pStudio)
{
    if (pStudio->view != StudioView_Menu)
    {
        pStudio->menuShotFrames = 0;
        return;
    }
    if (++pStudio->menuShotFrames < MENU_SHOT_FRAMES) return;

    pStudio->menuShotFrames = 0;
    studio_begin_cut(pStudio);
    pStudio->menuShot = (pStudio->menuShot + 1) % MENU_SHOT_COUNT;
    // Framing a shot means knowing which one a frame is, and the menu is the
    // one camera whose shot the perf line cannot name -- it reports the view,
    // and all four of these are the same view.
    debugf("studio: menu shot %d\n", pStudio->menuShot);
}

void studio_dressing_default(StudioDressing *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < STUDIO_CASE_COUNT; ++i) out->caseInGrid[i] = true;
    out->highlightedCase = -1;
    out->playerCase = -1;
    out->pressedButton = -1;
    out->revealCase = -1;
    out->revealPrize = StudioPrize_None;
}

void studio_set_dressing(Studio *pStudio, const StudioDressing *dressing)
{
    if (!pStudio || !dressing) return;
    pStudio->dressing = *dressing;
}

void studio_focus_case(Studio *pStudio, int slot)
{
    if (!pStudio) return;
    pStudio->focusCase = (slot >= 0 && slot < STUDIO_CASE_COUNT) ? slot : -1;
}

bool studio_case_anchor(const Studio *pStudio, int slot, fm_vec3_t *out)
{
    if (!pStudio || !out) return false;

    float position[3];
    if (slot == STUDIO_PLAYER_CASE_SLOT ||
        (slot >= 0 && slot == pStudio->dressing.playerCase))
    {
        position[0] = playerCasePosition[0];
        position[1] = playerCasePosition[1];
        position[2] = playerCasePosition[2];
    }
    else if (slot >= 0 && slot < STUDIO_CASE_COUNT)
    {
        case_position(slot, position);
        if (slot == pStudio->dressing.highlightedCase)
        {
            position[1] += CASE_HIGHLIGHT_LIFT;
            position[2] += CASE_HIGHLIGHT_OUT;
        }
    }
    else
    {
        return false;
    }

    out->v[0] = M(position[0]);
    out->v[1] = M(position[1] + CASE_NUMBER_OFFSET_Y);
    out->v[2] = M(position[2] + CASE_NUMBER_OFFSET_Z);
    return true;
}

// Smoothstep, so a cut leaves and arrives at rest instead of starting and
// stopping abruptly. With STUDIO_CUT_FRAMES at 12 the difference is small but
// it is the difference between a camera and a teleport.
static float ease(float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static void studio_apply_camera(Studio *pStudio)
{
    StudioShot live;
    studio_shot_for(pStudio, pStudio->view, &live);

    StudioShot shot = live;
    if (pStudio->cutFrame < STUDIO_CUT_FRAMES)
    {
        float t = ease((float)pStudio->cutFrame / (float)STUDIO_CUT_FRAMES);
        for (int i = 0; i < 3; ++i)
        {
            shot.eye[i] = pStudio->cutFrom.eye[i] + (live.eye[i] - pStudio->cutFrom.eye[i]) * t;
            shot.target[i] = pStudio->cutFrom.target[i] + (live.target[i] - pStudio->cutFrom.target[i]) * t;
        }
        shot.fov = pStudio->cutFrom.fov + (live.fov - pStudio->cutFrom.fov) * t;
    }

    pStudio->appliedShot = shot;

    // The lighting rides the same blend. A cut into the banker's corner
    // otherwise changes the colour of the whole room in one frame, which reads
    // as a fault rather than as a change of scene.
    const SceneLighting liveLight = studio_light_for(pStudio->view);
    if (pStudio->cutFrame < STUDIO_CUT_FRAMES)
    {
        const float t = ease((float)pStudio->cutFrame / (float)STUDIO_CUT_FRAMES);
        const SceneLighting blended = mix_lighting(&pStudio->cutFromLight, &liveLight, t);
        scene_set_lighting(&blended);
    }
    else
    {
        scene_set_lighting(&liveLight);
    }

    fm_vec3_t eye = {{M(shot.eye[0]), M(shot.eye[1]), M(shot.eye[2])}};
    fm_vec3_t target = {{M(shot.target[0]), M(shot.target[1]), M(shot.target[2])}};
    scene_camera_look_at(&eye, &target, shot.fov);
}

// --- Update ---------------------------------------------------------------

// Whether a model has any placement at all in the camera that is live. The
// banker's corner contains no cases and the wide grid contains no banker, so a
// pose recalculated for something off camera is thirty-one bone matrices
// nobody will see. Placement already knows this -- it is the same mask -- but
// placement runs at draw time and animation runs before it.
static bool model_in_view(const Studio *pStudio, StudioModelId model)
{
    const uint32_t viewBit = 1u << pStudio->view;
    for (int i = 0; i < PLACEMENT_COUNT; ++i)
    {
        if (placements[i].model == model && (placements[i].views & viewBit)) return true;
    }
    return false;
}

// The lid and the two characters, for whatever is happening this frame.
//
// This chooses the clips; advancing them is studio_update's job, because the
// two thirty-one bone characters do not advance every frame. Choosing is free
// and has to happen on the frame the beat changes; advancing is the expensive
// half.
//
// The lid is scrubbed rather than played: it is exactly as far open as the
// beat is far through, so a player who skips the reveal skips the lid with it
// instead of catching it half open on the way back to the board.
static bool studio_update_reveal(Studio *pStudio)
{
    const StudioDressing *dressing = &pStudio->dressing;
    const bool revealing = dressing->revealCase >= 0 &&
                           (pStudio->view == StudioView_CaseReveal ||
                            pStudio->view == StudioView_PlayerCase);

    // Rewound on the frame a different case starts opening, then left to play.
    // The lid is a one-shot that has to be able to happen twenty-five times.
    const int opening = revealing ? dressing->revealCase : -1;
    if (opening != pStudio->openingCase)
    {
        pStudio->openingCase = opening;
        if (opening >= 0)
        {
            scene_anim_rewind(&pStudio->caseOpen);
            scene_anim_rewind(&pStudio->showModelIdle);
        }
    }
    if (revealing) scene_anim_update(&pStudio->caseOpen, SCENE_FRAME_SECONDS);

    scene_anim_play(&pStudio->models[StudioModel_ShowModel],
                    &pStudio->showModelIdle,
                    revealing ? "Reveal" : "Idle", !revealing);

    const char *hostAction = "Idle";
    switch (dressing->hostPose)
    {
    case StudioHostPose_Present: hostAction = "Present"; break;
    case StudioHostPose_Clap:    hostAction = "Clap"; break;
    case StudioHostPose_Idle:
    default:                     hostAction = "Idle"; break;
    }
    // Present holds its last pose, so it is played once rather than looped;
    // the other two are cycles.
    scene_anim_play(&pStudio->models[StudioModel_Host], &pStudio->hostIdle,
                    hostAction, dressing->hostPose != StudioHostPose_Present);

    return revealing;
}

// The two characters are thirty-one bones each, and a pose is thirty-one
// matrices built and multiplied and converted to fixed point. Measured on the
// wide grid, animation was 2.7 ms of a 17.6 ms frame -- the second largest
// thing in the game after the characters' own geometry -- for two idle loops
// that breathe.
//
// So they take turns: one of them is advanced each frame, by two frames' worth
// of time, which is thirty updates a second each. That is above the rate the
// motion was authored to read at and well above the rate a fifty-pixel-tall
// assistant leaning on a value board can express. Everything else in the set
// that moves is a two-bone rig and stays at full rate, including the case lid,
// because the lid is a beat rather than a background.
#define STUDIO_HEAVY_POSE_PERIOD 2

void studio_update(Studio *pStudio)
{
    if (!pStudio || !pStudio->ready) return;

    pStudio->orbit += 0.004f;
    if (pStudio->orbit > 2.0f * (float)M_PI) pStudio->orbit -= 2.0f * (float)M_PI;

    // The offer camera's push-in on the telephone, at the rate a cut runs at.
    const float phoneTarget = pStudio->dressing.phoneRinging ? 1.0f : 0.0f;
    const float phoneStep = 1.0f / (float)STUDIO_CUT_FRAMES;
    if (pStudio->phoneShot < phoneTarget)
    {
        pStudio->phoneShot += phoneStep;
        if (pStudio->phoneShot > 1.0f) pStudio->phoneShot = 1.0f;
    }
    else if (pStudio->phoneShot > phoneTarget)
    {
        pStudio->phoneShot -= phoneStep;
        if (pStudio->phoneShot < 0.0f) pStudio->phoneShot = 0.0f;
    }

    if (pStudio->cutFrame < STUDIO_CUT_FRAMES) ++pStudio->cutFrame;
    ++pStudio->viewFrames;
    studio_menu_shot_update(pStudio);

    if (perf_part_enabled(PerfPart_Anim))
    {
        pStudio->animPhase = (pStudio->animPhase + 1) % STUDIO_HEAVY_POSE_PERIOD;
        const float heavyDelta = SCENE_FRAME_SECONDS * STUDIO_HEAVY_POSE_PERIOD;

        // Clips are chosen every frame; only the clocks and the poses are
        // rationed. The reveal returns whether a case is opening, which is the
        // one thing that makes the assistant worth drawing outside the grid.
        const bool revealing = studio_update_reveal(pStudio);

        if (pStudio->animPhase == 0 && model_in_view(pStudio, StudioModel_Host))
        {
            scene_anim_update(&pStudio->hostIdle, heavyDelta);
            scene_model_pose_update(&pStudio->models[StudioModel_Host]);
        }
        if (pStudio->animPhase == 1)
        {
            // The full mesh only ever appears in the reveal, so outside it
            // there is no pose worth recalculating.
            if (revealing)
            {
                scene_anim_update(&pStudio->showModelIdle, heavyDelta);
                scene_model_pose_update(&pStudio->models[StudioModel_ShowModel]);
            }
            if (model_in_view(pStudio, StudioModel_ShowModelFar))
            {
                scene_anim_update(&pStudio->showModelFarIdle, heavyDelta);
                scene_model_pose_update(&pStudio->models[StudioModel_ShowModelFar]);
            }
        }

        // The handset only bobs while the banker is on the line. Left running
        // it reads as a fault in the set rather than as a phone.
        if (pStudio->dressing.phoneRinging)
        {
            scene_anim_update(&pStudio->phoneRing, SCENE_FRAME_SECONDS);
            scene_model_pose_update(&pStudio->models[StudioModel_Phone]);
        }

        if (model_in_view(pStudio, StudioModel_Banker))
        {
            scene_anim_update(&pStudio->bankerIdle, SCENE_FRAME_SECONDS);
            scene_model_pose_update(&pStudio->models[StudioModel_Banker]);
        }

        if (revealing) scene_model_pose_update(&pStudio->models[StudioModel_CaseReveal]);
    }

    // The camera is placed here rather than at draw time because t3d advances
    // its buffered viewport slot inside t3d_viewport_attach: a camera set after
    // that lands on the next frame instead of this one.
    studio_apply_camera(pStudio);
}

// --- Draw -----------------------------------------------------------------

// Called between copies of the case-number quad. Every case shares one atlas
// and one two-triangle mesh; this is what makes each copy show a different
// number. The matrices are packed, so which number belongs to which matrix
// comes from the parallel table filled during placement.
static void select_case_number(void *userData, int index)
{
    const Studio *pStudio = (const Studio *)userData;
    scene_number_window(pStudio->caseNumber[index]);
}

// The two buttons share one dome and one texture: DEAL is the left half of it,
// NO DEAL the right. Instance 0 is the deal button.
static void select_button_label(void *userData, int index)
{
    (void)userData;
    scene_atlas_window(SCENE_BUTTON_ANCHOR_X, 0,
                       index * SCENE_BUTTON_LABEL_WIDTH, 0);
}

// Called between copies of the value-board entry. Two RDP commands each: which
// amount this entry shows, and whether it is still in play.
static void select_value_slot(void *userData, int index)
{
    Studio *pStudio = (Studio *)userData;
    const StudioDressing *dressing = &pStudio->dressing;
    const int slot = pStudio->valueOrder[index];

    scene_value_window(dressing->valueCell[slot]);

    const color_t color = dressing->valueTaken[slot]
                              ? valueColorTaken
                              : ((slot < STUDIO_VALUE_PER_BOARD) ? valueColorLow : valueColorHigh);

    // Only where it actually changes. The matrices were written in colour order
    // by studio_place_values for exactly this -- though not for the reason it
    // was written for: a primitive colour does not cost a pipeline sync, and
    // scene_prim_color says why. What it does cost is a command in the queue
    // and a register write, so three of them a frame is still better than
    // twenty-six, and the ordering costs nothing to keep.
    if (index == 0 || color_to_packed32(color) != color_to_packed32(pStudio->lastValueColor))
    {
        pStudio->lastValueColor = color;
        scene_prim_color(color);
    }
}

static void draw_model(Studio *pStudio, StudioModelId model)
{
    scene_model_draw_all(&pStudio->models[model], &pStudio->placements[model]);
}

// The same, but skipped when the profiler has that part of the set switched
// off. Every upload costs a console reset, so the only practical way to ask
// "what do the twenty-six cases cost" on hardware is to ask the running ROM.
// See src/perf.h.
static void draw_part(Studio *pStudio, StudioModelId model, PerfPart part)
{
    if (!perf_part_enabled(part)) return;
    draw_model(pStudio, model);
}

// The room. Where it is drawn and what it does to the depth buffer is the
// whole point; see the note at the end of studio_draw.
static void studio_draw_shell(Studio *pStudio)
{
    const bool last = perf_part_enabled(PerfPart_ShellLast);
    const bool depth = perf_part_enabled(PerfPart_ShellZ);

    // Drawn last it must test and must not write. Drawn first it must do both,
    // because the set behind it -- the banker's corner -- depends on the wall
    // having claimed those pixels. The profiler can also take depth away
    // entirely, which draws the corner through the wall and is how the traffic
    // was priced in the first place.
    if (last) scene_set_depth(true, false);
    else if (!depth) scene_set_depth(false, false);

    draw_part(pStudio, StudioModel_Studio, PerfPart_Set);

    if (last || !depth) scene_set_depth(true, true);
}

// The groups studio_draw puts on screen, so that the order they go in can be a
// list rather than a hundred lines repeated twice.
static void draw_boards(Studio *pStudio)
{
    draw_part(pStudio, StudioModel_ValueBoard, PerfPart_Boards);
    if (perf_part_enabled(PerfPart_Values))
    {
        scene_model_draw_all_custom(&pStudio->models[StudioModel_ValueSlot],
                                    &pStudio->placements[StudioModel_ValueSlot],
                                    select_value_slot, pStudio);
    }
}

static void draw_cases(Studio *pStudio)
{
    draw_part(pStudio, StudioModel_CaseClosed, PerfPart_Cases);
    draw_part(pStudio, StudioModel_CaseReveal, PerfPart_Reveal);
    if (perf_part_enabled(PerfPart_Numbers))
    {
        scene_model_draw_all_custom(&pStudio->models[StudioModel_CaseNumber],
                                    &pStudio->placements[StudioModel_CaseNumber],
                                    select_case_number, pStudio);
    }
}

static void draw_props(Studio *pStudio)
{
    draw_part(pStudio, StudioModel_Table, PerfPart_Props);
    draw_part(pStudio, StudioModel_CaseOpen, PerfPart_Props);
    draw_part(pStudio, StudioModel_Phone, PerfPart_Props);
    if (perf_part_enabled(PerfPart_Props))
    {
        scene_model_draw_all_custom(&pStudio->models[StudioModel_Button],
                                    &pStudio->placements[StudioModel_Button],
                                    select_button_label, NULL);
    }

    // The cash stacks and the joke items are dressing on the menu table and
    // the prize coming out of a case during a reveal, so they answer to both
    // switches -- the reveal one is the interesting half, because it is the
    // only part of the set that is on screen for a second at a time.
    if (!perf_part_enabled(PerfPart_Props) || !perf_part_enabled(PerfPart_Reveal)) return;

    draw_model(pStudio, StudioModel_CashSmall);
    draw_model(pStudio, StudioModel_CashMedium);
    draw_model(pStudio, StudioModel_CashLarge);
    draw_model(pStudio, StudioModel_TrashSpoon);
    draw_model(pStudio, StudioModel_TrashPencil);
    draw_model(pStudio, StudioModel_TrashDuck);
    draw_model(pStudio, StudioModel_TrashApple);
    draw_model(pStudio, StudioModel_TrashBanana);
}

static void draw_people(Studio *pStudio)
{
    draw_part(pStudio, StudioModel_Host, PerfPart_People);
    draw_part(pStudio, StudioModel_ShowModel, PerfPart_People);
    draw_part(pStudio, StudioModel_ShowModelFar, PerfPart_People);
    draw_part(pStudio, StudioModel_Banker, PerfPart_People);
}

void studio_draw(Studio *pStudio)
{
    if (!pStudio || !pStudio->ready) return;

    studio_place_everything(pStudio);

    // Order used not to be load-bearing -- everything is depth-tested and
    // nothing is blended -- and it is now, because a covered pixel is only
    // free if something has already claimed its depth. Nearest first is
    // therefore the cheap order and the one the game grew into, which put the
    // room first and the host last, is the expensive one.
    //
    // Two constraints survive the reordering. The banker's office has to be
    // drawn before the shell, because the wall covers it by being nearer
    // rather than by being drawn later. And the shell is last of everything;
    // see studio_draw_shell.
    if (!perf_part_enabled(PerfPart_ShellLast)) studio_draw_shell(pStudio);

    if (perf_part_enabled(PerfPart_FrontToBack))
    {
        draw_people(pStudio);
        draw_props(pStudio);
        draw_cases(pStudio);
        draw_boards(pStudio);
        draw_part(pStudio, StudioModel_BankerOffice, PerfPart_People);
    }
    else
    {
        draw_boards(pStudio);
        draw_part(pStudio, StudioModel_BankerOffice, PerfPart_People);
        draw_cases(pStudio);
        draw_props(pStudio);
        draw_people(pStudio);
    }

    // Last of the set proper, because it is the only cutout that overlaps other
    // geometry: with no depth sorting on the RDP, drawing it after everything
    // it stands in front of is what keeps its transparent corners transparent.
    draw_part(pStudio, StudioModel_PopBurst, PerfPart_Reveal);

    // And then the room, behind all of it.
    //
    // The shell is eight triangles and the most expensive thing in the game,
    // because it covers nine tenths of the screen. Drawn first it paid twice:
    // every one of those pixels wrote two bytes of colour that something else
    // was about to write again, and two bytes of depth that nothing ever read
    // -- nothing in this game is behind the room. Drawn last, depth-tested and
    // not depth-writing, the set rejects it wherever the set is, and the depth
    // writes are gone entirely.
    //
    // The one thing that *is* behind the shell is the banker's corner, and it
    // still works: the office writes depth, the wall drawn afterwards is
    // nearer and passes over it, and through the window -- where there is no
    // wall geometry at all -- the office survives. That is why the office is
    // drawn early above rather than moved down here with everything else.
    if (perf_part_enabled(PerfPart_ShellLast)) studio_draw_shell(pStudio);
}
