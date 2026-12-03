// What the window shows of the sparse octree: a cut through its cubes, and the nodes a ray reads.
// Built with the same frame and builder as the octree of the tracer.

#include "OctreeDiagram.h"

#include "thesis/shared/RayLog.h"
#include "thesis/tracers/software_octree/Octree.h"
#include "thesis/tracers/software_octree/OctreeShared.h"
#include "thesis/tracing/GridFrame.h"
#include "thesis/tracing/GridFrameCut.h"
#include "thesis/tracing/RayLog.h"

#include <glm/common.hpp>

#include <format>
#include <string>
#include <vector>

namespace thesis::tracers {
namespace {

class OctreeDiagram final : public tracing::IStructureDiagram {
public:
    explicit OctreeDiagram(const tracing::DiagramInput& input)
        : frame_(tracing::chooseGridFrame(input.primitiveBounds.size(), input.bounds, input.primitiveGrid)),
          octree_(buildOctree(input.primitiveBounds, frame_)),
          cube_(frame_),
          // A cell of the brick grid holds one brick, or the leaf boxes of one brick.
          holds_(input.shape == tracing::PrimitiveShape::Brick ? "a brick" : tracing::primitiveWords(input.shape).many)
    {
        cube_.size = glm::uvec3(1u << octree_.depth);
    }

    tracing::StructureCut cut(const tracing::CutPlane& plane, int /*detail*/) const override
    {
        tracing::StructureCut cut;
        const tracing::GridFrameCut cells(cube_, plane);
        std::size_t full = 0, empty = 0;
        if (!cells.all().empty())
            cutTile(0, glm::uvec3(0), 1u << (octree_.depth - 1), cells, cells.all(), cut, full, empty);
        cut.text = std::format("A cut through the octree. It covers the cut with {} rectangles: {} hold {}, {} "
                               "are empty space of different sizes. The uniform grid covers its part of the cut "
                               "with {} cells. A ray crosses each empty cube in one step. The octree is a cube of "
                               "{}^3 cells, larger than the grid: a ray walks it from the side of that cube.",
                               full + empty, full, holds_, empty, tracing::GridFrameCut(frame_, plane).cellCount(),
                               cube_.size.x);
        cut.legend = {{tracing::CutRect::Kind::Full, "Cell with " + holds_},
                      {tracing::CutRect::Kind::Empty, "Empty cube (not divided further)"}};
        return cut;
    }

    tracing::WalkText walkText() const override
    {
        return {"node reads", "brick test",
                "Sparse octree: each node splits its cube into 8 children; empty cubes are not split. The walk reads "
                "nodes from the root down to the node that holds the current cell, then jumps to the far side of "
                "that node's cube. An empty node of 2^L cells is crossed in one step."};
    }

    void beginWalk() override { steps_ = 0; }

    std::optional<tracing::WalkStep> walkStep(std::span<const core::RayLogEntry> steps, std::size_t i) override
    {
        const core::RayLogEntry& e = steps[i];
        if (e.kind != THESIS_LOG_STRUCTURE_STEP)
            return std::nullopt;
        ++steps_;
        tracing::WalkStep step;
        const std::uint32_t side = 1u << e.d;
        step.boxes.push_back(cube(glm::uvec3(e.a, e.b, e.c) / side * side, side));
        step.t = tracing::structureStepDistance(e); // where the walk entered the cell it is in
        const auto [next, j] = tracing::nextStructureEvent(steps, i);
        const bool descend = next == THESIS_LOG_STRUCTURE_STEP && j < steps.size() && steps[j].d < e.d;
        const char* action = descend                        ? "interior -> descend"
                             : next == THESIS_LOG_PRIMITIVE ? "octree leaf -> brick test"
                                                            : "empty -> skip";
        step.positive = next == THESIS_LOG_PRIMITIVE;
        step.label = std::format("node read {} · level {} ({}^3 cells) · {}", steps_, e.d, side, action);
        return step;
    }

private:
    [[nodiscard]] core::Aabb cube(glm::uvec3 cell, std::uint32_t side) const
    {
        const glm::vec3 lo = frame_.origin + glm::vec3(cell) * frame_.cellSize;
        return {lo, lo + static_cast<float>(side) * frame_.cellSize};
    }

    // The children of `tile` (the cube from `cell`, children of `childSide` cells) that hold cut
    // cells of `within`.
    void cutTile(std::uint32_t tile, glm::uvec3 cell, std::uint32_t childSide, const tracing::GridFrameCut& cells,
                 const tracing::GridFrameCut::Range& within, tracing::StructureCut& cut, std::size_t& full,
                 std::size_t& empty) const
    {
        for (std::uint32_t i = 0; i < 8; ++i) {
            const glm::uvec3 child = cell + glm::uvec3(i & 1u, (i >> 1) & 1u, (i >> 2) & 1u) * childSide;
            const auto range = cells.inside(child, childSide, within);
            if (!range)
                continue;
            const std::uint32_t word = octree_.nodes.at(static_cast<std::size_t>(tile) * 8 + i);
            const std::uint32_t kind = word >> THESIS_OCTREE_KIND_SHIFT;
            if (kind == THESIS_OCTREE_INTERIOR) {
                cutTile(word & THESIS_OCTREE_PAYLOAD_MASK, child, childSide / 2, cells, *range, cut, full, empty);
                continue;
            }
            const bool isEmpty = kind == THESIS_OCTREE_EMPTY;
            (isEmpty ? empty : full) += 1;
            const tracing::PlaneRect rect = cells.rect(*range);
            cut.rects.push_back(
                {rect.lo, rect.hi, isEmpty ? tracing::CutRect::Kind::Empty : tracing::CutRect::Kind::Full});
        }
    }

    tracing::GridFrame frame_; // the cells of the grid, as the grid tracer has them
    Octree octree_;
    // The frame grown to the cube of the octree, 2^depth cells along each side. The walk starts
    // where the ray enters that cube, and its empty parts outside the grid are nodes too.
    tracing::GridFrame cube_;
    std::string holds_; // what a full cell holds, in words: "a brick", "leaf boxes", "boxes"
    std::size_t steps_ = 0;
};

} // namespace

std::unique_ptr<tracing::IStructureDiagram> makeOctreeDiagram(const tracing::DiagramInput& input)
{
    return std::make_unique<OctreeDiagram>(input);
}

} // namespace thesis::tracers
