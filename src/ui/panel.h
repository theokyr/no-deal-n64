#ifndef UI_PANEL_H
#define UI_PANEL_H

// The flat panels every screen reads its text against.
//
// The set is dark, but it is not evenly dark, and a caption over a lit floor
// is unreadable in exactly the places it matters. This is the one place that
// decides what a panel looks like, and the one place that knows a panel is not
// a fill rectangle: the 2D pass runs *before* the set and claims depth, so a
// panel drawn in fill mode writes no depth whatever the Z bits say and the set
// paints straight over it. scene_slab picks the right one for the order in
// force; going through here is what stops a screen hand-rolling the wrong one.
//
// It is gated by PerfPart_Slabs, so the profiler can price every panel in the
// game at once.

// Several panels for one render-mode change. Every ui_panel* call between a
// begin and an end shares the setup, which matters because the setup is the
// expensive half: see scene_slab_begin. Nests, so a helper that groups
// internally is safe to call inside a group.
void ui_panel_group_begin(void);
void ui_panel_group_end(void);

void ui_panel(int x0, int y0, int x1, int y1);

// The same, with a bright rule along its top edge. A lower third reads as a
// broadcast graphic rather than as a dark rectangle almost entirely because of
// that one line.
void ui_panel_accent(int x0, int y0, int x1, int y1);

// A solid rule in the accent colour and nothing else. For a selection marker,
// which wants to be exactly where it is put -- an arrow drawn as two glyphs of
// a proportional face lands differently in every font and has to be nudged by
// hand every time one changes.
void ui_panel_bar(int x0, int y0, int x1, int y1);

// A hollow rectangle: four rules, and nothing in the middle.
//
// A panel drawn behind an opaque sprite is fill nobody sees, and fill is not
// free here -- the 2D pass runs before the set and claims depth, which means
// standard mode with a flat combiner rather than fill mode, at four times the
// cost. A frame around a 64x64 portrait is eight hundred pixels; the panel it
// replaces is four thousand nine hundred.
void ui_panel_frame(int x0, int y0, int x1, int y1, int thickness);

// The strip a screen's button prompts are drawn on, against the bottom edge:
// the same height, colour and gold rule as the playing screen's lower third,
// so that the four screens agree about where the controls live.
#define UI_PROMPT_BAR_HEIGHT 30
#define UI_PROMPT_BAR_BASELINE 12
void ui_prompt_bar(void);

#endif // UI_PANEL_H
