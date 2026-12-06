#ifndef SCREEN_MENU_H
#define SCREEN_MENU_H

#include <stdlib.h>
#include <libdragon.h>

#include "../scene/studio.h"

typedef struct
{
    int cursorPosition;
    int cursorPositionMin;
    int cursorPositionMax;

    // Which camera the C buttons are inspecting, or StudioView_Menu for the
    // normal orbit. The set is authored blind otherwise: every other camera is
    // only reachable by playing far enough into a game to trigger it.
    StudioView inspectView;
} ScreenMenuState;

ScreenMenuState *screen_menu_create();
void screen_menu_init(ScreenMenuState *pScreenState);
void screen_menu_destroy(ScreenMenuState *pScreenState);
void screen_menu_update(ScreenMenuState *pScreenState);
void screen_menu_draw(ScreenMenuState *pScreenState);
void screen_menu_draw_3d(ScreenMenuState *pScreenState);
void screen_menu_onCheckPressedUp(ScreenMenuState *pScreenState, struct controller_data keys);
void screen_menu_onCheckPressedDown(ScreenMenuState *pScreenState, struct controller_data keys);
void screen_menu_onCheckPressedA(ScreenMenuState *pScreenState, struct controller_data keys);
void screen_menu_input(ScreenMenuState *pScreenState, struct controller_data keys);

#endif
