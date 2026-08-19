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
    StudioModel_CaseClosed,
    StudioModel_CaseOpen,
    StudioModel_CaseNumber,
    StudioModel_Table,
    StudioModel_Phone,
    StudioModel_Button,
    StudioModel_Host,
    StudioModel_ShowModel,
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
#define STUDIO_PLAYER_CASE_SLOT STUDIO_CASE_COUNT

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
    SceneAnim phoneRing;
    SceneAnim buttonPress;
    SceneAnim bankerIdle;

    // --- Camera -------------------------------------------------------------
    StudioView view;
    // Where the camera was when the current cut started, and how far through
    // that cut we are. The destination is not stored: it is recomputed every
    // frame, so a view that moves under its own steam (the menu orbit, the
    // banker dolly) keeps moving while the cut to it is still resolving.
    StudioShot cutFrom;
    int cutFrame;

    // Frames since this view was entered. Views that play a scripted move read
    // it; it is also what makes two visits to the same camera look the same.
    int viewFrames;

    // Which case StudioView_CaseReveal looks at, and which one is being lifted
    // out of the grid. -1 for none.
    int focusCase;

    // Which case number each drawn case matrix belongs to. The grid's matrices
    // are packed so that only cases still in the game are drawn, so the Nth
    // matrix is not the Nth case, and the number callback would otherwise have
    // no way to tell what to put on it.
    int caseNumber[STUDIO_CASE_SLOTS];

    // Advances every frame; drives every camera's idle drift.
    float orbit;
    bool ready;
} Studio;

// Loads every model and places it. Returns false if nothing at all could be
// loaded; a single missing asset is survivable and is logged instead, so that
// a half-finished art pass still boots.
bool studio_init(Studio *pStudio);
void studio_free(Studio *pStudio);

// Advances animations and the orbit. Call once per frame from a screen update.
void studio_update(Studio *pStudio);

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
