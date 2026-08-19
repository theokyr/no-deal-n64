#include "autoplay.h"

#include "game.h"
#include "perf.h"
#include "video.h"
#include "screens/screen.h"
#include "screens/screen_playing.h"
#include "state/state.h"

typedef struct
{
    bool on;
    int wait;        // frames until the next decision
    int moves;       // cursor steps still owed before the next press
    unsigned rng;
    int offers;      // banker offers seen this game, so it eventually deals
    bool sweepPending; // run the profiler's sweep once, on the first wide grid
    int videoFrames;   // frames on the current video mode
} Autoplay;

// How long the demonstration stays in one video mode before moving to the next.
// About fifteen seconds, which is long enough to watch a camera or two through
// it and to get a couple of `perf:` lines out of it -- and the whole reason the
// modes are cycled at all is that "does 16:9 look right on my television" is
// not a question an emulator can answer.
#define AUTOPLAY_VIDEO_PERIOD 900

static Autoplay autoplay;

void autoplay_init(void)
{
    autoplay.on = NODEAL_AUTOPLAY != 0;
    // Seeded from the hardware counter for the same reason the board is: a
    // demonstration that plays the identical game every boot is a screensaver,
    // not a sample of the frames the game actually draws.
    autoplay.rng = (unsigned)TICKS_READ() | 1u;
    autoplay.wait = 120;
    autoplay.sweepPending = (NODEAL_AUTOSWEEP != 0);
}

bool autoplay_enabled(void)
{
    return autoplay.on;
}

void autoplay_set(bool on)
{
    autoplay.on = on;
    autoplay.wait = 60;
    autoplay.moves = 0;
}

static unsigned autoplay_rand(void)
{
    // The smallest thing that is not a pattern. Nothing here is a simulation;
    // it only has to stop the cursor sitting on case one for an entire session.
    autoplay.rng = autoplay.rng * 1103515245u + 12345u;
    return autoplay.rng >> 16;
}

// One of the four directions, so the cursor wanders the grid and the
// highlighted case -- which leans out of the wall and is therefore the one
// piece of per-frame placement work the grid does -- keeps moving.
static void autoplay_step_cursor(struct controller_data *keys)
{
    switch (autoplay_rand() % 4)
    {
    case 0: keys->c[0].up = 1; break;
    case 1: keys->c[0].down = 1; break;
    case 2: keys->c[0].left = 1; break;
    default: keys->c[0].right = 1; break;
    }
}

static void autoplay_decide(struct controller_data *keys)
{
    State *pState = game_state();
    if (!pState) { autoplay.wait = 30; return; }

    switch (pState->currentScreen)
    {
    case ScreenMenu:
        // The menu is driven by A, not Start -- Start commits the case a screen
        // later, and a script that opens with it wastes the press and then
        // commits nothing (see AGENTS.md). Held long enough first that the
        // orbit gets a full pass measured before the game starts.
        keys->c[0].A = 1;
        autoplay.wait = 150;
        return;

    case ScreenHighScores:
    case ScreenSettings:
        keys->c[0].B = 1;
        autoplay.wait = 60;
        return;

    case ScreenPlaying:
        break;

    default:
        autoplay.wait = 30;
        return;
    }

    ScreenPlayingState *play = pState->screenPlayingState;
    if (!play) { autoplay.wait = 30; return; }

    switch (play->view)
    {
    case View_SelectingBox:
        if (play->pendingBoxIndex < 0)
        {
            if (autoplay.moves > 0)
            {
                --autoplay.moves;
                autoplay_step_cursor(keys);
                autoplay.wait = 8;
                return;
            }
            keys->c[0].A = 1;
            autoplay.wait = 45;
            return;
        }
        keys->c[0].start = 1;
        autoplay.wait = 90;
        autoplay.offers = 0;
        return;

    case View_OpeningBoxes:
        // The one shot in the game that has never held its refresh rate, and
        // the one the game sits still in waiting for a button. If this ROM was
        // built to sweep, this is where it does it -- once, on arrival.
        if (autoplay.sweepPending)
        {
            autoplay.sweepPending = false;
            perf_sweep_start();
            autoplay.wait = 30;
            return;
        }
        if (autoplay.moves > 0)
        {
            --autoplay.moves;
            autoplay_step_cursor(keys);
            autoplay.wait = 7;
            return;
        }
        keys->c[0].A = 1;
        autoplay.moves = 1 + (int)(autoplay_rand() % 4);
        autoplay.wait = 24;
        return;

    case View_BoxReveal:
        // The reveal is skippable and the game is built so that skipping it
        // skips the whole choreography; a session that always skipped would
        // never measure the frames the lid, the prize and the flash are on
        // screen for. So it sits through two out of three.
        if (autoplay_rand() % 3 == 0)
        {
            keys->c[0].A = 1;
            autoplay.wait = 20;
        }
        else
        {
            autoplay.wait = 20;
        }
        return;

    case View_BankerOffer:
        // The cutaway plays in full. It is the one camera with a scripted move,
        // it is the shot the banker's office geometry exists for, and it lasts
        // exactly as long as the offer delay -- so skipping it would leave C4
        // unmeasured in a run that is otherwise about measuring cameras.
        if (play->bankerOfferDelay > 0)
        {
            autoplay.wait = 20;
            return;
        }
        if (play->noDealConfirmNeeded)
        {
            keys->c[0].B = 1;
            autoplay.wait = 30;
            return;
        }
        ++autoplay.offers;
        // Mostly no deal, because refusing is what keeps a game going and
        // therefore what visits the most cameras -- but a session that never
        // accepted would never draw the deal ending or the pressed DEAL button.
        if (autoplay.offers >= 3 && (autoplay_rand() % 4) == 0)
        {
            keys->c[0].start = 1;
        }
        else
        {
            keys->c[0].B = 1;
        }
        autoplay.wait = 40;
        return;

    case View_FinalBoxReveal:
        autoplay.wait = 40;
        if (autoplay_rand() % 2) keys->c[0].A = 1;
        return;

    case View_GameOver:
        keys->c[0].start = 1;
        autoplay.wait = 150;
        return;

    default:
        autoplay.wait = 30;
        return;
    }
}

struct controller_data autoplay_keys(struct controller_data keys)
{
    if (!autoplay.on) return keys;

    // Hands off while a sweep is running. The sweep switches parts of the set
    // off one at a time and measures each for eighty frames, which is only a
    // measurement if the camera stays where it is for the length of it -- and
    // the two views the game waits for input in are the two worth sweeping.
    if (perf_sweep_running()) return keys;

    // Once the sweep has been and gone, walk the three video modes. The sweep
    // borrows the video mode for two of its steps, so this waits for it rather
    // than fighting it for the display.
    if (!autoplay.sweepPending && ++autoplay.videoFrames >= AUTOPLAY_VIDEO_PERIOD)
    {
        autoplay.videoFrames = 0;
        video_set_aspect((VideoAspect)((video_aspect() + 1) % VideoAspect_Count));
    }

    if (autoplay.wait > 0)
    {
        --autoplay.wait;
        return keys;
    }

    autoplay_decide(&keys);
    return keys;
}
