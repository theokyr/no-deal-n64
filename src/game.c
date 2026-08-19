#include <libdragon.h> // Add missing include for RGBA32 etc.
#include <graphics.h>  // Include for color_t definition
#include <rdpq.h>      // Include RDPQ
#include <rdpq_font.h> // Include RDPQ Font
#include "game.h"
#include "fonts.h"
#include "scene/scene.h"
#include "audio/sound.h"

State *state;
bool debug = false;

// The style palette, applied to every font so that "^02" means the same thing
// whichever face is drawing it. Styles are per-font in rdpq -- registering them
// on one font does not register them on another, which is why this loops.
static const color_t fontStyles[FONT_STYLE_COUNT] = {
    [FONT_STYLE_WHITE] = {0xFF, 0xFF, 0xFF, 0xFF},
    [FONT_STYLE_HIGHLIGHT] = {0xFF, 0xD4, 0x3A, 0xFF},
    [FONT_STYLE_DIM] = {0x78, 0x7E, 0x92, 0xFF},
    [FONT_STYLE_MONEY] = {0x7C, 0xE8, 0x8C, 0xFF},
};

static void game_register_font(int id, const char *path)
{
    rdpq_font_t *font = rdpq_font_load(path);
    if (!font)
    {
        // Not fatal: text drawn with an unregistered id is dropped rather than
        // crashing, so a missing font costs the words and not the run.
        debugf("game: failed to load font %s\n", path);
        return;
    }

    for (int style = 0; style < FONT_STYLE_COUNT; ++style)
    {
        rdpq_font_style(font, style, &(rdpq_fontstyle_t){.color = fontStyles[style]});
    }
    rdpq_text_register_font(id, font);
}

static void game_load_fonts(void)
{
    game_register_font(FONT_ID_DISPLAY, "rom://display.font64");
    game_register_font(FONT_ID_UI, "rom://ui.font64");
    game_register_font(FONT_ID_SMALL, "rom://small.font64");
}

void game_init()
{
    display_init(RESOLUTION_320x240, DEPTH_16_BPP, SCENE_FB_COUNT, GAMMA_NONE, ANTIALIAS_RESAMPLE);
    // Models are stored compressed by mkasset -c 2.
    asset_init_compression(2);
    dfs_init(DFS_DEFAULT_LOCATION);
    rdpq_init();
    scene_init();
    controller_init();
    timer_init();

    game_load_fonts();

    // Before state_create, for the same reason studio_init runs there: the
    // instrument bank outlives every screen, and reloading it on a screen
    // change would throw away a few hundred kilobytes of streaming setup.
    sound_init();

    state = state_create();
}

void game_change_screen(Screen pScreen)
{
    state_change_screen(state, pScreen);
}

Studio *game_studio(void)
{
    if (!state || !state->studioLoaded) return NULL;
    return &state->studio;
}

void game_studio_idle_update(void)
{
    Studio *studio = game_studio();
    if (!studio) return;

    StudioDressing dressing;
    studio_dressing_default(&dressing);
    studio_set_dressing(studio, &dressing);

    studio_camera_set(studio, StudioView_Menu);
    studio_update(studio);
}

void game_studio_idle_draw(void)
{
    scene_frame_begin(RGBA32(12, 14, 34, 0xFF));

    Studio *studio = game_studio();
    if (studio) studio_draw(studio);
}

void game_update()
{
    // The music state machine, which is where the menu warmup hands over to the
    // theme it leads into. Once a frame, before the screens, so a screen that
    // changes cue this frame is not competing with a handoff from the last one.
    sound_update();

    switch (state->currentScreen)
    {
    case ScreenMenu:
        screen_menu_update(state->screenMenuState);
        break;
    case ScreenPlaying:
        screen_playing_update(state->screenPlayingState);
        break;
    case ScreenHighScores:
        game_studio_idle_update();
        screen_high_scores_update(state->screenHighScoresState);
        break;
    case ScreenSettings:
        game_studio_idle_update();
        screen_settings_update(state->screenSettingsState);
        break;
    default:
        break;
    }
}

void game_draw()
{
    // 3D first: this also clears the framebuffer, so it runs for every screen
    // whether or not that screen has any models.
    switch (state->currentScreen)
    {
    case ScreenMenu:
        screen_menu_draw_3d(state->screenMenuState);
        break;
    case ScreenPlaying:
        screen_playing_draw_3d(state->screenPlayingState);
        break;
    default:
        // The set is behind every screen, not just the two that use it for
        // anything. It is already loaded and the camera is already placed, so
        // a menu over an empty black frame would be a choice rather than a
        // saving.
        game_studio_idle_draw();
        break;
    }

    // Then the 2D pass, over the top.
    scene_begin_2d();

    switch (state->currentScreen)
    {
    case ScreenMenu:
        screen_menu_draw(state->screenMenuState);
        break;
    case ScreenPlaying:
        screen_playing_draw(state->screenPlayingState);
        break;
    case ScreenHighScores:
        screen_high_scores_draw(state->screenHighScoresState);
        break;
    case ScreenSettings:
        screen_settings_draw(state->screenSettingsState);
        break;
    default:
        break;
    }

    if (debug)
    {
        // Use RDPQ for debug text, prepending font ID escape code ^10
        if (state != NULL)
        {
            rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 10, 10, "^00Init Game State...OK");
        }
        else
        {
            rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 10, 10, "^00Init Game State...ERR");
        }

        if (state->screenMenuState != NULL)
        {
            rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 10, 20, "^00Init ScreenMenuState...OK");
        }
        else
        {
            rdpq_text_printf(NULL, FONT_SIZE_DEBUG, 10, 20, "^00Init ScreenMenuState...ERR");
        }
    }
}

void game_update_input()
{
    controller_scan();
    struct controller_data keys = get_keys_down();
    switch (state->currentScreen)
    {
    case ScreenMenu:
        screen_menu_input(state->screenMenuState, keys);
        break;
    case ScreenPlaying:
        screen_playing_input(state->screenPlayingState, keys);
        break;
    case ScreenHighScores:
        screen_high_scores_input(state->screenHighScoresState, keys);
        break;
    case ScreenSettings:
        screen_settings_input(state->screenSettingsState, keys);
        break;
    default:
        break;
    }
}
