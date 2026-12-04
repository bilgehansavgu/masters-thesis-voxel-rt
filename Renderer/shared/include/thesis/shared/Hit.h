/* Side: Shared */
/* ============================================================================
 * OPTIONAL REFERENCE (outside the 38-file core reading order)
 * ============================================================================
 * PURPOSE:
 * Shared C++ / Slang bit definitions for `Hit.attributes` and `RayWork.hitCell`.
 *
 * 1. `Hit.attributes` (32-bit unsigned integer written ONCE per ray after the
 *    closest hit is known):
 *    - bits 0..15 (`THESIS_HIT_NORMAL_MASK = 0xFFFF`):
 *      16-bit octahedral-encoded surface normal (see `OctNormal.h` / `normals.slang`).
 *    - bit 16 (`THESIS_HIT_HAS_NORMAL = 0x10000`):
 *      1 for voxel encodings that store per-voxel normals; 0 for plain boxes
 *      (which shade using their geometric cube face normal instead).
 *
 * 2. `RayWork.hitCell` (Reproduces Figure 7 of Reichl et al. 2012, Key 9):
 *    Records what kind of primary-grid column produced the ray's winning hit:
 *    - 0 (`NONE`):         Miss, or primitive kind without primary-grid columns
 *    - 1 (`HEIGHT`):       Green — column has exactly 1 filled voxel
 *    - 2 (`ONE_RUN`):      Blue  — `POINTER` column with 1 contiguous run of voxels
 *    - 3 (`SEVERAL_RUNS`): Red   — `POINTER` column with 2+ separate runs
 * ============================================================================
 */
#ifndef THESIS_SHARED_HIT_H
#define THESIS_SHARED_HIT_H

#define THESIS_HIT_NORMAL_MASK 0xFFFF
#define THESIS_HIT_HAS_NORMAL 0x10000

#define THESIS_HIT_CELL_NONE 0         /* no hit, or the primitive kind has no cells */
#define THESIS_HIT_CELL_HEIGHT 1       /* a height cell: one voxel in the column */
#define THESIS_HIT_CELL_ONE_RUN 2      /* a pointer cell with one run of several voxels */
#define THESIS_HIT_CELL_SEVERAL_RUNS 3 /* a pointer cell with more than one run */

#endif
