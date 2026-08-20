#include "view_starting_box_selection.h"
#include "../../../audio/sound.h"
#include <rdpq.h>
#include "../../../fonts.h"
#include "../../../game.h"
#include "../../../rendering.h"
#include "../../../scene/scene.h"
#include "../../../ui/grid.h"
#include "../../../ui/panel.h"

// Draws the cursor over whichever case is selected, by projecting that case's
// position through the live camera. There is no screen-space grid any more:
// the cases are geometry, and where one lands on screen depends on where the
// camera is, which only the renderer knows.
void view_boxes_draw_cursor(ScreenPlayingState *pScreenState)
{
    const Studio *studio = game_studio();
    if (!studio) return;

    fm_vec3_t anchor;
    if (!studio_case_anchor(studio, pScreenState->cursorCell, &anchor)) return;

    float x, y;
    // False when the case is behind the camera, which is not an error: the
    // reveal and offer cameras look away from most of the board.
    if (!scene_project(&anchor, &x, &y)) return;

    // Roughly centred. Pixel Operator Bold is proportional, but every digit in
    // it is the same width, so a per-digit constant is exact for the only
    // strings this ever draws.
    const int number = pScreenState->cursorCell + 1;
    const int halfWidth = (number < 10) ? 4 : 8;
    const int labelX = (int)x - halfWidth;
    const int labelY = (int)y + CURSOR_LABEL_OFFSET_Y;

    // A caret over the number, pointing at the case it belongs to.
    //
    // The number alone is a small yellow figure among twenty-six small yellow
    // figures printed on the cases themselves, and on a wall of them the eye
    // has to hunt for it. Three stacked rules in the accent colour make an
    // arrowhead -- the only shape in this HUD that is not a word -- and cost
    // three flat rectangles about six pixels wide.
    const int caretX = (int)x;
    const int caretY = labelY + 3;
    // Note the +1 on both far edges: rdpq_fill_rectangle is exclusive there,
    // so a rule written x0..x1, y0..y0 is zero pixels tall and draws nothing at
    // all -- which is exactly what the first version of this caret did.
    for (int row = 0; row < CURSOR_CARET_ROWS; ++row)
    {
        const int half = CURSOR_CARET_ROWS - row;
        ui_panel_bar(caretX - half, caretY + row, caretX + half, caretY + row + 1);
    }

    rdpq_text_printf(NULL, FONT_SIZE_BODY, labelX, labelY, "^01%d", number);
}

// Moves the cursor over the cases still standing in the grid. Opened cases
// leave permanent holes, so the move has to step over them -- see
// grid_move_cursor_masked.
void view_boxes_move_cursor(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    const GridLayout layout = screen_playing_grid();

    bool selectable[NUM_BOXES];
    screen_playing_selectable(pScreenState, selectable);

    int cell = pScreenState->cursorCell;

    if (keys.c[0].up)         cell = grid_move_cursor_masked(&layout, cell, NUM_BOXES, GridMove_Up, selectable);
    else if (keys.c[0].down)  cell = grid_move_cursor_masked(&layout, cell, NUM_BOXES, GridMove_Down, selectable);
    else if (keys.c[0].left)  cell = grid_move_cursor_masked(&layout, cell, NUM_BOXES, GridMove_Left, selectable);
    else if (keys.c[0].right) cell = grid_move_cursor_masked(&layout, cell, NUM_BOXES, GridMove_Right, selectable);

    // Only when it actually moved. grid_move_cursor_masked returns the index
    // unchanged when the cursor is already on the only selectable cell, which
    // happens near the end of a game -- and a cursor sound hung off the button
    // press rather than the result fires on a dead input every time.
    if (cell != pScreenState->cursorCell)
    {
        sound_play(SoundFx_Tick);
    }

    pScreenState->cursorCell = cell;
}

void view_starting_box_selection_draw(ScreenPlayingState *pScreenState)
{
    if (!pScreenState) return;

    const bool pending = pScreenState->pendingBoxIndex >= 0;
    screen_playing_headline("PICK YOUR CASE", pending ? 1 : 0);

    if (pending)
    {
        rdpq_text_printf(NULL, FONT_SIZE_BODY, SCREEN_SAFE_LEFT, HEADLINE_LINE_BASE,
                         "^01Keeping case %d",
                         pScreenState->game.boxes[pScreenState->pendingBoxIndex].number);
    }

    view_boxes_draw_cursor(pScreenState);
}

void view_starting_box_selection_input(ScreenPlayingState *pScreenState, struct controller_data keys)
{
    if (!pScreenState) return;

    view_boxes_move_cursor(pScreenState, keys);

    // A highlights the case under the cursor. Committing it is the screen's
    // job, on Start, so the player can change their mind first.
    if (keys.c[0].A)
    {
        pScreenState->pendingBoxIndex = pScreenState->cursorCell;
        sound_play_at(SoundFx_Blip, 0.92f, 0.9f);
    }
}
