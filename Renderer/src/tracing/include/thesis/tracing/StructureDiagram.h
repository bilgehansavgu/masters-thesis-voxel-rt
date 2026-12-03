#pragma once

// Side: CPU

#include "thesis/core/GpuTypes.h"
#include "thesis/core/Scene.h"
#include "thesis/tracing/CutPlane.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace thesis::tracing {

// A rectangle of a cut through a search structure, in the coordinates (u, v) of the cut plane.
struct CutRect {
    enum class Kind {
        Empty, // empty space the structure holds as one piece (an octree cube that is not divided)
        Full,  // a piece that holds a primitive, or the box of one primitive
        Group, // a box around a group of primitives
        Line,  // legend only: the lines of StructureCut::gridLines
    };
    glm::vec2 lo{0.0f};
    glm::vec2 hi{0.0f};
    Kind kind = Kind::Full;
};

// The lines between the cells of a grid in the cut: at each u a line from v.front() to v.back(),
// and at each v a line from u.front() to u.back().
struct CutGridLines {
    std::vector<float> u;
    std::vector<float> v;
};

// A cut through the search structure in one plane, as plain shapes. The window draws them and
// needs no knowledge of the structure.
struct StructureCut {
    std::vector<CutRect> rects;
    std::optional<CutGridLines> gridLines;
    std::string text; // what the cut shows, with its counts, in one paragraph
    struct LegendEntry {
        CutRect::Kind kind;
        std::string text;
    };
    std::vector<LegendEntry> legend;
};

// A control that changes how much of the structure a cut shows (for example a tree level).
struct DiagramDetail {
    std::string name; // label of the slider
    int min = 0;
    int max = 0;
    int initial = 0;
};

// One step of the ray through the search structure, from the ray log of the counting variant.
struct WalkStep {
    std::string label;
    std::vector<core::Aabb> boxes; // what the step looked at, drawn on the model
    // Where the step begins along the ray, as the shader logged it (tracing::structureStepDistance):
    // a distance whose point lies in `boxes`. None if the ray does not enter them.
    std::optional<float> t;
    bool positive = false; // the step leads to a primitive (or enters a box)
};

// How a ray walk through this structure is described in the window.
struct WalkText {
    // One step through the search structure, plural (for example "node reads"). Empty if the tracer
    // cannot see its own steps (the hardware tracer: the GPU walks its BVH without telling).
    std::string stepName;
    std::string brickTest; // what a test of one primitive is called, for example "brick test"
    std::string tooltip;   // how the walk works, a few sentences
};

// What a tracer shows of its search structure. It is built on the CPU with the same builder as the
// structure on the GPU, so what is drawn is what the tracer walks. Made by ITracer::diagram().
class IStructureDiagram {
public:
    virtual ~IStructureDiagram() = default;

    // The extra control of the cut, if the structure has one.
    [[nodiscard]] virtual std::optional<DiagramDetail> detail() const { return std::nullopt; }
    // The cut through `plane`; `detail` is the value of detail(), or 0.
    [[nodiscard]] virtual StructureCut cut(const CutPlane& plane, int detail) const = 0;

    [[nodiscard]] virtual WalkText walkText() const = 0;
    // Called before the steps of a new ray.
    virtual void beginWalk() {}
    // steps[i] as a step through the structure, or none if it is not one of the structure's own
    // events (primitive tests and hits are described by the caller). The steps after i may be
    // read to tell what the step led to.
    [[nodiscard]] virtual std::optional<WalkStep> walkStep(std::span<const core::RayLogEntry> steps, std::size_t i) = 0;
};

// What one primitive of the scene is, for the words of a diagram.
enum class PrimitiveShape {
    Box,   // a plain box, no voxel model (the box field)
    Brick, // the box around the voxels of one brick
    Leaf,  // the box around the voxels of one cube of a brick (a brick cut into leaves)
};

// How texts name one primitive of a shape, e.g. "leaf box" and "leaf boxes".
struct PrimitiveWords {
    std::string one;
    std::string many;
};
[[nodiscard]] PrimitiveWords primitiveWords(PrimitiveShape shape);

// What a tracer needs to build its diagram: the scene as the tracer sees it.
struct DiagramInput {
    std::span<const core::Aabb> primitiveBounds;
    core::Bounds bounds;
    std::optional<core::RegularGrid> primitiveGrid;
    // The texts of the diagram name the primitives by this shape (primitiveWords). It changes no
    // geometry: the structure is built from the boxes alone.
    PrimitiveShape shape = PrimitiveShape::Brick;
};

// The kind of ray log event that follows steps[i], skipping events inside a brick test, and its
// index (steps.size() if none follows). For walkStep() implementations.
[[nodiscard]] std::pair<std::uint32_t, std::size_t> nextStructureEvent(std::span<const core::RayLogEntry> steps,
                                                                       std::size_t i);

} // namespace thesis::tracing
