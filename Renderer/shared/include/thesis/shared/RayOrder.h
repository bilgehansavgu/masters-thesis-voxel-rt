/* Side: Shared */
/* ============================================================================
 * READING ORDER: 2 / 38  (Prev: types.slang -> Next: OctNormal.cpp)
 * ============================================================================
 * PURPOSE:
 * Maps 2D image pixel `(x, y)` to its 1D index in the flat `gRays` and `gHits`
 * GPU buffers. Read by `camera_rays.slang` (writes rays), `shade*.slang` (reads
 * hits back into pixels), and C++ (when picking a pixel to inspect).
 * Tracers NEVER include this file — to every tracer, `gRays` is a flat 1D array!
 *
 * GPU HARDWARE CONCEPT — WARP COHERENCE (`ROWS` vs. `TILES`):
 * On NVIDIA GPUs, threads execute in lockstep groups of 32 called a WARP
 * (threads `0..31`, `32..63`, ...). All 32 threads in a warp share one program
 * counter and wait until the SLOWEST thread in the warp finishes!
 *   - `ROWS (0)`:
 *     Consecutive threads `0..31` map to a `32 x 1` horizontal strip of pixels.
 *     If a thin vertical edge crosses the strip, half the warp hits geometry and
 *     half misses into the sky, causing warp divergence.
 *   - `TILES (1)`:
 *     Divides the image into horizontal bands of 4 rows, split into `8 x 4` tiles
 *     (= 32 pixels = 1 exact warp!). Because an `8 x 4` 2D patch is much more
 *     spatially compact than a `32 x 1` line, all 32 rays in a warp point in very
 *     similar directions, traverse the same BVH/octree nodes, and hit the same
 *     voxel bricks in L1 cache!
 *   - Edge handling: `THESIS_RAY_ORDER_MIN` clamps partial tiles at the right and
 *     bottom edges so any `(width, height)` works with zero wasted buffer slots.
 * ============================================================================
 */
#ifndef THESIS_SHARED_RAY_ORDER_H
#define THESIS_SHARED_RAY_ORDER_H

#define THESIS_RAY_ORDER_ROWS 0
#define THESIS_RAY_ORDER_TILES 1

#define THESIS_TILE_WIDTH 8u
#define THESIS_TILE_HEIGHT 4u

#define THESIS_RAY_ORDER_MIN(a, b) ((a) < (b) ? (a) : (b))

/* The first row of the band of row y, and the first column of the block of column x. */
#define THESIS_TILE_BAND(y) ((y) - (y) % THESIS_TILE_HEIGHT)
#define THESIS_TILE_BLOCK(x) ((x) - (x) % THESIS_TILE_WIDTH)

/* The index in the ray list of pixel (x, y) of a width x height image. All values unsigned. */
#define THESIS_RAY_INDEX(order, x, y, width, height)                                                             \
    ((order) == THESIS_RAY_ORDER_TILES                                                                           \
         ? THESIS_TILE_BAND(y) * (width) +                                                                       \
               THESIS_TILE_BLOCK(x) * THESIS_RAY_ORDER_MIN(THESIS_TILE_HEIGHT, (height) - THESIS_TILE_BAND(y)) + \
               ((y) - THESIS_TILE_BAND(y)) * THESIS_RAY_ORDER_MIN(THESIS_TILE_WIDTH, (width) - THESIS_TILE_BLOCK(x)) + \
               ((x) - THESIS_TILE_BLOCK(x))                                                                      \
         : (y) * (width) + (x))

#endif
