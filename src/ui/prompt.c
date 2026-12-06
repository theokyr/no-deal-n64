#include "prompt.h"

#include <string.h>

#include <libdragon.h>
#include <rdpq.h>
#include <rdpq_sprite.h>
#include <rdpq_tex.h>

#include "../fonts.h"
#include "../scene/scene.h"

// The atlas, loaded once. NULL is survivable: the labels still draw, so a
// missing sprite costs the pictures and not the prompt.
static sprite_t *glyphs = NULL;

// Gaps, in pixels, all measured against the 8px face the labels are drawn in.
#define GLYPH_LABEL_GAP 3 // between a glyph and its own word
#define ITEM_GAP 12       // between one prompt and the next

// Where a 12px glyph sits relative to a text baseline. The small face is eight
// pixels tall and sits above the baseline, so a glyph centred on it starts ten
// pixels up and hangs two below -- which puts the middle of the button on the
// middle of the word rather than on the line under it.
#define GLYPH_BASELINE_LIFT 10

void ui_prompt_init(void)
{
    if (glyphs) return;
    glyphs = sprite_load("rom://buttons.sprite");
    if (!glyphs) debugf("ui: failed to load rom://buttons.sprite\n");
}

void ui_prompt_free(void)
{
    if (!glyphs) return;
    sprite_free(glyphs);
    glyphs = NULL;
}

// One cell of the atlas, drawn from a tile the caller has already uploaded.
static void draw_glyph_cell(int x, int y, UiButton button)
{
    const int s = (button % UI_GLYPH_COLUMNS) * UI_GLYPH_SIZE;
    const int t = (button / UI_GLYPH_COLUMNS) * UI_GLYPH_SIZE;
    rdpq_texture_rectangle(TILE0, x, y, x + UI_GLYPH_SIZE, y + UI_GLYPH_SIZE, s, t);
}

void ui_prompt_glyph(int x, int y, UiButton button)
{
    if (!glyphs || button < 0 || button >= UiButton_Count) return;
    scene_2d_restore();
    rdpq_sprite_upload(TILE0, glyphs, NULL);
    draw_glyph_cell(x, y, button);
}

void ui_prompt_row(int x, int y, const UiPrompt *items, int count)
{
    if (!items || count <= 0) return;
    if (count > UI_PROMPT_MAX) count = UI_PROMPT_MAX;

    // One text call for the whole row, laid out on fixed columns.
    //
    // It used to be one call per label, positioned from the pen advance the
    // previous one returned, which is exact and expensive: every rdpq_text_*
    // call replays rdpq_font's atlas block, and a block replayed with anything
    // queued for the RDP waits for it. That is the mechanism in
    // docs/v2-performance.md section 6a, in miniature and once per label -- and
    // on a PAL console it was part of the menu's 2D pass costing up to seven
    // milliseconds of a twenty millisecond frame.
    //
    // Fixed columns cost the exactness and buy the call count, and they read
    // better anyway: the prompts line up between beats instead of shuffling
    // sideways as the words change. UI_PROMPT_COLUMN is wide enough for the
    // longest label in the game ("NO DEAL", about thirty-seven pixels) plus a
    // glyph and its gap.
    char line[UI_PROMPT_MAX * 12];
    int16_t tabstops[UI_PROMPT_MAX];
    int used = 0;
    int stops = 0;

    for (int i = 0; i < count; ++i)
    {
        const char *label = items[i].label;
        if (i > 0)
        {
            if (used + 1 >= (int)sizeof(line)) break;
            line[used++] = '\t';
            // A tab stop is measured from where the text started, and the text
            // starts one glyph and a gap into the row.
            tabstops[stops++] = (int16_t)(i * UI_PROMPT_COLUMN + UI_GLYPH_SIZE + GLYPH_LABEL_GAP);
        }
        for (const char *c = label; c && *c; ++c)
        {
            if (used + 1 >= (int)sizeof(line)) break;
            line[used++] = *c;
        }
    }
    line[used] = '\0';
    tabstops[stops] = 0;

    const rdpq_textparms_t parms = {
        .style_id = FONT_STYLE_DIM,
        .indent = UI_GLYPH_SIZE + GLYPH_LABEL_GAP,
        .tabstops = tabstops,
    };
    rdpq_text_printn(&parms, FONT_SIZE_SMALL, x, y, line, used);

    // Then one upload for the whole row, and a rectangle per glyph.
    //
    // The mode reset is load-bearing rather than defensive. rdpq_font has just
    // left its own combiner behind -- a monochrome face is the style's colour
    // multiplied by the glyph's alpha -- and a sprite drawn under it comes out
    // as a flat silhouette in that colour. The first version of this drew ten
    // perfectly shaped grey buttons.
    if (!glyphs) return;
    scene_2d_restore();
    rdpq_sprite_upload(TILE0, glyphs, NULL);
    for (int i = 0; i < count; ++i)
    {
        draw_glyph_cell(x + i * UI_PROMPT_COLUMN, y - GLYPH_BASELINE_LIFT, items[i].button);
    }
}
