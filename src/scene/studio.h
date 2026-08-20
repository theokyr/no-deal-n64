#ifndef STUDIO_H
#define STUDIO_H

#include <stdbool.h>

#include "scene.h"

// The television studio: every 3D asset in the game, loaded once and placed
// once.
//
// It exists so that the set is described in one place rather than per screen.
// The screens differ only in where the camera is (docs/v2-presentation.md
// section 5 lists six cameras over one set), so a screen that wants 3D calls
// studio_init once, moves the camera, and draws.
//
// Nothing here knows anything about the rules. The set is dressed identically
// whether a game is in progress or not; only the camera and, later, which
// cases are still closed will depend on game state.

// The six cameras of docs/v2-presentation.md section 5, over one set. A screen
// picks a view; the studio owns where that view's camera is and how it moves.
typedef enum
{
    StudioView_Menu,       // C6: slow orbit across the front of the set
    StudioView_WideGrid,   // C1: the 26 cases, the value boards and the table
    StudioView_CaseReveal, // C2: in on the case being opened
    StudioView_OfferTable, // C3: table, phone, buttons, host
    StudioView_Banker,     // C4: the cutaway, with a scripted move
    StudioView_PlayerCase, // C5: the player's own case, and the result
    StudioView_Count
} StudioView;

typedef enum
{
    StudioModel_Studio,
    StudioModel_ValueBoard,
    StudioModel_ValueSlot,
    StudioModel_CaseClosed,
    StudioModel_CaseOpen,
    StudioModel_CaseReveal,
    StudioModel_CaseNumber,
    StudioModel_PopBurst,
    StudioModel_Table,
    StudioModel_Phone,
    StudioModel_Button,
    StudioModel_Host,
    StudioModel_ShowModel,
    StudioModel_ShowModelFar,
    StudioModel_Banker,
    StudioModel_BankerOffice,
    StudioModel_CashSmall,
    StudioModel_CashMedium,
    StudioModel_CashLarge,
    StudioModel_TrashDuck,
    StudioModel_TrashApple,
    StudioModel_TrashBanana,
    StudioModel_TrashSpoon,
    StudioModel_TrashPencil,
    StudioModel_Count
} StudioModelId;

// The 26 briefcases. Their placements are generated rather than listed.
#define STUDIO_CASE_COUNT 26

// One more matrix than there are cases: the one the player keeps leaves the
// grid for the offer table, and is drawn from the slot past the end.
#define STUDIO_CASE_SLOTS (STUDIO_CASE_COUNT + 1)

// The value ladder: one entry per box, split evenly between the two boards.
// Entry 0 is the junk entry and the rest are money, ascending, which puts the
// cheap half of the board on the left and the big money on the right.
#define STUDIO_VALUE_SLOTS 26
#define STUDIO_VALUE_PER_BOARD (STUDIO_VALUE_SLOTS / 2)
#define STUDIO_PLAYER_CASE_SLOT STUDIO_CASE_COUNT

// What comes out of a case. The rules deal money or a joke item; this is the
// prop that stands for it, chosen by the screen so that nothing under
// src/scene/ has to know what a prize value is.
typedef enum
{
    StudioPrize_None,
    StudioPrize_CashSmall,
    StudioPrize_CashMedium,
    StudioPrize_CashLarge,
    StudioPrize_TrashDuck,
    StudioPrize_TrashApple,
    StudioPrize_TrashBanana,
    StudioPrize_TrashSpoon,
    StudioPrize_TrashPencil,
    StudioPrize_Count
} StudioPrize;

// What the host is doing. Three poses, hard-switched: the plan in
// docs/v2-presentation.md section 7 was a handful per character, and it is the
// cheapest thing that still reads as a person on a CRT.
typedef enum
{
    StudioHostPose_Idle,
    StudioHostPose_Present, // an offer is on the table
    StudioHostPose_Clap     // a result
} StudioHostPose;

// What the set is dressed to show. This is the whole interface between the
// rules and the set: the screen fills one in from a NoDealGame every frame, and
// nothing under src/scene/ includes src/logic/. It is a plain value with no
// pointers, so it can be assigned and compared like any other.
typedef struct
{
    // Which grid slots still hold a case. A slot empties when its case is
    // opened, or when the player keeps it -- a kept case moves to the table
    // rather than staying in the wall.
    bool caseInGrid[STUDIO_CASE_COUNT];

    // The slot under the cursor, which leans out of the grid. -1 for none.
    int highlightedCase;

    // The slot whose case the player kept, drawn on the offer table instead of
    // in the grid. -1 until they choose.
    int playerCase;

    // Which button is held down, as an offset rather than a pose: both button
    // copies share one skeleton, so a bone animation cannot press one and
    // leave the other alone. 0 is DEAL, 1 is NO DEAL, -1 is neither.
    int pressedButton;

    // The value ladder, in board order. `valueCell` is which amount an entry
    // shows -- an index into the atlas, so several entries can show the junk
    // cell -- and `valueTaken` is whether that amount has already come out of
    // a case, which dims it.
    unsigned char valueCell[STUDIO_VALUE_SLOTS];
    bool valueTaken[STUDIO_VALUE_SLOTS];

    // The phone only rings when the banker is actually calling.
    bool phoneRinging;

    // The case being opened, and how far through the beat it is. Progress runs
    // 0 to 1 and drives the lid, the prize rising out and the flash behind it;
    // the screen owns the clock so that skipping the beat skips the whole
    // choreography rather than leaving half of it on screen.
    // STUDIO_PLAYER_CASE_SLOT opens the case on the table instead of one in
    // the grid, which is how the game ends.
    int revealCase; // -1 when nothing is opening
    StudioPrize revealPrize;
    float revealProgress;

    StudioHostPose hostPose;
} StudioDressing;

// A camera placement. Positions are in metres, the units the .blend files are
// authored in; the studio converts once on the way into the matrix.
typedef struct
{
    float eye[3];
    float target[3];
    float fov; // degrees
} StudioShot;

// How long a cut takes, in frames. Short on purpose: the design called for hard
// cuts, and a blend this quick reads as a cut with the jarring edge taken off
// rather than as a camera move. Anything slower makes the game feel like it is
// waiting for the camera.
#define STUDIO_CUT_FRAMES 12

typedef struct
{
    SceneModel models[StudioModel_Count];
    SceneInstances placements[StudioModel_Count];

    // Every animation currently running. One per rigged model, because the
    // pose lives in the model's skeleton and is therefore shared by all of its
    // copies -- both value boards' worth of show models breathe in time, which
    // at fifty pixels tall nobody will ever notice.
    SceneAnim hostIdle;
    SceneAnim showModelIdle;
    SceneAnim showModelFarIdle;
    SceneAnim phoneRing;
    SceneAnim bankerIdle;
    SceneAnim caseOpen;

    // --- Camera -------------------------------------------------------------
    StudioView view;

    // Which of the menu's framings is live, and how long it has been. The menu
    // is one StudioView and several shots: a single slow orbit is a screensaver
    // by the third time a player sees it, and the set has more in it than one
    // camera can hold. Changing the framing goes through the same cut the views
    // do, so it blends rather than jumps.
    int menuShot;
    int menuShotFrames;
    // Where the camera was when the current cut started, and how far through
    // that cut we are. The destination is not stored: it is recomputed every
    // frame, so a view that moves under its own steam (the menu orbit, the
    // banker dolly) keeps moving while the cut to it is still resolving.
    StudioShot cutFrom;
    // The lighting the outgoing shot was under, blended over the same twelve
    // frames as the camera. Without it a cut to the banker's corner changes the
    // colour of the whole room in one frame, which reads as a fault rather than
    // as a change of scene.
    SceneLighting cutFromLight;
    int cutFrame;

    // The shot actually applied this frame, after the blend and the drift.
    // Billboards need the eye position to turn towards it.
    StudioShot appliedShot;

    // Frames since this view was entered. Views that play a scripted move read
    // it; it is also what makes two visits to the same camera look the same.
    int viewFrames;

    // Which case StudioView_CaseReveal looks at, and which one is being lifted
    // out of the grid. -1 for none.
    int focusCase;

    // Which case is currently mid-open, so the lid animation is rewound once
    // per reveal rather than every frame of it.
    int openingCase;

    // Which case number each drawn case matrix belongs to. The grid's matrices
    // are packed so that only cases still in the game are drawn, so the Nth
    // matrix is not the Nth case, and the number callback would otherwise have
    // no way to tell what to put on it.
    int caseNumber[STUDIO_CASE_SLOTS];

    // Which ladder entry each drawn value matrix belongs to. Same idea as
    // caseNumber and for a different reason: the entries are written in the
    // order their *colour* changes rather than in board order, so that the
    // twenty-six primitive-colour changes the callback used to make are three.
    // Each of those carried a pipeline sync, which drains the RDP.
    unsigned char valueOrder[STUDIO_VALUE_SLOTS];
    color_t lastValueColor;

    // Which of the two heavy skeletons is recalculated this frame. Both are
    // thirty-one bones of matrix arithmetic and neither is doing anything a
    // person can see at sixty updates a second, so they take turns.
    int animPhase;

    // Advances every frame; drives every camera's idle drift.
    float orbit;

    // How far the offer camera is pushed in on the telephone, 0 to 1. It is a
    // ramp rather than a flag because the beat is skippable: the phone stops
    // ringing the instant a player presses A, and a framing that switched on
    // the same frame would be a jump cut inside one shot. Eased over the same
    // twelve frames a real cut takes.
    float phoneShot;

    StudioDressing dressing;
    bool ready;
} Studio;

// Loads every model and places it. Returns false if nothing at all could be
// loaded; a single missing asset is survivable and is logged instead, so that
// a half-finished art pass still boots.
bool studio_init(Studio *pStudio);
void studio_free(Studio *pStudio);

// Advances animations and the orbit. Call once per frame from a screen update.
void studio_update(Studio *pStudio);

// Dresses the set from game state. Safe to call every frame; the studio reads
// it during placement rather than reacting to it, so there is no event to miss
// and no order to get wrong.
void studio_set_dressing(Studio *pStudio, const StudioDressing *dressing);

// The dressing a set with no game in progress wears: every case in the grid,
// nothing highlighted, nothing kept, no phone. This is the menu.
void studio_dressing_default(StudioDressing *out);

// Chooses which camera is live. Setting the view it already has does nothing,
// so a screen can call this unconditionally every frame. Changing it starts a
// cut, which studio_update eases over STUDIO_CUT_FRAMES.
void studio_camera_set(Studio *pStudio, StudioView view);

// Aims StudioView_CaseReveal at a grid slot. -1 for none.
void studio_focus_case(Studio *pStudio, int slot);

// World position of a case in the grid, for hanging 2D text on it via
// scene_project. Returns false for an out-of-range slot.
bool studio_case_anchor(const Studio *pStudio, int slot, fm_vec3_t *out);

// Draws the set as the live camera sees it: every placement carries a mask of
// the views it appears in, so the banker cutaway does not pay for 26 cases and
// the wide shot does not pay for the props on the table.
void studio_draw(Studio *pStudio);

#endif // STUDIO_H
