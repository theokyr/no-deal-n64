#include "screen_settings.h"
#include "../game.h"
#include "../audio/sound.h"
#include "../screens/screen.h"
#include <rdpq.h>
#include "../fonts.h"

// The rows of the settings list. Volume and mute belong here too and are not
// built yet; see docs/v2-audio.md milestone A6.
enum
{
    SettingRow_Video = 0,
    SettingRow_Count
};

bool screen_settings_pal60_available(void)
{
    return get_tv_type() == TV_PAL;
}

// Applied rather than remembered: there is no EEPROM or controller pak support
// anywhere in this game, so the choice lasts until the console is turned off.
static void apply_video_mode(bool pal60)
{
    if (!screen_settings_pal60_available()) return;
    vi_set_timing_preset(pal60 ? &VI_TIMING_PAL60 : &VI_TIMING_PAL);
    debugf("settings: video mode %s, %.2f Hz\n",
           pal60 ? "PAL60" : "PAL", vi_get_refresh_rate());
}

ScreenSettingsState *screen_settings_create()
{
    ScreenSettingsState *screen = (ScreenSettingsState *)malloc(sizeof(*screen));
    if (screen == NULL) return NULL;

    screen->cursorPosition = 0;
    screen->cursorPositionMin = 0;
    screen->cursorPositionMax = SettingRow_Count - 1;
    // Read back what the VI is actually doing rather than assuming, so leaving
    // the screen and returning shows the truth.
    screen->pal60 = screen_settings_pal60_available() && vi_get_refresh_rate() > 55.0f;
    return screen;
}

void screen_settings_init(ScreenSettingsState *pScreenState)
{
    (void)pScreenState;
}

void screen_settings_destroy(ScreenSettingsState *pScreenState)
{
    free(pScreenState);
}

void screen_settings_update(ScreenSettingsState *pScreenState)
{
    (void)pScreenState;
}

void screen_settings_draw(ScreenSettingsState *pScreenState)
{
    if (pScreenState == NULL) return;

    rdpq_text_printf(NULL, FONT_SIZE_H1, 20, 44, "^00SETTINGS");

    const int y = 80;
    const bool selected = pScreenState->cursorPosition == SettingRow_Video;
    if (selected) rdpq_text_printf(NULL, FONT_SIZE_BODY, 20, y, "^01->");

    if (!screen_settings_pal60_available())
    {
        // Saying why it is unavailable is worth four words: otherwise a missing
        // row on one console and not another reads as a bug.
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 44, y, "^02Video      60 Hz (NTSC console)");
    }
    else
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 44, y, "^00Video      %s",
                         pScreenState->pal60 ? "PAL60 (60 Hz)" : "PAL (50 Hz)");
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 44, y + 18,
                         "^02PAL60 runs the game at its intended speed.");
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 44, y + 30,
                         "^02Most CRTs accept it; some upscalers do not.");
    }

    rdpq_text_printf(NULL, FONT_SIZE_SMALL, 20, 226, "^00B  BACK      A  CHANGE");
}

void screen_settings_input(ScreenSettingsState *pScreenState, struct controller_data keys)
{
    if (pScreenState == NULL) return;

    if (keys.c[0].B)
    {
        sound_play_at(SoundFx_Thunk, 1.0f, 0.9f);
        game_change_screen(ScreenMenu);
        return;
    }

    if (keys.c[0].up && pScreenState->cursorPosition > pScreenState->cursorPositionMin)
    {
        pScreenState->cursorPosition--;
    }
    if (keys.c[0].down && pScreenState->cursorPosition < pScreenState->cursorPositionMax)
    {
        pScreenState->cursorPosition++;
    }

    if (keys.c[0].A && pScreenState->cursorPosition == SettingRow_Video
        && screen_settings_pal60_available())
    {
        pScreenState->pal60 = !pScreenState->pal60;
        apply_video_mode(pScreenState->pal60);
    }
}
