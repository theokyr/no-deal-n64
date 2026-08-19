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

    // The whole set, orbited slowly behind the menu. The menu is the only
    // screen showing the studio so far; see docs/v2-presentation.md for the
    // five other cameras that will look at this same geometry.
    Studio studio;
    bool studioLoaded;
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
