#include "screen_menu.h"
#include "../game.h"
#include "../audio/sound.h"
#include <rdpq.h>      // Include RDPQ
#include "../fonts.h" // Include font definitions
#include "../rendering.h"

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
    screen->inspectView = StudioView_Menu;
    return screen;
}

void screen_menu_init(ScreenMenuState *pScreenState)
{
    ferentinos = sprite_load("rom://ferentinos.sprite");
    (void)pScreenState; // the set is owned by State and is already loaded

    // Unconditional, because asking for the cue that is already playing does
    // nothing. That is what lets high scores and settings say nothing at all
    // and keep the theme running, while arriving from a finished game -- which
    // did change the cue -- replays the warmup that leads into it.
    sound_music(SoundMusic_Menu);
}

void screen_menu_destroy(ScreenMenuState *pScreenState)
{
    if (pScreenState)
    {
        free(pScreenState);
    }

    if (ferentinos) {
        sprite_free(ferentinos);
        ferentinos = NULL;
    }
}

void screen_menu_update(ScreenMenuState *pScreenState)
{
    Studio *studio = game_studio();
    if (!studio) return;

    // Reset the set. The studio outlives every screen, so without this the
    // menu inherits whatever the last game left it dressed as -- which after a
    // finished game is a board with no cases on it.
    StudioDressing dressing;
    studio_dressing_default(&dressing);
    studio_set_dressing(studio, &dressing);

    // The camera is chosen every frame rather than on the frame it changes, so
    // the studio decides whether that is a cut or a no-op.
    studio_camera_set(studio, pScreenState ? pScreenState->inspectView : StudioView_Menu);
    studio_update(studio);
}

// The 3D pass. Runs before the 2D menu is drawn over the top, and is what
// clears the framebuffer.
void screen_menu_draw_3d(ScreenMenuState *pScreenState)
{
    (void)pScreenState;

    scene_frame_begin(RGBA32(12, 14, 34, 0xFF));

    Studio *studio = game_studio();
    if (studio) studio_draw(studio);
}

void screen_menu_draw(ScreenMenuState *pScreenState)
{
    // Camera inspection hides the menu. Judging a framing through a title, a
    // face sprite and three lines of text over the middle of it is guesswork,
    // and the set is the thing being looked at.
    if (pScreenState && pScreenState->inspectView != StudioView_Menu)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 6, screen_bottom_y(8), "^02camera %d",
                         (int)pScreenState->inspectView);
        return;
    }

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
    rdpq_text_printf(NULL, FONT_SIZE_H1, 130, screen_middle_y(100), "^00NO DEAL");
    rdpq_text_printf(NULL, FONT_SIZE_BODY, 40, screen_middle_y(120), "^00Start Game");
    rdpq_text_printf(NULL, FONT_SIZE_BODY, 40, screen_middle_y(140), "^00High Scores");
    rdpq_text_printf(NULL, FONT_SIZE_BODY, 40, screen_middle_y(160), "^00Settings");

    /* Draw cursor using RDPQ */
    if (pScreenState != NULL)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 20,
                         screen_middle_y(120 + 20 * pScreenState->cursorPosition), "^00->");
    }
}

void screen_menu_onCheckPressedUp(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].up)
    {
        // A list cursor is pitched a little above the grid's, so the two menus
        // are distinguishable with your eyes shut. Same twenty-millisecond
        // sample; nothing else differs.
        sound_play_at(SoundFx_Tick, 1.14f, 0.85f);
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
        sound_play_at(SoundFx_Tick, 1.14f, 0.85f);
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
        sound_play(SoundFx_Blip);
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

// The C buttons walk the six cameras of docs/v2-presentation.md section 5.
//
// This is a set-inspection aid, not a game feature: every camera other than the
// menu orbit is otherwise only reachable by playing far enough into a game to
// trigger it, which makes framing one of them a ten-minute round trip. It lives
// on the menu because the menu is the one screen with no camera of its own to
// fight over.
static void screen_menu_onCheckInspectCamera(ScreenMenuState *pScreenState, struct controller_data keys)
{
    int view = pScreenState->inspectView;

    if (keys.c[0].C_right) view = (view + 1) % StudioView_Count;
    else if (keys.c[0].C_left) view = (view + StudioView_Count - 1) % StudioView_Count;
    else if (keys.c[0].C_down) view = StudioView_Menu;
    else return;

    pScreenState->inspectView = (StudioView)view;
    debugf("menu: camera %d\n", view);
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
    screen_menu_onCheckInspectCamera(pScreenState, keys);
}
