#include <stdio.h>
#include <libdragon.h>
#include <rdpq.h>
#include "devlink.h"
#include "game.h"
#include "perf.h"
#include "video.h"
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
    static int frames = 0;
    if (++frames < FRAME_REPORT_INTERVAL) return;
    frames = 0;

    const PerfReport *r = perf_report();
    if (r->frameUs == 0) return;

    // Which camera the number belongs to. Cameras differ by more than
    // anything else in the game -- the banker cutaway draws three models
    // and the wide shot draws the whole set -- so an unattributed frame
    // time cannot answer the budget question in docs/v2-presentation.md
    // section 3 even in principle.
    //
    // The RDP figures beside it are what turns the total into an attribution:
    // a frame whose RDP is busy for nearly all of it is fill-rate bound, and
    // one whose RDP is idle for half of it is waiting on the RSP. Both look
    // the same from the total alone, and for a year the total was all we had.
    const Studio *studio = game_studio();
    uint32_t cpu = 0;
    for (int seg = 0; seg < PerfSeg_Count; ++seg) cpu += r->segUs[seg];

    debugf("perf: %lu us/frame (%lu.%02lu fps) work %lu camera %d %s "
           "rdp busy %lu span %lu tmem %lu cpu %lu (wait %lu upd %lu 3d %lu 2d %lu snd %lu) "
           "blocked rspq %lu pi %lu\n",
           (unsigned long)r->frameUs,
           1000000u / r->frameUs, (100000000u / r->frameUs) % 100,
           (unsigned long)r->workUs,
           studio ? (int)studio->view : -1,
           video_aspect_name(video_aspect()),
           (unsigned long)r->rdpBusyUs, (unsigned long)r->rdpPipeUs,
           (unsigned long)r->rdpTmemUs, (unsigned long)cpu,
           (unsigned long)r->segUs[PerfSeg_Wait],
           (unsigned long)r->segUs[PerfSeg_Update],
           (unsigned long)r->segUs[PerfSeg_Draw3D],
           (unsigned long)r->segUs[PerfSeg_Draw2D],
           (unsigned long)r->segUs[PerfSeg_Sound],
           (unsigned long)r->rspqUs, (unsigned long)r->piUs);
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

    // The same cable, read rather than written: a build can be swapped for the
    // next one without a hand on the console. See src/devlink.h -- and note
    // that this has to come after debug_init_usblog(), which is what brings the
    // USB stack up.
    devlink_init();

    game_init();

    while (1)
    {
        surface_t *disp = NULL;

        /* Before the frame, not after it. The wait below is where this game
           hangs when it hangs at all -- a wedged RDP leaves display_get()
           blocking forever -- so the heartbeat that tells the watchdog the loop
           is alive has to be the last thing recorded before entering it. */
        devlink_poll();

        /* Wait for a video frame and grab a render buffer.

           The mixer is pumped inside the spin rather than only around it. This
           loop is dead time -- it can be most of a frame when the game is
           comfortably ahead of vsync -- and it is the one stretch where nothing
           was feeding the audio hardware. Everything else in the frame is
           bounded work; this is the part whose length nobody controls.

           The two segments are opened and closed around each other so that the
           mixer's time is never also counted as waiting: the profiler's whole
           value is that its parts add up to the frame. */
        perf_begin(PerfSeg_Wait);
        while (!(disp = display_get()))
        {
            perf_end(PerfSeg_Wait);
            perf_begin(PerfSeg_Sound);
            sound_pump();
            perf_end(PerfSeg_Sound);
            perf_begin(PerfSeg_Wait);
        }
        perf_end(PerfSeg_Wait);

        perf_frame_start();

        /* Attach with a depth buffer: the 3D scene needs one, and the screen
           is cleared by scene_frame_begin rather than by the attach. */
        rdpq_attach(disp, display_get_zbuf());

        perf_begin(PerfSeg_Update);
        game_update();
        perf_end(PerfSeg_Update);

        /* The mixer is an rspq overlay, exactly like Tiny3D's microcode, and it
           only gets to run when something asks it to. One call per frame is not
           enough once the set is being drawn -- jam entries that render heavily
           bracket their draw calls the same way -- so it is pumped either side
           of the frame's expensive part rather than once at the top. */
        perf_begin(PerfSeg_Sound);
        sound_pump();
        perf_end(PerfSeg_Sound);

        game_draw();

        perf_begin(PerfSeg_Sound);
        sound_pump();
        perf_end(PerfSeg_Sound);

        /* Detach RDPQ and trigger the graphics display */
        rdpq_detach_show();

        /* RDPQ detach handles vsync, no need for wait_ms */

        perf_begin(PerfSeg_Sound);
        sound_pump();
        perf_end(PerfSeg_Sound);

        perf_begin(PerfSeg_Input);
        game_update_input();
        perf_end(PerfSeg_Input);

        perf_sweep_update();
        perf_frame_end();
        report_frame_rate();
    }
}
