/* Side: Shared */
/* ============================================================================
 * READING ORDER: FILE 14 (Bit Layout of the 2012 Brick Format + Min/Max Mipmap)
 * ============================================================================
 * PURPOSE:
 * The ONLY place where the bit masks, bit shifts, and descriptor bindings
 * (slots 9..14) of the 2012 brick format are defined. Read identically by the
 * C++ encoder (`Brick2012Encoding.cpp`) and GPU shaders (`brick2012*.slang`).
 *
 * ----------------------------------------------------------------------------
 * 1. PRIMARY GRID CELLS (N x N cells per brick; bits 0..1 = cell kind)
 * ----------------------------------------------------------------------------
 *   INLINE layout (`brick2012_inline`, 32-bit cell):
 *     EMPTY   (00): [ 00..00                                                  | 00 ]
 *     HEIGHT  (01): [ unused(8b) | 16-bit normal (bits 8..23) | height(6b)    | 01 ]
 *     POINTER (10): [ 30-bit indirection word offset (bits 2..31)             | 10 ]
 *     Indirection (per POINTER column): [run_0..run_k (16b)] [normal_0..normal_m (16b)]
 *
 *   SPLIT layout (`brick2012_split`, 16-bit cell — HALF the width of inline!):
 *     EMPTY   (00): [ 00..00                        | 00 ]
 *     HEIGHT  (01): [ unused(8b)     | height(6b)   | 01 ]
 *     POINTER (10): [ 14-bit offset (bits 2..15)    | 10 ]
 *     Indirection: first N words = row prefix sums (#HEIGHT cells in rows 0..v-1);
 *                  then per POINTER column: [firstNormal(16b)] [run_0..run_k (16b)].
 *     Attributes (binding 13): all HEIGHT normals in cell order, then all POINTER normals.
 *
 * ----------------------------------------------------------------------------
 * 2. 16-BIT RUN WORD (in `indirection` buffer)
 * ----------------------------------------------------------------------------
 *   bits 0..5  (6b): `start` height (0..63)
 *   bits 6..11 (6b): `length - 1` (encodes lengths 1..64)
 *   bit  12    (1b): `THESIS_RUN_LAST_BIT` (1 on the last run of the column)
 *
 * ----------------------------------------------------------------------------
 * 3. 2D MIN/MAX HEIGHT MIPMAP (binding 14, `_mip` variants — Reichl et al. §4.1)
 * ----------------------------------------------------------------------------
 *   A 2D quadtree pyramid over the brick's N x N primary grid with `log2(N) - 1`
 *   levels (`L = 1 .. log2(N) - 1`). Level L covers `(N >> L) x (N >> L)` squares,
 *   where each cell summarizes a `2^L x 2^L` square of columns in 16 bits:
 *     bits 0..5:  `lowest`  filled voxel height anywhere in the `2^L x 2^L` square
 *     bits 6..11: `highest` filled voxel height anywhere in the `2^L x 2^L` square
 *     Empty square sentinel (`THESIS_MIP_EMPTY = 0x3F`): `lowest = 63, highest = 0`.
 *   Total 16-bit words per brick = `(N^2 / 4) + (N^2 / 16) + ... + 4 = (N^2 - 4) / 3`:
 *     - N = 8  ->  20 words (40 B/brick)
 *     - N = 16 ->  84 words (168 B/brick)
 *     - N = 32 -> 340 words (680 B/brick)
 *   Because every brick has the EXACT same mipmap word count, brick `b` starts at
 *   `b * THESIS_MIP_CELLS_OF_BRICK(N)` where `b = BrickRecord.cellBase / (N * N)`!
 *   That works seamlessly even when a brick is split into multiple leaf primitives
 *   (all leaves of brick `b` share a copy of brick `b`'s `BrickRecord`!).
 * ============================================================================
 */
#ifndef THESIS_SHARED_BRICK2012_H
#define THESIS_SHARED_BRICK2012_H

/* Bindings of the 2012 primitive kinds, inside THESIS_BINDING_PRIMITIVE_DATA_FIRST .. _LAST. */
#define THESIS_BINDING_BRICK_HEADER 9       /* one BrickModelHeader */
#define THESIS_BINDING_BRICK_TABLE 10       /* one BrickRecord per brick */
#define THESIS_BINDING_BRICK_CELLS 11       /* the primary grid cells of all bricks */
#define THESIS_BINDING_BRICK_INDIRECTION 12 /* 16-bit words: the runs of columns with more than one voxel */
#define THESIS_BINDING_BRICK_ATTRIBUTES 13  /* split layout only: one 16-bit normal per voxel */
#define THESIS_BINDING_BRICK_MIPMAP 14      /* encodings with mipmap only: 16-bit min/max mipmap cells */

#define THESIS_BRICK_LAYOUT_INLINE 1
#define THESIS_BRICK_LAYOUT_SPLIT 2

#define THESIS_CELL_KIND_MASK 0x3
#define THESIS_CELL_EMPTY 0
#define THESIS_CELL_HEIGHT 1
#define THESIS_CELL_POINTER 2

#define THESIS_CELL_HEIGHT_SHIFT 2
#define THESIS_CELL_HEIGHT_MASK 0x3F
#define THESIS_CELL_NORMAL_SHIFT 8 /* inline layout only */
#define THESIS_CELL_NORMAL_MASK 0xFFFF

#define THESIS_CELL_OFFSET_SHIFT 2
#define THESIS_CELL_OFFSET_MAX_INLINE 0x3FFFFFFF /* 30 bits */
#define THESIS_CELL_OFFSET_MAX_SPLIT 0x3FFF      /* 14 bits */

#define THESIS_RUN_START_MASK 0x3F
#define THESIS_RUN_LENGTH_SHIFT 6
#define THESIS_RUN_LENGTH_MASK 0x3F
#define THESIS_RUN_LAST_BIT 0x1000

#define THESIS_MIP_LOW_MASK 0x3F
#define THESIS_MIP_HIGH_SHIFT 6
#define THESIS_MIP_HIGH_MASK 0x3F
#define THESIS_MIP_EMPTY 0x3F /* lowest 63, highest 0 */
/* Mipmap cells of one brick with N = n, and the index of the first cell of level `level` among them. */
#define THESIS_MIP_CELLS_OF_BRICK(n) (((n) * (n) - 4) / 3)
#define THESIS_MIP_LEVEL_START(n, level) \
    (((n) * (n) - ((n) >> ((level) - 1)) * ((n) >> ((level) - 1))) / 3)

/* BrickRecord.position: brick coordinate x in bits 0..9, y in 10..19, z in 20..29, primary axis in 30..31. */
#define THESIS_BRICK_COORDINATE_BITS 10
#define THESIS_BRICK_COORDINATE_MASK 0x3FF
#define THESIS_BRICK_AXIS_SHIFT 30

#endif
