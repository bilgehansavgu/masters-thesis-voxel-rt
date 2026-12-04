// ============================================================================
// READING ORDER: 23 / 38  (Prev: trace_null.slang -> Next: trace_software_grid.slang)
// ============================================================================
// PURPOSE:
// Builds the CSR `UniformGrid` in O(N_cells + N_overlaps) time using a classic
// two-pass counting sort (prefix sum / exclusive scan):
//   Pass 1: Count how many primitive AABBs overlap each cell `c`, storing the
//           count at `cellStart[c + 1]`.
//   Scan  : Prefix-sum `cellStart` in place so `cellStart[c]` becomes the exact
//           start offset of cell `c` in `items`, and `cellStart[c + 1]` is its
//           exclusive end offset.
//   Pass 2: Maintain a write cursor `next[c]` initialized to `cellStart[c]` and
//           scatter each primitive index into every cell its AABB overlaps.
//
// Note: Because a single primitive's AABB may straddle cell boundaries (for
// non-aligned box scenes), its index can appear in multiple cells! When the
// scene is brick-aligned (`scene.primitiveGrid`), `chooseGridFrame` snaps cell
// size to brick size so each brick lands in exactly 1 cell.
// ============================================================================

#include "thesis/tracers/software_grid/UniformGrid.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace thesis::tracers {
namespace {

std::string sizeText(const glm::uvec3& size)
{
    return std::to_string(size.x) + " x " + std::to_string(size.y) + " x " + std::to_string(size.z);
}

} // namespace

UniformGrid buildUniformGrid(std::span<const core::Aabb> boxes, const tracing::GridFrame& frame)
{
    if (frame.cellCount() > kMaxGridCells) {
        throw std::length_error("A uniform grid of " + sizeText(frame.size) + " cells is too large: it stores every " +
                                "cell, also the empty ones");
    }
    UniformGrid grid;
    grid.frame = frame;
    const auto cellIndex = [&](std::uint32_t x, std::uint32_t y, std::uint32_t z) {
        return static_cast<std::size_t>(x) + frame.size.x * (static_cast<std::size_t>(y) + frame.size.y * z);
    };

    // Counting sort: count the entries of each cell, turn the counts into start positions, fill.
    grid.cellStart.assign(static_cast<std::size_t>(frame.cellCount()) + 1, 0);
    std::uint64_t total = 0;
    for (const core::Aabb& box : boxes) {
        frame.forEachCellOf(box, [&](std::uint32_t x, std::uint32_t y, std::uint32_t z) {
            ++grid.cellStart[cellIndex(x, y, z) + 1];
            ++total;
        });
    }
    if (total > 0xFFFFFFFFull) {
        throw std::length_error("A uniform grid needs more than 32-bit offsets for the lists of its cells");
    }
    for (std::size_t cell = 0; cell + 1 < grid.cellStart.size(); ++cell) {
        grid.cellStart[cell + 1] += grid.cellStart[cell];
    }

    grid.items.resize(static_cast<std::size_t>(total));
    std::vector<std::uint32_t> next(grid.cellStart.begin(), grid.cellStart.end() - 1);
    for (std::size_t primitive = 0; primitive < boxes.size(); ++primitive) {
        frame.forEachCellOf(boxes[primitive], [&](std::uint32_t x, std::uint32_t y, std::uint32_t z) {
            grid.items[next[cellIndex(x, y, z)]++] = static_cast<std::uint32_t>(primitive);
        });
    }
    return grid;
}

} // namespace thesis::tracers
