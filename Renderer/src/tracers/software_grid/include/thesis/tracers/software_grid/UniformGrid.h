#pragma once

// Side: CPU

// ============================================================================
// OPTIONAL REFERENCE (outside the 38-file core reading order)
// ============================================================================
// PURPOSE:
// CPU data structure for the simplest spatial acceleration structure: a flat
// 3D Uniform Grid stored in Compressed Sparse Row (CSR) format.
//
// CSR FLAT ARRAY TRICK (VERY COMMON IN GPU DATA STRUCTURES):
// GPUs cannot easily traverse `std::vector<std::vector<uint32_t>>` (pointer
// chasing kills memory coalescing). Instead, we flatten all cell lists into
// two contiguous 1D arrays:
//   - `cellStart` of length `cellCount + 1`: cell `c`'s primitive IDs live in
//     the half-open slice `items[cellStart[c] .. cellStart[c + 1])`.
//   - An empty cell simply has `cellStart[c] == cellStart[c + 1]`!
//
// WHY `kMaxGridCells = 2^26` (~67M cells = 256 MiB for `cellStart` alone)?
// A dense 3D grid allocates an entry for EVERY cell in the scene's bounding
// box, including empty air. For a 1024^3 voxel model with 8^3 bricks that is
// 128^3 = 2M cells (fine), whereas a 2048^3 box-per-voxel scene would blow past
// VRAM — hence the cap and `UnsupportedScene` escape hatch.
// ============================================================================

#include "thesis/core/GpuTypes.h"
#include "thesis/tracing/GridFrame.h"

#include <cstdint>
#include <span>
#include <vector>

namespace thesis::tracers {

// The search structure of the grid tracer: a uniform grid. It is a 3D array of equal cells over
// the scene. Each cell lists the primitives that belong to it.
//
// The list of cell c is items[cellStart[c] .. cellStart[c + 1]), with
// c = x + size.x * (y + size.y * z). trace_software_grid.slang walks it.
struct UniformGrid {
    tracing::GridFrame frame;
    std::vector<std::uint32_t> cellStart; // one entry for each cell and one more
    std::vector<std::uint32_t> items;     // primitive indices
};

// The most cells a uniform grid may have. buildUniformGrid throws std::length_error above it.
// A grid stores every cell, also the empty ones, so its memory grows with the volume of the scene.
inline constexpr std::uint64_t kMaxGridCells = 1ull << 26;

[[nodiscard]] UniformGrid buildUniformGrid(std::span<const core::Aabb> boxes, const tracing::GridFrame& frame);

} // namespace thesis::tracers
