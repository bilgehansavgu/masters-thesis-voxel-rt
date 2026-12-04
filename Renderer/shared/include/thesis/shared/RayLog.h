/* Side: Shared */
/* ============================================================================
 * OPTIONAL REFERENCE (outside the 38-file core reading order)
 * ============================================================================
 * PURPOSE:
 * Defines the binary event format for the GPU Ray Log (bound at slot 16 ONLY
 * in `.counting.spv` shaders). Lets the Ray Inspector (or `--inspect x y`)
 * record the exact sequence of steps taken by ONE chosen ray on the GPU!
 *
 * HOW THE RING-LIKE LOG BUFFER WORKS:
 * The buffer holds 4096 `RayLogEntry` records (32 bytes each = 128 KiB total):
 *   - Entry 0 (Header):
 *       CPU writes `kind = targetRayIndex` (or `THESIS_LOG_NO_RAY` to disable)
 *       and sets `a = 0, b = 0`.
 *       As the chosen ray executes, `work.slang` appends steps to entries `1..4095`,
 *       storing `a = writtenCount` and `b = overflowCount`.
 *   - Entries `1..4095` (Events):
 *       Every tracer logs outer search steps with ONE shared kind
 *       (`THESIS_LOG_STRUCTURE_STEP`), and `ITracer::describeStructureStep()`
 *       interprets `a..d` into human-readable text without leaking tracer names!
 *       Inside a brick, `brick2012.slang` / `brick2012_mipmap.slang` log
 *       `MIPMAP`, `CELL`, `RUN`, and `VOXEL_HIT` events.
 * ============================================================================
 */
#ifndef THESIS_SHARED_RAY_LOG_H
#define THESIS_SHARED_RAY_LOG_H

#define THESIS_RAY_LOG_CAPACITY 4095 /* steps; with the header 4096 entries, 128 KiB */
#define THESIS_LOG_NO_RAY 0xFFFFFFFF

/* A step through the search structure of the tracer. a to d mean what the tracer says: its shader
 * names them, and ITracer::describeStructureStep turns them into text. t: where the step begins
 * along the ray, a distance whose point lies in the cell or node of the step; THESIS_LOG_NEVER if
 * the ray does not enter the box of the node (a BVH child that the ray misses). One kind for every
 * tracer, so code outside the tracer counts the steps without knowing the tracer. The hardware
 * tracer writes none: the GPU does not tell which nodes of its BVH a ray visits. */
#define THESIS_LOG_STRUCTURE_STEP 1
#define THESIS_LOG_NEVER 3.0e38 /* t of a step that the ray never reaches */

/* The primitives. */
#define THESIS_LOG_PRIMITIVE 4   /* a: the primitive (for a voxel model: the brick) that the ray is tested against; no t */
#define THESIS_LOG_CLOSER_HIT 5  /* a: the primitive; t: the distance of its hit. It is the closest hit so far. */
#define THESIS_LOG_RESULT 6      /* the end: a: primitive or 0xFFFFFFFF (miss), b: face, c: attributes; t: distance */

/* Steps inside a brick. */
#define THESIS_LOG_MIPMAP 7      /* a: level L; b, c: the first cell (u, v) of the square of 2^L x 2^L cells;
                                    d: lowest, e: highest filled voxel of the square (d > e: empty);
                                    f: 1 the ray passes by and the walk skips the square, 0 the walk goes one level down */
#define THESIS_LOG_CELL 8        /* a, b: the cell (u, v); c: its kind (THESIS_CELL_* in Brick2012.h);
                                    d, e: for a height cell, the voxel from d to e (e = d + 1) */
#define THESIS_LOG_RUN 9         /* a: the first voxel of the run, b: its number of voxels, c: 1 if the ray meets it */
#define THESIS_LOG_VOXEL_HIT 10  /* a, b: the cell (u, v); c: the height of the voxel; d: the face (0..5); t: distance */

#endif
