// ============================================================================
// READING ORDER: 17 / 38  (Prev: brick2012.slang -> Next: brick2012_split.slang)
// ============================================================================
// PURPOSE:
// `InlineLayout : IBrickLayout` — tells `brick2012.slang` how to unpack the
// 32-bit inline cell layout (used by `brick2012_inline` and `brick2012_inline_mip`):
//   - 1 cell = 1 full 32-bit `uint` in `gBrickCells`
//   - HEIGHT normal sits right inside bits 8..23 of the cell (instant O(1) read!)
//   - POINTER normals sit immediately after the column's `runCount` run words in
//     `gBrickIndirection`.
// ============================================================================

import brick2012;
#include "thesis/shared/Brick2012.h"

public struct InlineLayout : IBrickLayout
{
    // A cell is one 32-bit word.
    public static uint cell(BrickRecord brick, uint index)
    {
        return gBrickCells[brick.cellBase + index];
    }

    // A pointer cell holds the offset of the run words of its column.
    public static uint firstRunWord(BrickRecord brick, uint cell)
    {
        return brick.indirectionBase + (cell >> THESIS_CELL_OFFSET_SHIFT);
    }

    // The normal is in the cell, next to the height.
    public static uint heightCellNormal(BrickRecord brick, uint brickSize, uint index, uint cell)
    {
        return (cell >> THESIS_CELL_NORMAL_SHIFT) & THESIS_CELL_NORMAL_MASK;
    }

    // The normals of a column follow its run words, one for each voxel.
    public static uint pointerCellNormal(BrickRecord brick, uint cell, uint runCount, uint voxel)
    {
        return word16(gBrickIndirection, firstRunWord(brick, cell) + runCount + voxel);
    }
};
