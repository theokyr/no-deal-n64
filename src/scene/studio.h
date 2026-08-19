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

    // Advances every frame; drives the menu's slow camera orbit.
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

// Places the menu camera: a slow orbit across the front of the set, which is
// camera C6 in docs/v2-presentation.md.
void studio_camera_menu(const Studio *pStudio);

// Draws the whole set. Call after scene_frame_begin and before scene_begin_2d.
void studio_draw(Studio *pStudio);

#endif // STUDIO_H
