#ifndef PERF_H
#define PERF_H

#include <stdbool.h>
#include <stdint.h>

// Where the frame goes, measured on the console that decides it.
//
// docs/v2-presentation.md section 3 records the one number that matters and
// not the reason for it: a PAL console spends 27 ms on the wide grid against a
// 20 ms budget, and "whatever is costing 27 ms is geometry, fill rate, or both"
// was as far as reading the total could get. This module is the answer to that
// sentence. It splits the frame three ways --
//
//   * CPU, by segment, from the MIPS count register;
//   * RDP, from the four hardware counters the RCP keeps for exactly this;
//   * and whatever is left, which is the RSP running t3d's microcode.
//
// -- and it lets a running ROM switch parts of the set off, so one console
// session can attribute the cost rather than confirming the total again. Every
// upload costs a console reset, which is the whole reason this is in the ROM
// and not in a build flag.

// The CPU-side segments of one frame, in the order main.c runs them.
typedef enum
{
    PerfSeg_Wait,   // spinning on display_get, i.e. ahead of the RCP
    PerfSeg_Sound,  // the mixer, wherever it is pumped
    PerfSeg_Update, // game_update: rules, animation clocks, skeletons, camera
    PerfSeg_Draw3D, // issuing the set's draw commands (not executing them)
    PerfSeg_Draw2D, // issuing the HUD's
    PerfSeg_Input,
    PerfSeg_Count
} PerfSeg;

// The parts of the frame that can be switched off from the overlay. These are
// the units the budget question is actually asked in: "what do the twenty-six
// cases cost", not "what does draw_model cost".
typedef enum
{
    PerfPart_Set,     // the studio shell: floor, walls, backdrop
    PerfPart_Boards,  // the two value panels
    PerfPart_Values,  // the twenty-six ladder entries on them
    PerfPart_Cases,   // the case grid
    PerfPart_Numbers, // the number decal on each case
    PerfPart_Props,   // table, phone, buttons, and the menu's loose dressing
    PerfPart_People,  // host, show models, banker
    PerfPart_Reveal,  // the opening case, its prize and the flash
    PerfPart_Anim,    // animation clocks and skeleton poses
    PerfPart_Hud,      // the whole 2D pass
    PerfPart_Slabs,    // the filled panels the 2D text is read against
    PerfPart_Caption,  // the lower third's two lines
    PerfPart_Status,   // the two small corner lines, in the third font
    PerfPart_Heading,  // the Anton display face, which is outlined and large
    PerfPart_Aa,       // the RDP's coverage antialiasing
    // The second light. t3d lights per vertex on the RSP, so a fill light is
    // paid on every vertex of every model in shot -- the one thing in this
    // game's presentation charged by the vertex rather than by the pixel.
    // Switched off, the set goes back to the single warm key it had for its
    // whole life, which is also what says what the fill is buying.
    PerfPart_Light,
    // The tile sync before each atlas-window change. Fifty-two of them a frame,
    // one per case number and one per value-ladder entry, and each one drains
    // the RDP of primitives still reading that tile. Switching them off draws
    // the wrong thing -- that is the point of the sync -- so this exists only
    // to find out whether it is worth engineering around.
    PerfPart_TileSync,
    // Whether the HUD is drawn before the set rather than after it. On is the
    // shipping order; switching it off puts the 2D pass back where it was, so
    // the two can be measured against each other in one session. See
    // scene_begin_2d_depth for what the order is worth and why.
    PerfPart_HudEarly,

    // Four that price a pixel rather than remove a thing, so they read the
    // other way round: switched off, the frame draws something wrong on
    // purpose and the row says what the right thing was costing.
    //
    // The studio shell is eight triangles covering the screen and 3.8 ms of
    // RDP, which is three times what a 320x240 quad costs at one pixel per
    // cycle. Something per-pixel is paying for that, and these are the three
    // candidates: the depth buffer's read and write (six bytes a pixel with
    // the colour write, over 76 800 of them), the bilinear sampler, and the
    // dither. The fourth asks the same question of the case numbers, which
    // cost 1.8 ms for two thousand pixels -- so whatever they are, it is not
    // fill, and the per-copy tile window is the first suspect.
    PerfPart_ShellZ,    // off: the shell is drawn with no depth at all
    PerfPart_Filter,    // off: point sampling everywhere instead of bilinear
    PerfPart_Dither,    // off: no RGB dither
    PerfPart_NumWindow, // off: one atlas window for all 26 numbers

    // The full-screen colour clear, which is a fill-mode rectangle over every
    // pixel of the frame. If the shell covers the screen from every camera it
    // is pure waste; if it does not, switching it off shows three-frames-ago
    // through the gap, which is what this row is for.
    PerfPart_Clear,

    // Where the shell is drawn, and whether it writes depth.
    //
    // On: last, and depth-tested but not depth-writing, so every pixel of it
    // the set already covers is rejected before the colour write, and none of
    // its 76 800 pixels writes two bytes of depth that nobody reads. Off:
    // first and writing, which is where it was.
    PerfPart_ShellLast,

    // The order the set is drawn in. On: nearest first, so the depth test
    // rejects a covered pixel before it is written. Off: the order it grew in,
    // which is roughly back to front and therefore the worst one for a frame
    // that pays for every pixel twice over.
    //
    // Worth 1.5 ms of work on a PAL console, and almost none of it is RDP: the
    // busy counter barely moves while the CPU's blocked-on-RSP time falls by
    // the same 1.5 ms. A depth-rejected pixel still walks the RDP's pipeline,
    // so the unit still reads as busy -- what it stops doing is writing to
    // RDRAM, and everything upstream of that bus unblocks.
    PerfPart_FrontToBack,
    PerfPart_Count
} PerfPart;

void perf_init(void);

// Frame boundaries. `perf_frame_start` samples the RDP counters and is called
// once, immediately after a framebuffer is acquired; everything between two of
// them is one frame's worth of RCP work.
void perf_frame_start(void);
void perf_frame_end(void);

void perf_begin(PerfSeg seg);
void perf_end(PerfSeg seg);

// What the last averaging window measured. All times are microseconds per
// frame; the RDP figures are what the RCP's own counters saw over the same
// window, so `rdpBusyUs` against `frameUs` is the occupancy that says whether
// the frame is RDP-bound.
typedef struct
{
    uint32_t frameUs;
    // The frame with the wait for vsync taken out: what the console actually
    // did. Once a shot fits inside the refresh period the frame time is the
    // refresh period and nothing else, so this is the only figure that can
    // still tell an improvement from a coincidence.
    uint32_t workUs;
    uint32_t segUs[PerfSeg_Count];
    uint32_t rdpBusyUs; // DPC_CMD_BUSY: the closest thing to RDP activity there is
    // DPC_PIPE_BUSY, which is not the fill-rate number and was labelled as one
    // here for a while. n64brew's RDP_Interface has it: this counts from the
    // first command received by RDP DMA to the following SYNC_FULL, and keeps
    // counting while the RDP has nothing to do. So it is the gross span of the
    // drawing, not the work inside it -- and `pipe - busy` is therefore the
    // RDP's starvation gap, which is the one signal that separates a frame
    // that is short of fill from a frame that is short of commands.
    uint32_t rdpPipeUs;
    uint32_t rdpTmemUs; // RDP loading texture memory

    // What the CPU spent blocked rather than working, out of libdragon's own
    // accounting buckets.
    //
    // Worth having because the segment timers cannot tell the difference. They
    // say `Draw3D` is "issuing the set's draw commands (not executing them)",
    // and that is only true while the CPU stays ahead of the RSP. It was not
    // true for the whole life of this game until the HUD moved to the front of
    // the frame, the segment that grew was Draw3D, and nothing in the ROM
    // would have caught it a second time.
    uint32_t rspqUs; // blocked in rspq waiting for the RSP to drain a buffer
    uint32_t piUs;   // blocked on cartridge DMA, which is where the audio lives

    bool counters;      // false where the counters read zero (some emulators)
} PerfReport;

const PerfReport *perf_report(void);

// --- Switching parts of the set off ---------------------------------------

bool perf_part_enabled(PerfPart part);
const char *perf_part_name(PerfPart part);
void perf_part_set(PerfPart part, bool on);
void perf_part_toggle(PerfPart part);
void perf_parts_all(bool on);

// --- The sweep ------------------------------------------------------------
//
// Turning one thing off by hand and reading the overlay works, and it costs a
// person a minute per part with a controller in their hands in front of a
// television. The sweep does the same walk unattended: baseline, then each part
// alone, measuring a fixed window of frames each and printing a table over the
// cart's USB link at the end. One console run, every attribution.

void perf_sweep_start(void);
void perf_sweep_stop(void);
bool perf_sweep_running(void);
// What the sweep is doing now, for the overlay. Returns NULL when idle.
const char *perf_sweep_label(void);
// Advances the sweep. Called once a frame from the frame loop.
void perf_sweep_update(void);

// What the frame draws in 2D when the HUD is switched off.
//
// A console said the thing this exists to find out: with one throwaway glyph
// still drawn, the whole HUD costs 1.0 ms; with not one 2D primitive in the
// frame, 4.55 ms. So *entering* 2D costs three and a half milliseconds, and
// the RDP's busy counter goes DOWN by 2.8 ms when that glyph appears -- the
// unit is stalling, not working.
//
// These are the probes that bisect it. A filled rectangle enters 2D without
// touching a font; a glyph goes through rdpq_font, which replays a recorded
// block that uploads an atlas and ends in a sync.
typedef enum
{
    PerfProbe_None = 0,  // not one 2D primitive all frame
    PerfProbe_Rect,      // one rectangle, in fill mode
    PerfProbe_Sprite,    // one textured rectangle from an RGBA sprite
    PerfProbe_SpriteCI4, // the same, but paletted -- so a TLUT is loaded
    PerfProbe_Glyph,     // one character, through rdpq_font
    PerfProbe_GlyphTwo,  // two characters, so the fixed part shows against them
    PerfProbe_GlyphOther, // one character in a second font, a second atlas

    // The two probes that bisect what a glyph does and a sprite does not.
    //
    // rdpq_font draws its first glyph of an atlas by replaying a recorded rspq
    // block (rdpq_font.c: the atlas is uploaded inside rspq_block_begin/end and
    // run from rdpq_font_render_paragraph). Two things follow from that and
    // from nothing else in the 2D pass:
    //
    //   * a block is *called* on the RSP, which switches the command pointer
    //     away from the queue t3d has been filling, and
    //   * rspq_block_run resets rdpq's autosync tracking to "every resource is
    //     in use" (rdpq_internal.h __rdpq_tracking_state_reset), so the next
    //     state change emits SYNC_TILE, SYNC_LOAD and SYNC_PIPE together.
    //
    // These probes are those two halves on their own: a trivial recorded block
    // with one rectangle in it, and one rectangle behind all three syncs. If
    // the block probe costs what a glyph costs, the font is innocent and the
    // block call is the price; if the sync probe does, it is the drain.
    PerfProbe_Block,     // one rectangle, replayed from an rspq block
    PerfProbe_Syncs      // one rectangle, behind a full pipe/tile/load drain
} PerfProbe;

PerfProbe perf_hud_probe(void);

// Whether to draw one throwaway glyph at the very top of the frame, before the
// 3D pass has been given anything.
//
// The bisect says the first glyph of a frame costs four milliseconds and the
// second costs nothing, which reads as the font's atlas block having to wait
// for an RDP that the CPU has just run four milliseconds ahead of. If that is
// what it is, then paying it while the RDP still has an empty queue should
// cost nothing and make every later glyph the cheap kind. The clear at the
// start of the 3D pass wipes the glyph, so it is invisible either way.
bool perf_font_warmup(void);

// --- The overlay ----------------------------------------------------------
//
// Drawn by game_draw when the overlay is on. It owns the D-pad and A while it
// is up: this is a developer tool behind the one button the game does not
// otherwise use, and steering it with the buttons the game is played with is
// what makes it usable on a console rather than only in an emulator.

struct controller_data;
void perf_overlay_draw(void);
void perf_overlay_input(struct controller_data keys);

#endif // PERF_H
