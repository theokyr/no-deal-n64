#include "screen_settings.h"
#include "../game.h"
#include "../audio/sound.h"
#include "../screens/screen.h"
#include <rdpq.h>
#include "../fonts.h"
#include "../rendering.h"
#include "../scene/scene.h"
#include "../ui/panel.h"
#include "../ui/prompt.h"

// The rows of the settings list. Volume and mute belong here too and are not
// built yet; see docs/v2-audio.md milestone A6.
enum
{
    SettingRow_Music = 0,
    SettingRow_Effects,
    SettingRow_Widescreen,
    SettingRow_Smoothing,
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
    screen->aspect = video_aspect();
    screen->smoothing = scene_antialias();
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

    // The list is laid out from the space it has rather than from numbers
    // written down for a 240-line frame: in a widescreen mode there are sixty
    // fewer lines, and the first version of this simply drew the rows on top of
    // the prompt at the bottom.
    const bool tall = screen_height() >= SCREEN_HEIGHT;
    const int headingY = tall ? 44 : 32;
    const int listTop = headingY + 26;
    const int listBottom = screen_bottom_y(UI_PROMPT_BAR_HEIGHT + 8);

    // One row's worth of space past the last setting, for the help line.
    int spacing = (listBottom - listTop) / (SettingRow_Count + 1);
    if (spacing > 22) spacing = 22;
    if (spacing < 14) spacing = 14;

    const int top = listTop + spacing / 2;
    // Two columns inside the safe area: the name of the setting, and its
    // value. They used to be one printf with the value padded into place,
    // which is why "60 Hz (NTSC console)" ran off the side of a CRT -- a
    // format string cannot know where the right-hand edge is.
    const int labelX = SCREEN_SAFE_LEFT + 22;
    const int valueX = SCREEN_SAFE_LEFT + 108;
    // The same panel the playing screen reads its board and caption against,
    // and now through the same helper -- which is a fix, not tidying. This was
    // a hand-rolled rdpq_set_mode_fill, and fill mode is a different cycle type
    // that writes no depth whatever the Z bits say. The 2D pass runs *before*
    // the set and depends entirely on depth to stay on top, so this panel was
    // being painted over by whatever the camera was pointing at. ui_panel picks
    // the mode that suits the order in force.
    ui_panel_accent(12, headingY - 28, SCREEN_WIDTH - 12,
                    top + SettingRow_Count * spacing + spacing / 2);
    rdpq_text_printf(NULL, FONT_SIZE_H1, SCREEN_SAFE_LEFT, headingY, "^00SETTINGS");

    for (int row = 0; row < SettingRow_Count; ++row)
    {
        const int y = top + row * spacing;
        if (pScreenState->cursorPosition == row)
        {
            ui_panel_bar(SCREEN_SAFE_LEFT, y - 11, SCREEN_SAFE_LEFT + 3, y + 1);
        }

        if (row == SettingRow_Widescreen)
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, labelX, y, "^00Screen");
            rdpq_text_printf(NULL, FONT_SIZE_BODY, valueX, y, "^00%s",
                             video_aspect_name(pScreenState->aspect));
            continue;
        }

        if (row == SettingRow_Smoothing)
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, labelX, y, "^00Smoothing");
            rdpq_text_printf(NULL, FONT_SIZE_BODY, valueX, y, "^00%s",
                             pScreenState->smoothing ? "ON" : "OFF");
            continue;
        }

        if (row == SettingRow_Video)
        {
            rdpq_text_printf(NULL, FONT_SIZE_BODY, labelX, y, "%sVideo",
                             screen_settings_pal60_available() ? "^00" : "^02");
            // Saying why it is unavailable is worth two words: otherwise a row
            // that is dead on one console and not another reads as a bug.
            rdpq_text_printf(NULL, FONT_SIZE_BODY, valueX, y, "%s%s",
                             screen_settings_pal60_available() ? "^00" : "^02",
                             !screen_settings_pal60_available() ? "60 Hz (NTSC)"
                             : pScreenState->pal60 ? "PAL60 (60 Hz)"
                                                   : "PAL (50 Hz)");
            continue;
        }

        // A bar rather than a number, because a number invites reading and a
        // volume is judged by ear.
        const int value = (row == SettingRow_Music) ? pScreenState->music
                                                    : pScreenState->effects;
        char bar[VOLUME_STEPS + 1];
        for (int i = 0; i < VOLUME_STEPS; ++i) bar[i] = (i < value) ? '|' : '.';
        bar[VOLUME_STEPS] = '\0';
        rdpq_text_printf(NULL, FONT_SIZE_BODY, labelX, y, "^00%s",
                         (row == SettingRow_Music) ? "Music" : "Effects");
        rdpq_text_printf(NULL, FONT_SIZE_BODY, valueX, y, "^00%s%s",
                         bar, value == 0 ? " MUTE" : "");
    }

    // One line of help for whichever row the cursor is on, rather than a block
    // per setting: at eight pixels there is room for one, and the one worth
    // having is about the row being changed.
    const char *help = NULL;
    switch (pScreenState->cursorPosition)
    {
    case SettingRow_Widescreen:
        help = (pScreenState->aspect == VideoAspect_16x9Box)
                   ? "Black bars. Right on any TV."
                   : (pScreenState->aspect == VideoAspect_16x9)
                         ? "Set the TV to stretch or full."
                         : "16:9 widens the shot, not crops it.";
        break;
    case SettingRow_Smoothing:
        help = pScreenState->smoothing ? "Softer edges. Costs 15%% of the frame."
                                       : "Off buys back 15%% of the frame.";
        break;
    case SettingRow_Video:
        if (screen_settings_pal60_available())
        {
            help = pScreenState->pal60
                       ? "Some upscalers refuse PAL60."
                       : "PAL60 runs at the intended speed.";
        }
        break;
    default:
        break;
    }
    if (help)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, labelX,
                         top + SettingRow_Count * spacing + 2, "^02%s", help);
    }

    static const UiPrompt prompts[] = {
        {UiButton_Dpad, "ADJUST"},
        {UiButton_A, "TOGGLE"},
        {UiButton_B, "BACK"},
    };
    ui_prompt_bar();
    ui_prompt_row(SCREEN_SAFE_LEFT, screen_bottom_y(UI_PROMPT_BAR_BASELINE), prompts, 3);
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
    case SettingRow_Widescreen:
        if (keys.c[0].A || step)
        {
            // A single ordered list rather than a toggle plus a sub-option: the
            // three modes are three answers to "what am I looking at", and
            // stepping through them is how you find out which one your
            // television wants.
            const int direction = step ? step : 1;
            int next = (int)pScreenState->aspect + direction;
            if (next < 0) next = VideoAspect_Count - 1;
            if (next >= VideoAspect_Count) next = 0;
            pScreenState->aspect = (VideoAspect)next;
            video_set_aspect(pScreenState->aspect);
            sound_play(SoundFx_Blip);
        }
        break;

    case SettingRow_Smoothing:
        if (keys.c[0].A || step)
        {
            pScreenState->smoothing = !pScreenState->smoothing;
            scene_set_antialias(pScreenState->smoothing);
            sound_play(SoundFx_Blip);
        }
        break;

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
