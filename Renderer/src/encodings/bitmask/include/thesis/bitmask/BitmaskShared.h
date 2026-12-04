/* Side: Shared */
/* ============================================================================
 * READING ORDER: FILE 16A (Uncompressed Bitmask Baseline Encoding)
 * ============================================================================
 * PURPOSE:
 * Shared bit layout and descriptor bindings (slots 9..13) for the `bitmask`
 * baseline encoding — NOT the 2012 format!
 *
 * WHY THIS BASELINE EXISTS IN THE THESIS:
 * To measure whether the 2012 column/RLE format actually saves memory and runs
 * faster than storing raw 1-bit-per-voxel occupancy bitmasks directly!
 *   - Raw occupancy memory per N^3 brick = `N^3 / 8` bytes:
 *       * N = 8  ->   64 B  (smaller than 2012 split's 128 B cell grid!)
 *       * N = 16 ->  512 B  (tied with 2012 split's 512 B cell grid!)
 *       * N = 32 -> 4096 B  (2x larger than 2012 split's 2048 B cell grid!)
 *   - Columns always run along X (`height = x`, `u = y`, `v = z`), so the N bits
 *     of column `(u, v)` are ALREADY contiguous inside `VoxelBrick::occupancy`!
 *   - Normals are stored compactly (only for filled voxels!) in binding 13,
 *     indexed via N 16-bit `rowCounts` prefix sums (binding 12) + `popcount`!
 *
 * Notice also `ARCHITECTURE.md` §1.7: because only the `bitmask` plugin reads
 * these numbers, this shared header lives INSIDE `src/encodings/bitmask/include/`
 * rather than in global `shared/`!
 * ============================================================================
 */
#ifndef THESIS_BITMASK_SHARED_H
#define THESIS_BITMASK_SHARED_H

/* Bindings of the primitive kind, inside THESIS_BINDING_PRIMITIVE_DATA_FIRST .. _LAST. */
#define THESIS_BINDING_BITMASK_HEADER 9      /* one BitmaskModelHeader */
#define THESIS_BINDING_BITMASK_TABLE 10      /* one BitmaskBrickRecord per brick */
#define THESIS_BINDING_BITMASK_MASKS 11      /* one occupancy bit per voxel */
#define THESIS_BINDING_BITMASK_ROW_COUNTS 12 /* 16-bit words: filled voxels before each row of cells */
#define THESIS_BINDING_BITMASK_NORMALS 13    /* 16-bit words: one normal per filled voxel */

/* BitmaskBrickRecord.position: brick coordinate x in bits 0..9, y in 10..19, z in 20..29. */
#define THESIS_BITMASK_COORDINATE_BITS 10
#define THESIS_BITMASK_COORDINATE_MASK 0x3FF

#endif
