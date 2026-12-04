#pragma once

// Side: CPU

// ============================================================================
// OPTIONAL REFERENCE (outside the 38-file core reading order)
// ============================================================================
// PURPOSE:
// Defines `core::Scene`, the universal CPU-side scene container that decouples
// encodings (`IEncoding`) from tracers (`ITracer`).
//
// HOW IT CONNECTS ENCODINGS TO TRACERS:
//   1. `primitiveKind`: Names the shader folder `shaders/primitives/<kind>/`
//      (e.g., `"box"`, `"brick2012_inline_mip"`, `"bitmask"`). Every tracer is
//      compiled once per primitive kind at build time — no runtime `if` in shaders!
//   2. `primitiveBounds`: One tight world-space `Aabb` per primitive (either one
//      box per brick, OR multiple tighter sub-brick leaf boxes when `leafSize < N`).
//      Every search structure (hardware BVH, software BVH, octree, grid) is built
//      from `primitiveBounds`.
//   3. `primitiveData`: Opaque list of `(binding 9..15, name, raw bytes)` buffers
//      produced by the encoding. Tracers never inspect these bytes — they simply
//      upload them via `GpuScene` and bind them so `primitive.slang` can read them!
//   4. `primitiveGrid`: Optional `RegularGrid` hint set when every primitive lies
//      strictly inside one cell of a regular 3D grid (used by `software_grid` and
//      `software_octree` when whole bricks are used; empty when sub-brick leaf
//      boxes split bricks or for arbitrary scenes).
// ============================================================================

#include "thesis/core/GpuTypes.h"

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace thesis::core {

struct Bounds {
    glm::vec3 lo{std::numeric_limits<float>::max()};
    glm::vec3 hi{std::numeric_limits<float>::lowest()};

    void extend(const glm::vec3& point);
    void extend(const Aabb& box);
    [[nodiscard]] bool empty() const;
    [[nodiscard]] glm::vec3 center() const;
    // Radius of the bounding sphere around center().
    [[nodiscard]] float radius() const;
};

// Extra data a primitive kind's shader reads besides the bounds, e.g. encoded voxel bricks.
// `binding` is the shader binding the kind's primitive.slang declares for it. `description`
// explains the buffer's contents for hover tooltips in the window.
struct PrimitiveData {
    std::uint32_t binding = 0;
    std::string name;
    std::vector<std::byte> bytes;
    std::string description;
};

// A regular grid of equal cubes: cell (x, y, z) is the cube from origin + cellSize * (x, y, z)
// to origin + cellSize * (x + 1, y + 1, z + 1).
struct RegularGrid {
    glm::vec3 origin{0.0f};
    float cellSize = 1.0f;
    glm::uvec3 size{0}; // cells along each axis
};

// A scene as the tracers see it: a list of primitives, each with a bounding box.
//
// `primitiveKind` names the shader module that knows what is inside a primitive's box
// (shaders/primitives/<kind>/). For the kind "box" the primitive is its box and needs no extra
// data. For an encoded voxel model the kind is the encoding: the bounds are the boxes of the
// bricks and `primitiveData` holds the encoded bricks.
struct Scene {
    std::string name;
    std::string primitiveKind;
    std::vector<Aabb> primitiveBounds;
    std::vector<PrimitiveData> primitiveData;
    Bounds bounds;
    // A hint for tracers that build their own search structure. Set when every primitive lies
    // inside one cell of this grid, as the bricks of a voxel model do. No tracer has to use it.
    std::optional<RegularGrid> primitiveGrid;
};

} // namespace thesis::core
