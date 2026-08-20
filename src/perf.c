#include "perf.h"

#include <libdragon.h>
#include <rdpq.h>
#include <string.h>

#include "audio/sound.h"
#include "autoplay.h"
#include "fonts.h"
#include "rendering.h"
#include "scene/scene.h"
#include "video.h"

// The RCP's own performance counters, at the tail of the DP command registers.
// libdragon declares these in the deprecated <rdp.h>, which also declares an
// entire obsolete drawing API; they are repeated here so that including this
// module does not drag that in. Addresses from libdragon's rdp.h.
//
// Each is a free-running 24-bit counter clocked at the RCP's 62.5 MHz, so a
// counter wraps every 268 ms and a per-frame delta never does. They are the
// only measurement in this game that can see the RDP at all: the RDP runs
// behind the CPU by an unknown amount, so timing a draw call with the count
// register measures how long it took to *ask*, not how long it took to happen.
#define DPC_CLOCK ((volatile uint32_t *)0xA4100010)
#define DPC_BUSY ((volatile uint32_t *)0xA4100014)
#define DPC_PIPE_BUSY ((volatile uint32_t *)0xA4100018)
#define DPC_TMEM_BUSY ((volatile uint32_t *)0xA410001C)

// libdragon's own time accounting, which is exactly the instrument the segment
// timers are not: a bucket per reason the CPU stopped doing work.
//
// Declared by hand. `acct_get_ticks` is an exported global -- confirmed with
// nm against the installed libdragon.a -- but accounting_internal.h is not
// installed with the toolchain, so there is no header to include. The
// prototype and the enum values have to be right: the linker cannot type-check
// a hand-written extern, and a wrong one links cleanly and returns nonsense.
//
// ACCT_CAT_IRQ is deliberately not read. Nothing in libdragon ever switches to
// it -- its own profiler substitutes an emulator counter and says why -- so it
// reads a flat zero on hardware forever, and interrupt time is charged to
// whichever spin bucket was current instead. Nor ACCT_CAT_DISPLAY, which is
// the same spin PerfSeg_Wait already measures.
#define ACCT_CAT_RSPQ 4
#define ACCT_CAT_PI 7
extern uint64_t acct_get_ticks(int category);

#define DPC_COUNTER_MASK 0xFFFFFFu
// 62.5 ticks per microsecond, expressed as a fraction so the conversion stays
// in integers: microseconds = ticks * 2 / 125.
#define DPC_TICKS_PER_US_NUM 2
#define DPC_TICKS_PER_US_DEN 125

// How many frames each averaged report covers. Two seconds at sixty, which is
// long enough that one expensive frame does not move the number and short
// enough that a person turning something off sees the answer while their thumb
// is still on the button.
#define PERF_WINDOW_FRAMES 60

typedef struct
{
    uint32_t segTicks[PerfSeg_Count]; // accumulated over the window
    uint64_t segStart[PerfSeg_Count];
    uint64_t frameStartTicks;
    uint32_t frameTicks;

    // Monotonic, so the sweep can take deltas off it the same way it does off
    // the RDP's counters. Everything else here is windowed.
    uint32_t waitTotalTicks;

    uint32_t lastBusy, lastPipe, lastTmem;
    uint32_t busyTicks, pipeTicks, tmemTicks;
    bool haveCounters;

    uint64_t lastRspq, lastPi;
    uint32_t rspqTicks, piTicks;

    int frames;
    PerfReport report;

    uint32_t partsOff; // bitmask of PerfPart currently switched off
    PerfProbe hudProbe; // what to draw with the HUD off
    bool fontWarmup;    // pay the font's entry cost before the 3D pass
    int cursor;        // which row the overlay's cursor is on
} Perf;

static Perf perf;

// --- Plumbing -------------------------------------------------------------

static uint32_t dpc_delta(uint32_t now, uint32_t *last)
{
    uint32_t delta = (now - *last) & DPC_COUNTER_MASK;
    *last = now;
    return delta;
}

static uint32_t dpc_to_us(uint32_t ticks, int frames)
{
    if (frames <= 0) return 0;
    return (uint32_t)(((uint64_t)ticks * DPC_TICKS_PER_US_NUM) /
                      (DPC_TICKS_PER_US_DEN * (uint64_t)frames));
}

PerfProbe perf_hud_probe(void)
{
    return perf.hudProbe;
}

bool perf_font_warmup(void)
{
    return perf.fontWarmup;
}

void perf_init(void)
{
    memset(&perf, 0, sizeof(perf));
    perf.hudProbe = PerfProbe_Glyph;
    // Off until a console says it is worth anything. See PerfPart_FrontToBack.
    perf_part_set(PerfPart_FrontToBack, false);
    perf.lastRspq = acct_get_ticks(ACCT_CAT_RSPQ);
    perf.lastPi = acct_get_ticks(ACCT_CAT_PI);
    perf.lastBusy = *DPC_BUSY & DPC_COUNTER_MASK;
    perf.lastPipe = *DPC_PIPE_BUSY & DPC_COUNTER_MASK;
    perf.lastTmem = *DPC_TMEM_BUSY & DPC_COUNTER_MASK;
}

void perf_begin(PerfSeg seg)
{
    if (seg < 0 || seg >= PerfSeg_Count) return;
    perf.segStart[seg] = get_ticks();
}

void perf_end(PerfSeg seg)
{
    if (seg < 0 || seg >= PerfSeg_Count) return;
    if (perf.segStart[seg] == 0) return;
    const uint32_t elapsed = (uint32_t)(get_ticks() - perf.segStart[seg]);
    perf.segTicks[seg] += elapsed;
    if (seg == PerfSeg_Wait) perf.waitTotalTicks += elapsed;
    perf.segStart[seg] = 0;
}

static void perf_publish(void)
{
    PerfReport *out = &perf.report;
    const int frames = perf.frames;

    out->frameUs = (uint32_t)(TICKS_TO_US(perf.frameTicks) / frames);
    for (int seg = 0; seg < PerfSeg_Count; ++seg)
    {
        out->segUs[seg] = (uint32_t)(TICKS_TO_US(perf.segTicks[seg]) / frames);
    }
    // The frame time is bounded below by the refresh period, so it stops
    // saying anything the moment the game fits -- which is exactly when a
    // change has to be judged by how much room it bought. Work is the frame
    // with the spin on display_get taken out, and it keeps measuring past the
    // point where the total flatlines at vsync.
    out->workUs = out->frameUs > out->segUs[PerfSeg_Wait]
                      ? out->frameUs - out->segUs[PerfSeg_Wait]
                      : 0;
    out->rspqUs = (uint32_t)(TICKS_TO_US(perf.rspqTicks) / frames);
    out->piUs = (uint32_t)(TICKS_TO_US(perf.piTicks) / frames);
    out->rdpBusyUs = dpc_to_us(perf.busyTicks, frames);
    out->rdpPipeUs = dpc_to_us(perf.pipeTicks, frames);
    out->rdpTmemUs = dpc_to_us(perf.tmemTicks, frames);
    out->counters = perf.haveCounters;

    perf.frameTicks = 0;
    perf.busyTicks = perf.pipeTicks = perf.tmemTicks = 0;
    perf.rspqTicks = perf.piTicks = 0;
    memset(perf.segTicks, 0, sizeof(perf.segTicks));
    perf.frames = 0;
}

void perf_frame_start(void)
{
    const uint64_t now = get_ticks();
    if (perf.frameStartTicks != 0)
    {
        perf.frameTicks += (uint32_t)(now - perf.frameStartTicks);

        // Sampled here, once, rather than around the draw calls: the RDP is
        // still working on the previous frame when the CPU starts this one, so
        // the only honest window is between two identical points in the loop.
        const uint32_t busy = dpc_delta(*DPC_BUSY & DPC_COUNTER_MASK, &perf.lastBusy);
        const uint32_t pipe = dpc_delta(*DPC_PIPE_BUSY & DPC_COUNTER_MASK, &perf.lastPipe);
        const uint32_t tmem = dpc_delta(*DPC_TMEM_BUSY & DPC_COUNTER_MASK, &perf.lastTmem);
        perf.busyTicks += busy;
        perf.pipeTicks += pipe;
        perf.tmemTicks += tmem;

        // The accounting buckets are monotonic 64-bit totals, so these are
        // plain differences rather than the masked wrap-around the RDP's
        // 24-bit counters need.
        const uint64_t rspq = acct_get_ticks(ACCT_CAT_RSPQ);
        const uint64_t pi = acct_get_ticks(ACCT_CAT_PI);
        perf.rspqTicks += (uint32_t)(rspq - perf.lastRspq);
        perf.piTicks += (uint32_t)(pi - perf.lastPi);
        perf.lastRspq = rspq;
        perf.lastPi = pi;
        if (busy) perf.haveCounters = true;

        ++perf.frames;
        if (perf.frames >= PERF_WINDOW_FRAMES) perf_publish();
    }
    perf.frameStartTicks = now;
}

void perf_frame_end(void)
{
    // Every segment is closed by its own perf_end; this exists so the frame
    // loop reads symmetrically and so a segment left open by an early return
    // cannot leak into the next frame.
    for (int seg = 0; seg < PerfSeg_Count; ++seg) perf.segStart[seg] = 0;
}

const PerfReport *perf_report(void)
{
    return &perf.report;
}

// --- Parts ----------------------------------------------------------------

static const char *const partNames[PerfPart_Count] = {
    [PerfPart_Set] = "set",
    [PerfPart_Boards] = "boards",
    [PerfPart_Values] = "values",
    [PerfPart_Cases] = "cases",
    [PerfPart_Numbers] = "numbers",
    [PerfPart_Props] = "props",
    [PerfPart_People] = "people",
    [PerfPart_Reveal] = "reveal",
    [PerfPart_Anim] = "anim",
    [PerfPart_Hud] = "hud",
    [PerfPart_Slabs] = "slabs",
    [PerfPart_Caption] = "caption",
    [PerfPart_Status] = "status",
    [PerfPart_Heading] = "heading",
    [PerfPart_Aa] = "rdp aa",
    [PerfPart_TileSync] = "tilesync",
    [PerfPart_HudEarly] = "hud early",
    [PerfPart_ShellZ] = "shell z",
    [PerfPart_Filter] = "bilinear",
    [PerfPart_Dither] = "dither",
    [PerfPart_NumWindow] = "num window",
    [PerfPart_Clear] = "clear",
    [PerfPart_ShellLast] = "shell last",
    [PerfPart_FrontToBack] = "front-back",
};

bool perf_part_enabled(PerfPart part)
{
    if (part < 0 || part >= PerfPart_Count) return true;
    return (perf.partsOff & (1u << part)) == 0;
}

const char *perf_part_name(PerfPart part)
{
    if (part < 0 || part >= PerfPart_Count) return "?";
    return partNames[part];
}

void perf_part_set(PerfPart part, bool on)
{
    if (part < 0 || part >= PerfPart_Count) return;
    if (on) perf.partsOff &= ~(1u << part);
    else perf.partsOff |= (1u << part);
}

void perf_part_toggle(PerfPart part)
{
    perf_part_set(part, !perf_part_enabled(part));
}

void perf_parts_all(bool on)
{
    perf.partsOff = on ? 0u : ((1u << PerfPart_Count) - 1u);
}

// --- The sweep ------------------------------------------------------------
//
// Each step settles for a few frames -- a cut, an animation restarting or a
// texture reload would otherwise land inside the measurement -- and then
// measures a fixed window. The result of a step is the *difference* from the
// baseline step, which is the number the budget question wants: not "the frame
// costs 27 ms without the cases", but "the cases cost 4 ms".

// How many times the whole table is measured in one session. See the note where
// a pass ends.
#define SWEEP_PASSES 2

#define SWEEP_SETTLE_FRAMES 20
#define SWEEP_MEASURE_FRAMES 60

// Steps past the last part are whole-frame variants rather than pieces of the
// set: things that change what every pixel costs, or how many there are. They
// belong in the same table because they are answers to the same question, and
// because a variant measured in a different session against a different board
// is not comparable to one measured in this one.
#define SWEEP_STEP_WIDE (PerfPart_Count + 0)   // 16:9 anamorphic, same raster
#define SWEEP_STEP_BOX (PerfPart_Count + 1)    // 16:9 letterbox, 320x180
#define SWEEP_STEP_AA_ON (PerfPart_Count + 2)  // what smoothing would cost
#define SWEEP_STEP_NO_2D (PerfPart_Count + 3)   // not one 2D primitive all frame
#define SWEEP_STEP_2D_RECT (PerfPart_Count + 4)   // one rectangle, no font
#define SWEEP_STEP_2D_SPRITE (PerfPart_Count + 5) // one textured rectangle
#define SWEEP_STEP_2D_GLYPH2 (PerfPart_Count + 6) // two glyphs, one atlas
#define SWEEP_STEP_2D_GLYPH_B (PerfPart_Count + 7) // one glyph, a second font
#define SWEEP_STEP_2D_CI4 (PerfPart_Count + 8)     // a paletted sprite: a TLUT
#define SWEEP_STEP_WARM (PerfPart_Count + 9)       // the whole HUD, font warmed first
#define SWEEP_STEP_SOUND (PerfPart_Count + 10)     // the only step with any sound in it
#define SWEEP_STEP_2D_BLOCK (PerfPart_Count + 11)  // one rectangle, out of an rspq block
#define SWEEP_STEP_2D_SYNCS (PerfPart_Count + 12)  // one rectangle, behind a full drain
#define SWEEP_STEP_NARROW (PerfPart_Count + 13)    // 288 wide, stretched back out by the VI
#define SWEEP_STEP_F2B (PerfPart_Count + 14)       // the set drawn nearest first
#define SWEEP_STEP_COUNT (PerfPart_Count + 15)

// One step is not a part being taken away but an order being put back, so it
// reads the other way round from every other row: a negative delta there is a
// saving. It falls out of the part list because "no hud early" is exactly the
// old frame order.


typedef struct
{
    bool running;
    int pass;    // which time round the table this is
    int step;    // -1 is the baseline, then one per PerfPart
    int frame;   // within the step
    uint32_t accWorkTicks;
    uint32_t accBusy, accPipe;
    uint32_t accRspq;
    uint32_t lastBusy, lastPipe, lastWait;
    uint64_t lastRspq;
    uint64_t lastTicks;

    uint32_t baseWorkUs, baseBusyUs, basePipeUs;
    char label[32];
} PerfSweep;

static PerfSweep sweep;

static void sweep_apply(void)
{
    perf_parts_all(true);
    video_set_aspect(VideoAspect_4x3);
    video_set_raster_narrow(false);
    scene_set_antialias(false);
    // A row that turns something *on* rather than off, so the baseline has to
    // turn it back off the way it does antialiasing. Nearest-first is a
    // candidate rather than shipped behaviour: it changes how the set is drawn
    // and it has no hardware number yet.
    perf_part_set(PerfPart_FrontToBack, false);
    perf.hudProbe = PerfProbe_Glyph;
    perf.fontWarmup = false;

    // Silent for every step but one. A sounding voice costs real time, and how
    // many are sounding depends on which bar of the arrangement is playing --
    // so with the music left running each step sampled a different part of the
    // song and the whole table moved by a couple of milliseconds between runs,
    // which is more than most of what it is trying to measure.
    sound_suspend(sweep.step != SWEEP_STEP_SOUND);

    if (sweep.step < 0)
    {
        snprintf(sweep.label, sizeof(sweep.label), "baseline");
    }
    else if (sweep.step == SWEEP_STEP_SOUND)
    {
        snprintf(sweep.label, sizeof(sweep.label), "sound on");
    }
    else if (sweep.step == SWEEP_STEP_WIDE)
    {
        video_set_aspect(VideoAspect_16x9);
        snprintf(sweep.label, sizeof(sweep.label), "16:9");
    }
    else if (sweep.step == SWEEP_STEP_BOX)
    {
        video_set_aspect(VideoAspect_16x9Box);
        snprintf(sweep.label, sizeof(sweep.label), "16:9 box");
    }
    else if (sweep.step == SWEEP_STEP_NO_2D)
    {
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_None;
        snprintf(sweep.label, sizeof(sweep.label), "no 2d at all");
    }
    else if (sweep.step == SWEEP_STEP_2D_RECT)
    {
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_Rect;
        snprintf(sweep.label, sizeof(sweep.label), "2d: rect");
    }
    else if (sweep.step == SWEEP_STEP_2D_SPRITE)
    {
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_Sprite;
        snprintf(sweep.label, sizeof(sweep.label), "2d: sprite");
    }
    else if (sweep.step == SWEEP_STEP_2D_GLYPH2)
    {
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_GlyphTwo;
        snprintf(sweep.label, sizeof(sweep.label), "2d: 2 glyphs");
    }
    else if (sweep.step == SWEEP_STEP_WARM)
    {
        perf.fontWarmup = true;
        snprintf(sweep.label, sizeof(sweep.label), "font warmed");
    }
    else if (sweep.step == SWEEP_STEP_2D_CI4)
    {
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_SpriteCI4;
        snprintf(sweep.label, sizeof(sweep.label), "2d: ci4 sprite");
    }
    else if (sweep.step == SWEEP_STEP_2D_GLYPH_B)
    {
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_GlyphOther;
        snprintf(sweep.label, sizeof(sweep.label), "2d: glyph 2nd font");
    }
    else if (sweep.step == SWEEP_STEP_2D_BLOCK)
    {
        // Read against "2d: rect", not against the baseline: the two draw the
        // same rectangle and differ only in whether it came out of a block.
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_Block;
        snprintf(sweep.label, sizeof(sweep.label), "2d: rect in block");
    }
    else if (sweep.step == SWEEP_STEP_2D_SYNCS)
    {
        perf_part_set(PerfPart_Hud, false);
        perf.hudProbe = PerfProbe_Syncs;
        snprintf(sweep.label, sizeof(sweep.label), "2d: rect + syncs");
    }
    else if (sweep.step == SWEEP_STEP_NARROW)
    {
        video_set_raster_narrow(true);
        snprintf(sweep.label, sizeof(sweep.label), "raster 288");
    }
    else if (sweep.step == SWEEP_STEP_F2B)
    {
        perf_part_set(PerfPart_FrontToBack, true);
        snprintf(sweep.label, sizeof(sweep.label), "front to back");
    }
    else if (sweep.step == SWEEP_STEP_AA_ON)
    {
        // The only step that turns something *on*: antialiasing is off by
        // default now, and what the table wants to say is what having it back
        // would cost.
        scene_set_antialias(true);
        snprintf(sweep.label, sizeof(sweep.label), "aa on");
    }
    else
    {
        perf_part_set((PerfPart)sweep.step, false);
        snprintf(sweep.label, sizeof(sweep.label), "no %s",
                 perf_part_name((PerfPart)sweep.step));
    }

    sweep.frame = 0;
    sweep.accWorkTicks = 0;
    sweep.accBusy = sweep.accPipe = sweep.accRspq = 0;
    sweep.lastTicks = 0;
}

void perf_sweep_start(void)
{
    memset(&sweep, 0, sizeof(sweep));
    sweep.running = true;
    sweep.step = -1;
    sweep_apply();
    // Work, not frame time. A step that brings the shot back inside the
    // refresh period would otherwise report the refresh period, and every row
    // under it would read the same -- which is what the first run of this
    // printed, and it looked like every part of the set costing an identical
    // 1.4 ms.
    debugf("sweep: part            us work   delta   rdp busy  rdp span  rspq%s\n",
           perf.haveCounters ? "" : "  (rdp counters dead)");
}

void perf_sweep_stop(void)
{
    if (!sweep.running) return;
    sweep.running = false;
    perf_parts_all(true);
    video_set_aspect(VideoAspect_4x3);
    video_set_raster_narrow(false);
    scene_set_antialias(false);
    perf_part_set(PerfPart_FrontToBack, false);
    perf.hudProbe = PerfProbe_Glyph;
    perf.fontWarmup = false;
    sound_suspend(false);
}

bool perf_sweep_running(void)
{
    return sweep.running;
}

const char *perf_sweep_label(void)
{
    return sweep.running ? sweep.label : NULL;
}

void perf_sweep_update(void)
{
    if (!sweep.running) return;

    const uint64_t now = get_ticks();
    const uint32_t busy = *DPC_BUSY & DPC_COUNTER_MASK;
    const uint32_t pipe = *DPC_PIPE_BUSY & DPC_COUNTER_MASK;
    const uint64_t rspq = acct_get_ticks(ACCT_CAT_RSPQ);

    ++sweep.frame;
    if (sweep.frame > SWEEP_SETTLE_FRAMES && sweep.lastTicks != 0)
    {
        const uint32_t elapsed = (uint32_t)(now - sweep.lastTicks);
        const uint32_t waited = perf.waitTotalTicks - sweep.lastWait;
        sweep.accWorkTicks += (elapsed > waited) ? (elapsed - waited) : 0;
        sweep.accBusy += (busy - sweep.lastBusy) & DPC_COUNTER_MASK;
        sweep.accPipe += (pipe - sweep.lastPipe) & DPC_COUNTER_MASK;
        sweep.accRspq += (uint32_t)(rspq - sweep.lastRspq);
    }
    sweep.lastRspq = rspq;
    sweep.lastTicks = now;
    sweep.lastWait = perf.waitTotalTicks;
    sweep.lastBusy = busy;
    sweep.lastPipe = pipe;

    if (sweep.frame < SWEEP_SETTLE_FRAMES + SWEEP_MEASURE_FRAMES) return;

    const uint32_t workUs = (uint32_t)(TICKS_TO_US(sweep.accWorkTicks) / SWEEP_MEASURE_FRAMES);
    const uint32_t busyUs = dpc_to_us(sweep.accBusy, SWEEP_MEASURE_FRAMES);
    const uint32_t pipeUs = dpc_to_us(sweep.accPipe, SWEEP_MEASURE_FRAMES);
    // What the CPU spent blocked on the RSP during the same window. A row
    // where this is large is a row where the frame is not overlapping, which
    // reads exactly like a fill-rate row in every other column.
    const uint32_t rspqUs = (uint32_t)(TICKS_TO_US(sweep.accRspq) / SWEEP_MEASURE_FRAMES);

    if (sweep.step < 0)
    {
        sweep.baseWorkUs = workUs;
        sweep.baseBusyUs = busyUs;
        sweep.basePipeUs = pipeUs;
        debugf("sweep: %-12s %8lu       -  %8lu  %8lu  %6lu\n", sweep.label,
               (unsigned long)workUs, (unsigned long)busyUs, (unsigned long)pipeUs,
               (unsigned long)rspqUs);
    }
    else
    {
        // Signed, and printed as such: a part that costs nothing shows as noise
        // either side of zero, which is a more honest reading than a clamped
        // zero that looks like a measurement.
        const int32_t delta = (int32_t)sweep.baseWorkUs - (int32_t)workUs;
        debugf("sweep: %-12s %8lu  %+6ld  %8lu  %8lu  %6lu\n", sweep.label,
               (unsigned long)workUs, (long)delta,
               (unsigned long)busyUs, (unsigned long)pipeUs,
               (unsigned long)rspqUs);
    }

    ++sweep.step;
    if (sweep.step >= SWEEP_STEP_COUNT)
    {
        debugf("sweep: pass %d done; baseline %lu us of work, vsync %lu us\n",
               sweep.pass + 1,
               (unsigned long)sweep.baseWorkUs,
               (unsigned long)(display_get_refresh_rate() > 0.0f
                                   ? (uint32_t)(1000000.0f / display_get_refresh_rate())
                                   : 0));

        // Round again. A single pass cannot tell a two-millisecond effect from
        // two milliseconds of drift, and the moment the game came close to
        // fitting inside a PAL frame the table started producing rows that
        // could not be true -- the value ladder costing more than the whole
        // studio shell. Two passes of the same table in one session is the
        // cheapest way to know which rows are measurements.
        if (++sweep.pass < SWEEP_PASSES)
        {
            sweep.step = -1;
            sweep_apply();
            return;
        }

        perf_sweep_stop();
        return;
    }
    sweep_apply();
}

// --- The overlay ----------------------------------------------------------

// The rows: the parts, then the sweep, then the demonstration player. Reading
// a number off a television is what this is for, so the layout is two blocks of
// fixed-width lines rather than anything cleverer.
#define OVERLAY_ROW_SWEEP PerfPart_Count
#define OVERLAY_ROW_AUTOPLAY (PerfPart_Count + 1)
#define OVERLAY_ROWS (PerfPart_Count + 2)

#define OVERLAY_X 8
#define OVERLAY_TOP 16
#define OVERLAY_LINE 10

static void overlay_slab(int x0, int y0, int x1, int y1)
{
    scene_slab(x0, y0, x1, y1, RGBA32(6, 8, 18, 0xFF));
}

void perf_overlay_draw(void)
{
    const PerfReport *r = perf_report();

    const float refresh = display_get_refresh_rate();
    const uint32_t period = refresh > 0.0f ? (uint32_t)(1000000.0f / refresh) : 16683;

    overlay_slab(0, OVERLAY_TOP - 10, SCREEN_WIDTH - 1,
                 OVERLAY_TOP + (OVERLAY_ROWS + 4) * OVERLAY_LINE);

    int y = OVERLAY_TOP;

    // The headline: is the frame there, and how much of it did the RDP hold?
    // Occupancy is the question section 3 of docs/v2-presentation.md could not
    // answer -- a frame that is 90% RDP-busy is a fill-rate problem and one
    // that is 30% RDP-busy is an RSP problem, and the totals look identical.
    const uint32_t busyPercent = r->frameUs ? (r->rdpBusyUs * 100u) / r->frameUs : 0;
    // Not a percentage of anything: the gap between the gross drawing span and
    // the work inside it, which is the RDP waiting for something to draw. See
    // the note on rdpPipeUs in perf.h.
    const uint32_t starvedUs = r->rdpPipeUs > r->rdpBusyUs
                                   ? r->rdpPipeUs - r->rdpBusyUs : 0;

    rdpq_text_printf(NULL, FONT_SIZE_SMALL, OVERLAY_X, y,
                     "^0%c%lu us  work %lu us  vsync %lu us  %.2f Hz",
                     r->frameUs > period + 200 ? '2' : '0',
                     (unsigned long)r->frameUs, (unsigned long)r->workUs,
                     (unsigned long)period, refresh);
    y += OVERLAY_LINE;

    if (r->counters)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, OVERLAY_X, y,
                         "^00rdp busy %lu (%lu%%)  starved %lu  tmem %lu",
                         (unsigned long)r->rdpBusyUs, (unsigned long)busyPercent,
                         (unsigned long)starvedUs,
                         (unsigned long)r->rdpTmemUs);
    }
    else
    {
        // Worth saying rather than showing zeros: an emulator that does not
        // implement the counters is indistinguishable from an idle RDP.
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, OVERLAY_X, y,
                         "^02rdp counters read zero (emulator?)");
    }
    y += OVERLAY_LINE;

    // The CPU's share, and by subtraction the RSP's. `rest` is everything the
    // frame spent that no counter here claims, which on a work-bound frame is
    // t3d's microcode.
    uint32_t cpu = 0;
    for (int seg = 0; seg < PerfSeg_Count; ++seg) cpu += r->segUs[seg];

    rdpq_text_printf(NULL, FONT_SIZE_SMALL, OVERLAY_X, y,
                     "^00cpu %lu = wait %lu snd %lu upd %lu 3d %lu 2d %lu in %lu"
                     "   blocked: rspq %lu pi %lu",
                     (unsigned long)cpu,
                     (unsigned long)r->segUs[PerfSeg_Wait],
                     (unsigned long)r->segUs[PerfSeg_Sound],
                     (unsigned long)r->segUs[PerfSeg_Update],
                     (unsigned long)r->segUs[PerfSeg_Draw3D],
                     (unsigned long)r->segUs[PerfSeg_Draw2D],
                     (unsigned long)r->segUs[PerfSeg_Input],
                     (unsigned long)r->rspqUs, (unsigned long)r->piUs);
    y += OVERLAY_LINE + 2;

    for (int row = 0; row < OVERLAY_ROWS; ++row)
    {
        const bool selected = (row == perf.cursor);
        const int x = OVERLAY_X + (row % 2) * 150;
        const int rowY = y + (row / 2) * OVERLAY_LINE;

        if (row == OVERLAY_ROW_SWEEP)
        {
            rdpq_text_printf(NULL, FONT_SIZE_SMALL, x, rowY, "%s%s%s",
                             selected ? "^01" : "^00", selected ? ">" : " ",
                             perf_sweep_running() ? perf_sweep_label() : "SWEEP (A)");
            continue;
        }

        if (row == OVERLAY_ROW_AUTOPLAY)
        {
            rdpq_text_printf(NULL, FONT_SIZE_SMALL, x, rowY, "%s%sdemo     %s",
                             selected ? "^01" : (autoplay_enabled() ? "^00" : "^02"),
                             selected ? ">" : " ",
                             autoplay_enabled() ? "on" : "off");
            continue;
        }

        rdpq_text_printf(NULL, FONT_SIZE_SMALL, x, rowY, "%s%s%-8s %s",
                         selected ? "^01" : (perf_part_enabled((PerfPart)row) ? "^00" : "^02"),
                         selected ? ">" : " ",
                         perf_part_name((PerfPart)row),
                         perf_part_enabled((PerfPart)row) ? "on" : "OFF");
    }
}

void perf_overlay_input(struct controller_data keys)
{
    if (keys.c[0].up && perf.cursor > 0) --perf.cursor;
    if (keys.c[0].down && perf.cursor < OVERLAY_ROWS - 1) ++perf.cursor;

    if (!keys.c[0].A) return;

    if (perf.cursor == OVERLAY_ROW_SWEEP)
    {
        if (perf_sweep_running()) perf_sweep_stop();
        else perf_sweep_start();
        return;
    }

    if (perf.cursor == OVERLAY_ROW_AUTOPLAY)
    {
        autoplay_set(!autoplay_enabled());
        return;
    }

    // Toggling by hand cancels a sweep rather than fighting it for the mask.
    perf_sweep_stop();
    perf_part_toggle((PerfPart)perf.cursor);
}
