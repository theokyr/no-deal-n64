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

    int glyphX[UI_PROMPT_MAX];
    int pen = x;

    // Pass one: the words, which is also what decides where the glyphs go. The
    // style is set through the layout parameters rather than with a "^02"
    // escape so that a label is never handled as a format string.
    const rdpq_textparms_t parms = {.style_id = FONT_STYLE_DIM};
    for (int i = 0; i < count; ++i)
    {
        glyphX[i] = pen;
        pen += UI_GLYPH_SIZE;

        const char *label = items[i].label;
        if (label && label[0])
        {
            pen += GLYPH_LABEL_GAP;
            const int bytes = (int)strlen(label);
            // advance_x is relative to where the text started, not absolute.
            const rdpq_textmetrics_t metrics =
                rdpq_text_printn(&parms, FONT_SIZE_SMALL, pen, y, label, bytes);
            pen += (int)metrics.advance_x;
        }
        pen += ITEM_GAP;
    }

    // Pass two: one upload for the whole row, then a rectangle per glyph.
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
        draw_glyph_cell(glyphX[i], y - GLYPH_BASELINE_LIFT, items[i].button);
    }
}
