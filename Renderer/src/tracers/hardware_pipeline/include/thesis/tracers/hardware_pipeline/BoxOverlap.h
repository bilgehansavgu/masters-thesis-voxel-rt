#pragma once

// Side: CPU

// ============================================================================
// READING ORDER: FILE 31B (after HardwarePipelineShared.h)
// ============================================================================
// PURPOSE:
// Fast O(N) spatial-grid check verifying that NO two primitive AABBs overlap
// in interior volume (touching faces/edges/corners is fine).
//
// WHY DOES `hardware_pipeline_reorder_box` REQUIRE DISJOINT BOXES?
// In `reorder_box` (FILE 31F), RT cores only return the NEAREST box along the
// ray (`intersectBox`), then SER regroups threads by box ID, and THEN the
// raygen shader runs the brick DDA test. If the ray misses the voxels inside
// that brick, it resumes tracing from `t = boxExit` (where it leaves that box).
// If another box overlapped the first box, skipping ahead to `boxExit` could
// jump RIGHT OVER a voxel inside the overlapping box!
// Checking `findBoxOverlap` on load guarantees exact, bug-free results (all
// brick/octree/leaf-box decompositions are naturally disjoint; arbitrary random
// boxes are cleanly rejected with `UnsupportedScene`).
// ============================================================================

#include "thesis/core/GpuTypes.h"
#include "thesis/tracing/GridFrame.h"

#include <cstdint>
#include <optional>
#include <span>

namespace thesis::tracers {

// Two primitive boxes whose insides overlap.
struct BoxOverlap {
    std::uint32_t first;
    std::uint32_t second;
};

// The first pair of boxes whose insides overlap, or none. Boxes that only touch (share a face,
// an edge or a corner) do not overlap. `frame` sorts the boxes into cells, so only boxes in the
// same cell are compared; with a frame from chooseGridFrame this is about linear in the box count.
[[nodiscard]] std::optional<BoxOverlap> findBoxOverlap(std::span<const core::Aabb> boxes,
                                                       const tracing::GridFrame& frame);

} // namespace thesis::tracers
