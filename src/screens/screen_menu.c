#include "screen_menu.h"
#include "../game.h"
#include <rdpq.h>      // Include RDPQ
#include "../fonts.h" // Include font definitions

sprite_t *ferentinos;

// Define font ID (assuming it's 1 as set in game.c)
// #define FONT_PACIFICO 1 // Removed, using fonts.h

ScreenMenuState *screen_menu_create()
{
    ScreenMenuState *screen = (ScreenMenuState *)malloc(sizeof(*screen));
    if (!screen) return NULL;

    screen->cursorPosition = 0;
    screen->cursorPositionMin = 0;
    screen->cursorPositionMax = 2;
    screen->hostLoaded = false;
    screen->hostSpin = 0.0f;
    return screen;
}

void screen_menu_init(ScreenMenuState *pScreenState)
{
    ferentinos = sprite_load("rom://ferentinos.sprite");

    if (pScreenState)
    {
        pScreenState->hostLoaded = scene_model_load(&pScreenState->host,
                                                    "rom:/host.t3dm",
                                                    "rom:/host.sprite");
        if (!pScreenState->hostLoaded)
        {
            debugf("menu: host model unavailable, continuing without it\n");
        }
    }
}

void screen_menu_destroy(ScreenMenuState *pScreenState)
{
    if (pScreenState)
    {
        if (pScreenState->hostLoaded) scene_model_free(&pScreenState->host);
        free(pScreenState);
    }

    if (ferentinos) {
        sprite_free(ferentinos);
        ferentinos = NULL;
    }
}

void screen_menu_update(ScreenMenuState *pScreenState)
{
    if (!pScreenState) return;

    // Slow idle turn, so the model reads as 3D at a glance.
    pScreenState->hostSpin += 0.01f;
    if (pScreenState->hostSpin > T3D_PI * 2.0f) pScreenState->hostSpin -= T3D_PI * 2.0f;
}

// The 3D pass. Runs before the 2D menu is drawn over the top, and is what
// clears the framebuffer.
void screen_menu_draw_3d(ScreenMenuState *pScreenState)
{
    // Framed so the character occupies the left of a 320x240 screen, leaving
    // the right two thirds for the menu text. Offsetting eye and target by the
    // same amount on x pushes the subject left without rotating the model away
    // from us. The distances are in scene units, where the host is 115 tall --
    // see SCENE_UNITS_PER_BLENDER_UNIT.
    const fm_vec3_t eye = {{40.0f, 62.0f, 170.0f}};
    const fm_vec3_t target = {{40.0f, 58.0f, 0.0f}};
    scene_camera_look_at(&eye, &target, 55.0f);

    scene_frame_begin(RGBA32(12, 14, 34, 0xFF));

    if (pScreenState && pScreenState->hostLoaded)
    {
        scene_model_draw(&pScreenState->host,
                         (float[3]){0.0f, 0.0f, 0.0f},
                         (float[3]){0.0f, pScreenState->hostSpin, 0.0f},
                         1.0f);
    }
}

void screen_menu_draw(ScreenMenuState *pScreenState)
{
    // Screen is cleared by rdpq_attach_clear in main loop
    // graphics_fill_screen(disp, 0x00000000);

    // Assuming standard RDPQ mode is set in game_draw

    /* Display sprite using RDPQ */
    if (ferentinos) {
        rdpq_sprite_blit(ferentinos, 125, 30, NULL);
    }

    // Text color is handled by font style (set in game_init)
    // graphics_set_color(0xFFFFFF, 0x00000000);

    /* Draw text using RDPQ */
    rdpq_text_printf(NULL, FONT_SIZE_H1, 130, 100, "^00NO DEAL");
    rdpq_text_printf(NULL, FONT_SIZE_BODY, 40, 120, "^00Start Game");
    rdpq_text_printf(NULL, FONT_SIZE_BODY, 40, 140, "^00High Scores");
    rdpq_text_printf(NULL, FONT_SIZE_BODY, 40, 160, "^00Settings");

    /* Draw cursor using RDPQ */
    if (pScreenState != NULL)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 20, 120 + (20 * pScreenState->cursorPosition), "^00->");
    }
}

void screen_menu_onCheckPressedUp(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].up)
    {
        if (pScreenState->cursorPosition <= pScreenState->cursorPositionMin)
        {
            pScreenState->cursorPosition = pScreenState->cursorPositionMax; // jump to bottom
            return;
        }
        pScreenState->cursorPosition--;
    }
}

void screen_menu_onCheckPressedDown(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].down)
    {
        if (pScreenState->cursorPosition >= pScreenState->cursorPositionMax)
        {
            pScreenState->cursorPosition = pScreenState->cursorPositionMin; // return to start
            return;
        }
        pScreenState->cursorPosition++;
    }
}

void screen_menu_onCheckPressedA(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].A)
    {
        switch (pScreenState->cursorPosition)
        {
        case 0:
            game_change_screen(ScreenPlaying);
            break;
        case 1:
            game_change_screen(ScreenHighScores);
            break;
        case 2:
            game_change_screen(ScreenSettings);
            break;
        default:
            break;
        }
    }
}

void screen_menu_input(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (pScreenState == NULL)
    {
        return;
    }

    screen_menu_onCheckPressedUp(pScreenState, keys);
    screen_menu_onCheckPressedDown(pScreenState, keys);
    screen_menu_onCheckPressedA(pScreenState, keys);
}
