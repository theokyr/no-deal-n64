#include "panel.h"

#include <libdragon.h>

#include "../perf.h"
#include "../rendering.h"
#include "../scene/scene.h"

// Near-black with a blue cast, so a panel sits inside the studio's palette
// rather than on top of it.
#define PANEL_COLOR RGBA32(10, 12, 28, 0xFF)
// The show's own gold, and the only saturated colour in the 2D layer.
#define PANEL_ACCENT_COLOR RGBA32(226, 180, 62, 0xFF)
#define PANEL_ACCENT_HEIGHT 2

// How deep we are inside a ui_panel_group. Zero means each call brackets its
// own render-mode change; anything else means the group already has.
static int groupDepth = 0;

void ui_panel_group_begin(void)
{
    if (groupDepth++ == 0) scene_slab_begin();
}

void ui_panel_group_end(void)
{
    if (groupDepth > 0 && --groupDepth == 0) scene_slab_end();
}

static void panel_begin(void)
{
    if (groupDepth == 0) scene_slab_begin();
}

static void panel_end(void)
{
    if (groupDepth == 0) scene_slab_end();
}

void ui_panel(int x0, int y0, int x1, int y1)
{
    if (!perf_part_enabled(PerfPart_Slabs)) return;
    panel_begin();
    scene_slab_at(x0, y0, x1, y1, PANEL_COLOR);
    panel_end();
}

void ui_panel_accent(int x0, int y0, int x1, int y1)
{
    if (!perf_part_enabled(PerfPart_Slabs)) return;
    panel_begin();
    scene_slab_at(x0, y0, x1, y1, PANEL_COLOR);
    scene_slab_at(x0, y0, x1, y0 + PANEL_ACCENT_HEIGHT - 1, PANEL_ACCENT_COLOR);
    panel_end();
}

void ui_panel_bar(int x0, int y0, int x1, int y1)
{
    if (!perf_part_enabled(PerfPart_Slabs)) return;
    panel_begin();
    scene_slab_at(x0, y0, x1, y1, PANEL_ACCENT_COLOR);
    panel_end();
}

void ui_panel_frame(int x0, int y0, int x1, int y1, int thickness)
{
    if (!perf_part_enabled(PerfPart_Slabs)) return;
    if (thickness < 1) thickness = 1;

    panel_begin();
    scene_slab_at(x0, y0, x1, y0 + thickness, PANEL_COLOR);
    scene_slab_at(x0, y1 - thickness, x1, y1, PANEL_COLOR);
    scene_slab_at(x0, y0, x0 + thickness, y1, PANEL_COLOR);
    scene_slab_at(x1 - thickness, y0, x1, y1, PANEL_COLOR);
    panel_end();
}

void ui_prompt_bar(void)
{
    ui_panel_accent(0, screen_bottom_y(UI_PROMPT_BAR_HEIGHT), SCREEN_WIDTH - 1,
                    screen_bottom_y(1));
}
