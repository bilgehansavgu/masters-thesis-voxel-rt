#pragma once

// Side: CPU

#include "thesis/core/GpuTypes.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <optional>

namespace thesis::tracing {

// A rectangle in the coordinates (u, v) of a cut plane.
struct PlaneRect {
    glm::vec2 lo{0.0f};
    glm::vec2 hi{0.0f};
};

// A plane that cuts through a search structure, for the window. It is horizontal (every point at
// one height) or vertical (it holds the up axis, y). A point of the plane has two coordinates:
//   horizontal: u = x, v = z
//   vertical:   u = distance along the plane from the point it was made with, v = y
// Either kind meets an axis-aligned box in a rectangle in (u, v). A horizontal plane meets it in
// the extent of the box in x and z. A vertical plane meets it in the piece of its line that lies
// in the extent of the box in x and z, times the extent of the box in y. So every structure can
// draw its cut as rectangles.
class CutPlane {
public:
    [[nodiscard]] static CutPlane horizontal(float y);
    // The vertical plane that holds the line point + s * direction. u is s times the length of
    // the horizontal part of `direction`, so u grows along the line. A line that is not vertical
    // lies in exactly one vertical plane: the plane of a ray shows all of the ray. A vertical
    // line lies in every vertical plane through it; the one along x is taken.
    // Throws std::invalid_argument if `direction` is zero.
    [[nodiscard]] static CutPlane vertical(glm::vec3 point, glm::vec3 direction);

    [[nodiscard]] bool isHorizontal() const { return horizontal_; }
    // The height of a horizontal plane.
    [[nodiscard]] float height() const { return point_.y; }
    // The direction of u in x and z, of unit length: (1, 0) for a horizontal plane.
    [[nodiscard]] glm::vec2 along() const { return along_; }

    // The point of the plane at (u, v).
    [[nodiscard]] glm::vec3 world(glm::vec2 uv) const;
    // (u, v) of the point of the plane nearest to `point`.
    [[nodiscard]] glm::vec2 coordinates(glm::vec3 point) const;
    // Where the plane meets `box`, its faces included: a rectangle in (u, v), or none.
    [[nodiscard]] std::optional<PlaneRect> cut(const core::Aabb& box) const;

private:
    bool horizontal_ = true;
    glm::vec3 point_{0.0f};       // a point of the plane; u = 0 there
    glm::vec2 along_{1.0f, 0.0f}; // x and z of the direction of u
};

} // namespace thesis::tracing
