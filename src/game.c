#include <libdragon.h> // Add missing include for RGBA32 etc.
#include <graphics.h>  // Include for color_t definition
#include <rdpq.h>      // Include RDPQ
#include <rdpq_font.h> // Include RDPQ Font
#include "game.h"
#include "autoplay.h"
#include "fonts.h"
#include "rendering.h"
#include "expansion.h"
#include "perf.h"
#include "video.h"
#include "scene/scene.h"
#include "audio/sound.h"
#include "screens/screen_settings.h"

State *state;
bool debug = false;

// Filled by the frame loop, read by the overlay below.
static bool usblogReady = false;

// An ordinary sprite, kept only so the profiler can draw one textured rectangle
// that has nothing to do with rdpq_font. See perf_hud_probe.
static sprite_t *probeSprite = NULL;
static sprite_t *probeSpriteCI4 = NULL;

void game_note_usblog(bool ok)
{
    usblogReady = ok;
}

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
    video_init();
    // Models are stored compressed by mkasset -c 2.
    asset_init_compression(2);
    dfs_init(DFS_DEFAULT_LOCATION);
    rdpq_init();
    video_update();
    perf_init();
    autoplay_init();
    scene_init();
    controller_init();
    timer_init();

    game_load_fonts();
    probeSprite = sprite_load("rom://cursor.sprite");
    probeSpriteCI4 = sprite_load("rom://case.sprite");

    // Before state_create, for the same reason studio_init runs there: the
    // instrument bank outlives every screen, and reloading it on a screen
    // change would throw away a few hundred kilobytes of streaming setup.
    expansion_report("boot");
    sound_init();
    // Studio tone, from boot until the console is switched off. A game show is
    // filmed in a room with people in it, and the silence between cues is the
    // thing that most gives away that this one is not.
    sound_loop(SoundLoop_Room, true);

    state = state_create();
    expansion_report("loaded");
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

State *game_state(void)
{
    return state;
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
    // Before anything places a camera: t3d takes its aspect ratio from the
    // viewport's size, so a mode change has to reach the renderer ahead of the
    // shot rather than at draw time.
    video_update();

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
    // One throwaway glyph, before the 3D pass has been given anything to do.
    //
    // A console found that the first glyph of a frame costs four milliseconds
    // and every glyph after it costs nothing -- the font's atlas block appears
    // to wait for an RDP that the CPU has by then run four milliseconds ahead
    // of. Paying it here, with the RDP's queue still empty, is the whole idea.
    // The clear at the start of the 3D pass wipes it, so it is never seen.
    if (perf_font_warmup())
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 2, 8, "^02.");
    }

    // 3D first: this also clears the framebuffer, so it runs for every screen
    // whether or not that screen has any models.
    perf_begin(PerfSeg_Draw3D);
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

    perf_end(PerfSeg_Draw3D);

    // Then the 2D pass, over the top.
    perf_begin(PerfSeg_Draw2D);
    scene_begin_2d();

    // The HUD is a switch of its own: it is a couple of dozen glyphs and two
    // filled rectangles, which sounds like nothing and is a texture load per
    // glyph. The overlay below is always drawn -- it is the thing holding the
    // switch -- so the number it reports is the screen's own 2D and not all of
    // the 2D on screen.
    if (perf_part_enabled(PerfPart_Hud))
    {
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
    }
    else
    {
        // One primitive in the corner, so that switching the HUD off does not
        // also switch off the cost of entering 2D -- and a choice of which
        // primitive, because those turn out to be different questions. See
        // perf_hud_probe.
        switch (perf_hud_probe())
        {
        case PerfProbe_Glyph:
            rdpq_text_printf(NULL, FONT_SIZE_SMALL, 2, screen_bottom_y(2), "^02.");
            break;
        case PerfProbe_GlyphTwo:
            rdpq_text_printf(NULL, FONT_SIZE_SMALL, 2, screen_bottom_y(2), "^02..");
            break;
        case PerfProbe_GlyphOther:
            rdpq_text_printf(NULL, FONT_SIZE_BODY, 2, screen_bottom_y(2), "^02.");
            break;
        case PerfProbe_Sprite:
            if (probeSprite)
            {
                rdpq_sprite_blit(probeSprite, 2, screen_bottom_y(10), NULL);
            }
            break;
        case PerfProbe_SpriteCI4:
            // A paletted sprite, so the RDP is asked to load a TLUT and switch
            // into TLUT mode -- which is what a monochrome font atlas does and
            // an RGBA sprite does not. If this costs what a glyph costs, the
            // font is innocent.
            if (probeSpriteCI4)
            {
                rdpq_sprite_blit(probeSpriteCI4, 2, screen_bottom_y(10), NULL);
            }
            break;
        case PerfProbe_Rect:
            rdpq_set_mode_fill(RGBA32(10, 12, 28, 0xFF));
            rdpq_fill_rectangle(0, screen_bottom_y(3), 2, screen_bottom_y(1));
            rdpq_set_mode_standard();
            rdpq_mode_zbuf(false, false);
            rdpq_mode_alphacompare(1);
            break;
        case PerfProbe_None:
        default:
            break;
        }
    }

    if (debug)
    {
        perf_overlay_draw();

        // What the sound layer is doing, under the profiler's own block. A
        // hardware run cannot otherwise tell you whether the cart is listening
        // or what the AI actually settled on, and both have sent someone after
        // the wrong bug here.
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 8, screen_bottom_y(16),
                         "^00%s  %dv  %d Hz  usb %s  %s  cam %d",
                         sound_available() ? "snd" : "SND OFF", SOUND_MUSIC_VOICES,
                         sound_available() ? audio_get_frequency() : 0,
                         usblogReady ? "ok" : "-",
                         screen_settings_pal60_available() ? "PAL" : "NTSC",
                         game_studio() ? (int)game_studio()->view : -1);
    }
    perf_end(PerfSeg_Draw2D);
}

void game_update_input()
{
    controller_scan();
    struct controller_data keys = get_keys_down();

    // L toggles the overlay, from any screen, because the screen you most want
    // it on is whichever one is misbehaving. It is the only button this game
    // does not otherwise use.
    if (keys.c[0].L)
    {
        debug = !debug;
        return;
    }

    // While the overlay is up it owns the D-pad and A. It is a developer tool
    // behind the one button the game does not otherwise use, and steering it
    // with the buttons the game is played with is what makes it usable in front
    // of a television rather than only in an emulator.
    if (debug)
    {
        perf_overlay_input(keys);
        return;
    }

    // The demonstration player, which presses what the current beat wants so
    // that a console session visits all six cameras without anybody holding a
    // controller. Off unless switched on, or built with AUTOPLAY=1.
    keys = autoplay_keys(keys);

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
