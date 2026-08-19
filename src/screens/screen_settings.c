#include "screen_settings.h"
#include "../game.h"
#include "../audio/sound.h"
#include "../screens/screen.h"
#include <rdpq.h>
#include "../fonts.h"
#include "../rendering.h"

// The rows of the settings list. Volume and mute belong here too and are not
// built yet; see docs/v2-audio.md milestone A6.
enum
{
    SettingRow_Music = 0,
    SettingRow_Effects,
    SettingRow_Video,
    SettingRow_Count
};

// Ten steps. Fewer and the quiet end is unusable; more and holding left to
// mute takes longer than reaching for the television.
#define VOLUME_STEPS 10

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
    screen->music = (int)(sound_music_volume() * VOLUME_STEPS + 0.5f);
    screen->effects = (int)(sound_effects_volume() * VOLUME_STEPS + 0.5f);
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

    const int top = 78;
    // The same trick the playing screen uses for its board and caption: a flat
    // panel behind the words, because the set is dark but not evenly dark, and
    // a row of text over a lit wall is unreadable exactly where it matters.
    rdpq_set_mode_fill(RGBA32(10, 12, 28, 0xFF));
    rdpq_fill_rectangle(12, top - 14, SCREEN_WIDTH - 12,
                        top + SettingRow_Count * 22 + 30);
    rdpq_set_mode_standard();
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(1);

    const int spacing = 22;

    for (int row = 0; row < SettingRow_Count; ++row)
    {
        const int y = top + row * spacing;
        if (pScreenState->cursorPosition == row)
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, 20, y, "^01->");
        }

        if (row == SettingRow_Video)
        {
            if (!screen_settings_pal60_available())
            {
                // Saying why it is unavailable is worth four words: otherwise a
                // row missing on one console and not another reads as a bug.
                rdpq_text_printf(NULL, FONT_SIZE_BODY, 44, y,
                                 "^02Video     60 Hz (NTSC console)");
            }
            else
            {
                rdpq_text_printf(NULL, FONT_SIZE_BODY, 44, y, "^00Video     %s",
                                 pScreenState->pal60 ? "PAL60 (60 Hz)" : "PAL (50 Hz)");
            }
            continue;
        }

        // A bar rather than a number, because a number invites reading and a
        // volume is judged by ear.
        const int value = (row == SettingRow_Music) ? pScreenState->music
                                                    : pScreenState->effects;
        char bar[VOLUME_STEPS + 1];
        for (int i = 0; i < VOLUME_STEPS; ++i) bar[i] = (i < value) ? '|' : '.';
        bar[VOLUME_STEPS] = '\0';
        rdpq_text_printf(NULL, FONT_SIZE_BODY, 44, y, "^00%-9s %s%s",
                         (row == SettingRow_Music) ? "Music" : "Effects",
                         bar, value == 0 ? "  MUTE" : "");
    }

    if (screen_settings_pal60_available())
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 44, top + SettingRow_Count * spacing + 4,
                         "^02PAL60 runs the game at its intended speed.");
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 44, top + SettingRow_Count * spacing + 16,
                         "^02Most CRTs accept it; some upscalers do not.");
    }

    rdpq_text_printf(NULL, FONT_SIZE_SMALL, 20, 226,
                     "^00B  BACK     LEFT/RIGHT  ADJUST     A  TOGGLE");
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

    const int step = (keys.c[0].right ? 1 : 0) - (keys.c[0].left ? 1 : 0);

    switch (pScreenState->cursorPosition)
    {
    case SettingRow_Music:
    case SettingRow_Effects:
    {
        int *value = (pScreenState->cursorPosition == SettingRow_Music)
                         ? &pScreenState->music
                         : &pScreenState->effects;
        // A toggles between silent and full, which is what somebody reaching
        // for this in a hurry actually wants.
        if (keys.c[0].A) *value = (*value > 0) ? 0 : VOLUME_STEPS;
        else if (step) *value += step;

        if (*value < 0) *value = 0;
        if (*value > VOLUME_STEPS) *value = VOLUME_STEPS;

        sound_set_volume((float)pScreenState->music / VOLUME_STEPS,
                         (float)pScreenState->effects / VOLUME_STEPS);
        // The cursor tick is itself an effect, so changing the effects level
        // demonstrates the level you just chose.
        if (keys.c[0].A || step) sound_play(SoundFx_Tick);
        break;
    }
    case SettingRow_Video:
        if ((keys.c[0].A || step) && screen_settings_pal60_available())
        {
            pScreenState->pal60 = !pScreenState->pal60;
            apply_video_mode(pScreenState->pal60);
            sound_play(SoundFx_Blip);
        }
        break;
    default:
        break;
    }
}
