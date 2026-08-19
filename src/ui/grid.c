#include "grid.h"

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
    if (!layout) return index;

    const int numRows = layout->numRows;
    const int numCols = layout->numCols;
    if (numRows <= 0 || numCols <= 0) return index;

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

    // Refuse moves onto cells that hold no box.
    if (next < 0 || next >= cellCount) return index;
    return next;
}
