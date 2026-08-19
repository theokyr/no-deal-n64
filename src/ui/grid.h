#ifndef UI_GRID_H
#define UI_GRID_H

#include <stdbool.h>

// Screen-space layout for a centred grid of cells.
//
// Box positions used to be stored on the box data itself, which meant the rules
// carried pixel coordinates. They are computed here instead, from the cell
// index, so the same box can be laid out differently per phase (the selection
// grid is 4x7, the in-play grid is 5x5) with no state to keep in sync.
typedef struct
{
    int numRows;
    int numCols;
    int cellWidth;
    int cellHeight;
    int gap;
} GridLayout;

// Pixel position of a cell. Returns false if the index is outside the grid, in
// which case x and y are untouched.
bool grid_cell_position(const GridLayout *layout, int index, int *x, int *y);

// Moves a cursor one step, wrapping at the edges. Returns the new index.
// Cells beyond `cellCount` do not exist (a 4x7 grid has two spare cells when
// there are only 26 boxes), and moves onto them are refused.
typedef enum
{
    GridMove_Up,
    GridMove_Down,
    GridMove_Left,
    GridMove_Right
} GridMove;

int grid_move_cursor(const GridLayout *layout, int index, int cellCount, GridMove move);

#endif // UI_GRID_H
