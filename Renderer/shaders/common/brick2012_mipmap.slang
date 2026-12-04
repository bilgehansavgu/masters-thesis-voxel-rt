// ============================================================================
// READING ORDER: 19 / 38  (Prev: brick2012_split.slang -> Next: bitmask/primitive.slang)
// ============================================================================
// PURPOSE:
// `StoredMipmap : IBrickMipmap` — reads 16-bit `[lowest, highest]` height bounds
// from `gBrickMipmap` (binding 14) for `brick2012_inline_mip` / `brick2012_split_mip`.
//
// LEAF-BOX TRICK (line 24):
// Notice `const uint brickNumber = brick.cellBase / (brickSize * brickSize);`!
// When a brick is split into sub-brick leaves (`leafSize < N`), `primitiveId` is
// the LEAF index, NOT the brick index — so using `primitiveId` directly would
// index the wrong mipmap! Computing `brickNumber` from `brick.cellBase` works for
// BOTH whole bricks AND sub-brick leaves with zero extra fields in `BrickRecord`!
// ============================================================================

import brick2012;
#include "thesis/shared/Bindings.h"
#include "thesis/shared/Brick2012.h"

// 16-bit mipmap cells, two in each 32-bit word. Every brick has the same number of them.
[[vk::binding(THESIS_BINDING_BRICK_MIPMAP, 0)]]
StructuredBuffer<uint> gBrickMipmap;

public struct StoredMipmap : IBrickMipmap
{
    public static uint topLevel(BrickModelHeader header)
    {
        return header.mipmapLevels;
    }

    public static uint cell(BrickRecord brick, uint brickSize, uint level, uint2 position)
    {
        // The number of the brick, not of the primitive: the leaves of a brick are several
        // primitives with one mipmap. Every brick has N * N cells, so the cell base counts bricks.
        const uint brickNumber = brick.cellBase / (brickSize * brickSize);
        const uint cellsOfBrick = THESIS_MIP_CELLS_OF_BRICK(brickSize);
        const uint levelStart = THESIS_MIP_LEVEL_START(brickSize, level);
        const uint index = levelStart + position.x + (brickSize >> level) * position.y;
        return word16(gBrickMipmap, brickNumber * cellsOfBrick + index);
    }
};
