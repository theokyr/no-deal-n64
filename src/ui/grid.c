#include "grid.h"

#include <stddef.h>

#include "../rendering.h"

bool grid_cell_position(const GridLayout *layout, int index, int *x, int *y)
{
    if (!layout || !x || !y) return false;
    if (index < 0 || index >= layout->numRows * layout->numCols) return false;

    int totalWidth = layout->numCols * (layout->cellWidth + layout->gap) - layout->gap;
    int totalHeight = layout->numRows * (layout->cellHeight + layout->gap) - layout->gap;

    int leftOffset = (SCREEN_WIDTH - totalWidth) / 2;
    int topOffset = (SCREEN_HEIGHT - totalHeight) / 2;

    int row = index / layout->numCols;
    int col = index % layout->numCols;

    *x = leftOffset + col * (layout->cellWidth + layout->gap);
    *y = topOffset + row * (layout->cellHeight + layout->gap);
    return true;
}

int grid_move_cursor(const GridLayout *layout, int index, int cellCount, GridMove move)
{
    return grid_move_cursor_masked(layout, index, cellCount, move, NULL);
}

// One step, with no regard for whether the destination is selectable. Wraps at
// the edges of the grid.
static int grid_step(const GridLayout *layout, int index, GridMove move)
{

    const int numRows = layout->numRows;
    const int numCols = layout->numCols;

    const int row = index / numCols;
    const int col = index % numCols;
    int next = index;

    switch (move)
    {
    case GridMove_Up:
        next = (row > 0) ? index - numCols : (numRows - 1) * numCols + col;
        break;
    case GridMove_Down:
        next = (row < numRows - 1) ? index + numCols : col;
        break;
    case GridMove_Left:
        next = (col > 0) ? index - 1 : row * numCols + (numCols - 1);
        break;
    case GridMove_Right:
        next = (col < numCols - 1) ? index + 1 : row * numCols;
        break;
    }

    return next;
}

int grid_move_cursor_masked(const GridLayout *layout, int index, int cellCount,
                            GridMove move, const bool *selectable)
{
    if (!layout) return index;
    if (layout->numRows <= 0 || layout->numCols <= 0) return index;

    // Bounded by the number of cells, so a board with nothing selectable on it
    // terminates instead of walking the wrap for ever.
    const int limit = layout->numRows * layout->numCols;
    int next = index;

    for (int step = 0; step < limit; ++step)
    {
        next = grid_step(layout, next, move);

        // Cells past the end of the board hold no box: a 4x7 grid has two
        // spare cells when there are only 26. Step over them rather than
        // stopping, so a move can cross the ragged end of the last row.
        if (next < 0 || next >= cellCount) continue;
        if (!selectable || selectable[next]) return next;
    }

    return index;
}
