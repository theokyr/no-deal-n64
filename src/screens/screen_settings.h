#ifndef SCREEN_SETTINGS_H
#define SCREEN_SETTINGS_H
#include <stdbool.h>
#include <stdlib.h>
#include <libdragon.h>

#include "../video.h"

typedef struct
{
    int cursorPosition;
    int cursorPositionMin;
    int cursorPositionMax;

    // PAL consoles run the whole game a fifth slower, because every beat in it
    // is counted in frames. PAL60 asks the VI for a 60 Hz signal with PAL
    // timings and gets that back. It is off by default and has to stay that
    // way: libdragon is explicit that it is a non-standard extension, and while
    // CRTs generally accept it, upscalers and capture devices often do not --
    // so defaulting it on would make the game unbootable on somebody's setup
    // for the sake of a refresh rate.
    bool pal60;

    // 4:3, or one of the two ways a machine with a 4:3 signal can show 16:9.
    // Applied rather than saved, like everything else on this screen.
    VideoAspect aspect;

    // The RDP's coverage antialiasing. Off by default because most of what it
    // computes is thrown away before it reaches the screen -- see
    // scene_set_antialias -- but it is a row rather than a decision, because
    // the difference it does make is on a television and not in a measurement.
    bool smoothing;

    // Whole steps rather than floats, because the row is drawn as a bar and a
    // bar has a number of segments. The sound layer holds the real values.
    int music;
    int effects;
} ScreenSettingsState;

// Whether this console can offer PAL60 at all. False on NTSC hardware, where
// the setting would be meaningless, and on emulators reporting NTSC.
bool screen_settings_pal60_available(void);

ScreenSettingsState *screen_settings_create();
void screen_settings_init(ScreenSettingsState *pScreenState);
void screen_settings_destroy(ScreenSettingsState *pScreenState);
void screen_settings_update(ScreenSettingsState *pScreenState);
void screen_settings_draw(ScreenSettingsState *pScreenState);
void screen_settings_input(ScreenSettingsState *pScreenState, struct controller_data keys);
#endif
