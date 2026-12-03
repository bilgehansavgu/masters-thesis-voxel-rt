// What the window shows of the uniform grid: a cut through its cells, and the cells a ray steps
// through. Built with the same frame as the grid of the tracer (tracing::chooseGridFrame).

#include "GridDiagram.h"

#include "thesis/shared/RayLog.h"
#include "thesis/tracers/software_grid/UniformGrid.h"
#include "thesis/tracing/GridFrameCut.h"
#include "thesis/tracing/RayLog.h"

#include <format>
#include <string>
#include <unordered_set>
#include <vector>

namespace thesis::tracers {
namespace {

class GridDiagram final : public tracing::IStructureDiagram {
public:
    explicit GridDiagram(const tracing::DiagramInput& input)
        : frame_(tracing::chooseGridFrame(input.primitiveBounds.size(), input.bounds, input.primitiveGrid)),
          // A cell of the brick grid holds one brick, or the leaf boxes of one brick.
          holds_(input.shape == tracing::PrimitiveShape::Brick ? "a brick" : tracing::primitiveWords(input.shape).many),
          cellsOfBricks_(input.shape != tracing::PrimitiveShape::Box && input.primitiveGrid.has_value())
    {
        // The cells that hold a primitive: the cells that buildUniformGrid lists it in.
        for (const auto& box : input.primitiveBounds)
            frame_.forEachCellOf(
                box, [&](std::uint32_t x, std::uint32_t y, std::uint32_t z) { filled_.insert(index({x, y, z})); });
    }

    tracing::StructureCut cut(const tracing::CutPlane& plane, int /*detail*/) const override
    {
        tracing::StructureCut cut;
        const tracing::GridFrameCut cells(frame_, plane);
        const tracing::GridFrameCut::Range all = cells.all();
        for (std::size_t j = all.j0; j < all.j1; ++j) {
            for (std::size_t i = all.i0; i < all.i1; ++i) {
                if (filled_.contains(index(cells.cell(i, j)))) {
                    const tracing::PlaneRect rect = cells.rect({i, i + 1, j, j + 1});
                    cut.rects.push_back({rect.lo, rect.hi, tracing::CutRect::Kind::Full});
                }
            }
        }
        cut.gridLines = tracing::CutGridLines{cells.u(), cells.v()};
        cut.text = std::format("This cut crosses {} cells of the grid. {} of them hold {}. The ray steps through "
                               "every cell on its path, also the empty ones.",
                               cells.cellCount(), cut.rects.size(), holds_);
        cut.legend = {{tracing::CutRect::Kind::Full, "Cell with " + holds_},
                      {tracing::CutRect::Kind::Line, "Empty cell"}};
        return cut;
    }

    tracing::WalkText walkText() const override
    {
        return {"cells", "brick test",
                std::format("Uniform grid: equal cells{}. A 3D DDA visits every cell that the ray crosses, in "
                            "order, empty cells included. A cell with {} runs the brick test on each of its "
                            "primitives.",
                            cellsOfBricks_ ? ", one per brick" : "", holds_)};
    }

    void beginWalk() override { steps_ = 0; }

    std::optional<tracing::WalkStep> walkStep(std::span<const core::RayLogEntry> steps, std::size_t i) override
    {
        const core::RayLogEntry& e = steps[i];
        if (e.kind != THESIS_LOG_STRUCTURE_STEP)
            return std::nullopt;
        ++steps_;
        tracing::WalkStep step;
        const glm::vec3 lo = frame_.origin + glm::vec3(e.a, e.b, e.c) * frame_.cellSize;
        step.boxes.push_back({lo, lo + frame_.cellSize});
        step.t = tracing::structureStepDistance(e); // where the DDA entered the cell
        step.positive = tracing::nextStructureEvent(steps, i).first == THESIS_LOG_PRIMITIVE;
        step.label = std::format("DDA step {} · cell ({}, {}, {}) · {}", steps_, e.a, e.b, e.c,
                                 step.positive ? "holds " + holds_ : std::string("empty"));
        return step;
    }

private:
    [[nodiscard]] std::uint64_t index(glm::uvec3 cell) const
    {
        return cell.x + static_cast<std::uint64_t>(frame_.size.x) *
                            (cell.y + static_cast<std::uint64_t>(frame_.size.y) * cell.z);
    }

    tracing::GridFrame frame_;
    std::string holds_;                        // what a full cell holds, in words: "a brick", "leaf boxes", "boxes"
    bool cellsOfBricks_ = false;               // the cells are the cells of the brick grid
    std::unordered_set<std::uint64_t> filled_; // index() of each cell that holds a primitive
    std::size_t steps_ = 0;
};

} // namespace

std::unique_ptr<tracing::IStructureDiagram> makeGridDiagram(const tracing::DiagramInput& input)
{
    return std::make_unique<GridDiagram>(input);
}

} // namespace thesis::tracers
