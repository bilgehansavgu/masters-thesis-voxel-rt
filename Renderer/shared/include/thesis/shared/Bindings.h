/* Side: Shared */
/* ============================================================================
 * READING ORDER: FILE 1A (Part 1: Architecture & Shared CPU/GPU Contracts)
 * ============================================================================
 * PURPOSE:
 * The single source of truth for Vulkan Descriptor Binding slots (numbered
 * connection ports in Descriptor Set 0 between C++ GPU buffers and Slang
 * shaders). Included verbatim by BOTH C++ and Slang, so this file contains
 * ONLY `#define` macros and `/* ... * /` comments.
 *
 * ARCHITECTURE RULE (`ARCHITECTURE.md` §1.7 & §2):
 * Notice `/* Side: Shared * /` on line 1! Every header in this repo declares
 * its execution side (`CPU`, `GPU`, `Shared`, or `View`) so `architecture_check`
 * can enforce one-way dependencies (`Data -> Work -> View`).
 *
 * ----------------------------------------------------------------------------
 * DESCRIPTOR SET 0 LAYOUT (Tracing Kernels & Ray Tracing Pipelines)
 * ----------------------------------------------------------------------------
 *   Slot  0:      Input Ray buffer (`gRays`, read-only)
 *   Slot  1:      Output Hit buffer (`gHits`, write-only)
 *   Slots 2..6:   Reserved for the active Tracer's OWN search structure!
 *                 Each tracer defines its own slot constants in its folder's
 *                 `<Name>Shared.h` (e.g., `HardwareShared.h`, `BvhShared.h`,
 *                 `OctreeShared.h`, `GridShared.h`).
 *   Slot  7:      `gRayWork` — per-ray diagnostic counters (`RayWork`), bound
 *                 ONLY when running the `.counting.spv` shader variant.
 *   Slot  8:      `gPrimitiveBounds` — tight world-space AABB per primitive
 *                 (brick or sub-brick leaf box).
 *   Slots 9..15:  Reserved for the active Primitive Kind / Encoding's OWN data
 *                 buffers (`Brick2012.h`, `BitmaskShared.h`). Tracers forward
 *                 slots 9..15 blindly via `GpuScene::bindPrimitiveData()`.
 *   Slot  16:     `gRayLog` — single-ray event trace buffer for the Ray
 *                 Inspector (counting variant only, see `RayLog.h`).
 *
 *   Shading Kernels (`shade.slang` and `shade_work.slang`):
 *     Slot 0: `gHits` (read)   |   Slot 1: `gOutput` RGBA8 image (write)
 *     Slot 2: `gWork` (read by `shade_work.slang` for diagnostic work views)
 * ============================================================================
 */
#ifndef THESIS_SHARED_BINDINGS_H
#define THESIS_SHARED_BINDINGS_H

/* Tracing kernels: workloads, tracers and primitive kinds (descriptor set 0). */
#define THESIS_BINDING_RAYS 0 /* ray list, read */
#define THESIS_BINDING_HITS 1 /* hit list, write */

/* 2..6 belong to the tracer itself. Each tracer names its own in its folder:
 * src/tracers/<name>/include/thesis/tracers/<name>/<Name>Shared.h. */
#define THESIS_BINDING_TRACER_FIRST 2
#define THESIS_BINDING_TRACER_LAST 6

#define THESIS_BINDING_RAY_WORK 7 /* counting variant of a tracer only: one RayWork per ray, write */

#define THESIS_BINDING_PRIMITIVE_BOUNDS 8 /* every primitive kind gets its bounds here */

/* 9..15: the primitive kind's own data. Each kind names its own beside its bits: in the header
 * that its encoder and its primitive.slang share. */
#define THESIS_BINDING_PRIMITIVE_DATA_FIRST 9
#define THESIS_BINDING_PRIMITIVE_DATA_LAST 15

#define THESIS_BINDING_RAY_LOG 16 /* counting variant of a tracer only: the steps of one ray, see RayLog.h */

/* Shading kernel (descriptor set 0). */
#define THESIS_BINDING_SHADE_HITS 0
#define THESIS_BINDING_SHADE_OUTPUT 1
#define THESIS_BINDING_SHADE_WORK 2 /* shade_work only: one RayWork per ray, read */

#endif
