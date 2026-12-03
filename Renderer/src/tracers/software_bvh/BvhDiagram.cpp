// What the window shows of our BVH: a cut through its boxes at one tree level, and the boxes a ray
// tests. Built with the same builder as the BVH of the tracer.

#include "BvhDiagram.h"

#include "thesis/shared/RayLog.h"
#include "thesis/tracers/software_bvh/Bvh.h"
#include "thesis/tracing/RayLog.h"

#include <algorithm>
#include <format>
#include <set>
#include <vector>

namespace thesis::tracers {
namespace {

class BvhDiagram final : public tracing::IStructureDiagram {
public:
    explicit BvhDiagram(const tracing::DiagramInput& input)
        : bvh_(buildBvh(input.primitiveBounds)), words_(tracing::primitiveWords(input.shape))
    {
        // The depth of each node: the children of a node come after it in the node list.
        depth_.assign(bvh_.nodes.size(), 0);
        for (std::size_t i = 0; i < bvh_.nodes.size(); ++i) {
            const BvhNode& node = bvh_.nodes[i];
            if (node.primitive == kNoBvhPrimitive) {
                depth_.at(node.child) = depth_[i] + 1;
                depth_.at(node.child + 1) = depth_[i] + 1;
            }
        }
    }

    std::optional<tracing::DiagramDetail> detail() const override
    {
        const int deepest = static_cast<int>(std::max<std::uint32_t>(bvh_.depth, 2)) - 1;
        return tracing::DiagramDetail{"Tree level", 1, deepest, std::min(4, deepest)};
    }

    tracing::StructureCut cut(const tracing::CutPlane& plane, int level) const override
    {
        tracing::StructureCut cut;
        std::size_t leaves = 0, groups = 0;
        cutNode(0, 0, plane, static_cast<std::uint32_t>(level), cut, leaves, groups);
        cut.text = std::format("A cut through the boxes of the tree at level {}. {} boxes cross the cut. "
                               "Each box encloses a group of {}. Boxes can overlap. A ray that misses a box skips "
                               "everything inside it. Raise the level to see smaller groups.",
                               level, groups + leaves, words_.many);
        cut.legend = {
            {tracing::CutRect::Kind::Group, "Box of a group of " + words_.many},
            {tracing::CutRect::Kind::Full, "Box of a single " + words_.one + " (a BVH leaf above this level)"}};
        return cut;
    }

    tracing::WalkText walkText() const override
    {
        return {"node AABB tests", "brick test",
                std::format("Software BVH: a binary tree of AABBs around groups of {}. At an inner node the ray tests "
                            "both child AABBs, enters the nearer one and pushes the other on a stack. A missed AABB "
                            "culls its whole subtree. A BVH leaf holds one {} and runs the brick test on it. Child "
                            "AABBs can overlap.",
                            words_.many, words_.one)};
    }

    void beginWalk() override { seen_.clear(); }

    std::optional<tracing::WalkStep> walkStep(std::span<const core::RayLogEntry> steps, std::size_t i) override
    {
        const core::RayLogEntry& e = steps[i];
        if (e.kind != THESIS_LOG_STRUCTURE_STEP || e.a >= bvh_.nodes.size())
            return std::nullopt;
        tracing::WalkStep step;
        const BvhNode& node = bvh_.nodes[e.a];
        step.boxes.push_back({node.lo, node.hi});
        const bool resumed = !seen_.insert(e.a).second;
        // Where the ray enters the box, before the closest hit so far; none for a box it misses.
        step.t = tracing::structureStepDistance(e);
        step.positive = step.t.has_value();
        const std::uint32_t depth = depth_[e.a];
        const char* kind = node.primitive == kNoBvhPrimitive ? "inner" : "BVH leaf";
        if (resumed)
            step.label = std::format("node {} · depth {} · {} · pop from stack", e.a, depth, kind);
        else if (step.t)
            step.label = std::format("node {} · depth {} · {} · AABB hit, t = {:.4g}", e.a, depth, kind, *step.t);
        else
            step.label = std::format("node {} · depth {} · {} · AABB miss -> subtree culled", e.a, depth, kind);
        return step;
    }

private:
    // A box that the plane misses holds nothing that the plane meets: the boxes of the children
    // lie inside the box of their parent.
    void cutNode(std::uint32_t index, std::uint32_t depth, const tracing::CutPlane& plane, std::uint32_t level,
                 tracing::StructureCut& cut, std::size_t& leaves, std::size_t& groups) const
    {
        const BvhNode& node = bvh_.nodes.at(index);
        const auto rect = plane.cut({node.lo, node.hi});
        if (!rect)
            return;
        const bool leaf = node.primitive != kNoBvhPrimitive;
        if (leaf || depth == level) {
            (leaf ? leaves : groups) += 1;
            cut.rects.push_back(
                {rect->lo, rect->hi, leaf ? tracing::CutRect::Kind::Full : tracing::CutRect::Kind::Group});
            return;
        }
        cutNode(node.child, depth + 1, plane, level, cut, leaves, groups);
        cutNode(node.child + 1, depth + 1, plane, level, cut, leaves, groups);
    }

    Bvh bvh_;
    tracing::PrimitiveWords words_;    // what one primitive is called in the texts
    std::vector<std::uint32_t> depth_; // depth of each node
    std::set<std::uint32_t> seen_;     // nodes the current ray has visited before
};

} // namespace

std::unique_ptr<tracing::IStructureDiagram> makeBvhDiagram(const tracing::DiagramInput& input)
{
    return std::make_unique<BvhDiagram>(input);
}

} // namespace thesis::tracers
