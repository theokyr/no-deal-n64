#include <stdio.h>
#include <libdragon.h>
#include <rdpq.h>
#include "game.h"
#include "scene/scene.h"
#include "audio/sound.h"

// How often the frame-rate report is printed, in frames. The 3D scene is the
// first thing in this game with a performance budget worth arguing about, and
// docs/v2-presentation.md has no measured triangle or framerate figure to
// argue from -- so the frame loop measures itself and says so, and
// tools/emu/n64emu.py captures it in rom.log.
#define FRAME_REPORT_INTERVAL 120

static void report_frame_rate(void)
{
    static uint64_t lastTicks = 0;
    static int frames = 0;

    if (++frames < FRAME_REPORT_INTERVAL) return;

    uint64_t now = get_ticks();
    if (lastTicks != 0)
    {
        uint32_t microseconds = TICKS_TO_US(now - lastTicks) / frames;

        // Which camera the number belongs to. Cameras differ by more than
        // anything else in the game -- the banker cutaway draws three models
        // and the wide shot draws the whole set -- so an unattributed frame
        // time cannot answer the budget question in docs/v2-presentation.md
        // section 3 even in principle.
        const Studio *studio = game_studio();
        debugf("perf: %lu us/frame (%lu.%02lu fps) camera %d\n", microseconds,
               1000000u / microseconds, (100000000u / microseconds) % 100,
               studio ? (int)studio->view : -1);
        game_note_frame_time(microseconds);
    }
    lastTicks = now;
    frames = 0;
}

int main(void)
{
    // ares implements the N64's ISViewer debug port, so this makes every
    // debugf() -- including libdragon's own assertion and RSP crash dumps --
    // land in the emulator's output, where tools/emu/n64emu.py captures it.
    // On real hardware without an IS-Viewer this is a no-op.
    debug_init_isviewer();

    // The same output over a flashcart's USB link (EverDrive64 X7, 64drive), so
    // a hardware run answers the same questions an emulator run does instead of
    // being judged by eye. That matters more than usual here: every performance
    // number this game has is an emulated one, and the per-camera frame times
    // and the sound layer's own report are exactly what hardware is being asked
    // about. Harmless where there is no cart to talk to.
    // Reported rather than assumed: if the cart is not listening, everything
    // this ROM says about itself goes nowhere, and the overlay is the only
    // thing that will tell you so.
    game_note_usblog(debug_init_usblog());

    game_init();

    while (1)
    {
        surface_t *disp = NULL;

        /* Wait for a video frame and grab a render buffer.

           The mixer is pumped inside the spin rather than only around it. This
           loop is dead time -- it can be most of a frame when the game is
           comfortably ahead of vsync -- and it is the one stretch where nothing
           was feeding the audio hardware. Everything else in the frame is
           bounded work; this is the part whose length nobody controls. */
        while (!(disp = display_get()))
        {
            sound_pump();
        }

        /* Attach with a depth buffer: the 3D scene needs one, and the screen
           is cleared by scene_frame_begin rather than by the attach. */
        rdpq_attach(disp, display_get_zbuf());

        game_update();

        /* The mixer is an rspq overlay, exactly like Tiny3D's microcode, and it
           only gets to run when something asks it to. One call per frame is not
           enough once the set is being drawn -- jam entries that render heavily
           bracket their draw calls the same way -- so it is pumped either side
           of the frame's expensive part rather than once at the top. */
        sound_pump();

        game_draw();

        sound_pump();

        /* Detach RDPQ and trigger the graphics display */
        rdpq_detach_show();

        /* RDPQ detach handles vsync, no need for wait_ms */

        sound_pump();

        game_update_input();

        report_frame_rate();
    }
}
