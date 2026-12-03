#include "thesis/tracing/CutPlane.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace thesis::tracing {

CutPlane CutPlane::horizontal(float y)
{
    CutPlane plane;
    plane.point_ = {0.0f, y, 0.0f};
    return plane;
}

CutPlane CutPlane::vertical(glm::vec3 point, glm::vec3 direction)
{
    if (direction == glm::vec3(0.0f))
        throw std::invalid_argument("CutPlane::vertical: the direction of the line is zero");
    CutPlane plane;
    plane.horizontal_ = false;
    plane.point_ = point;
    const glm::vec2 flat{direction.x, direction.z};
    const float length = glm::length(flat);
    plane.along_ = length > 0.0f ? flat / length : glm::vec2(1.0f, 0.0f);
    return plane;
}

glm::vec3 CutPlane::world(glm::vec2 uv) const
{
    if (horizontal_)
        return {uv.x, point_.y, uv.y};
    return {point_.x + uv.x * along_.x, uv.y, point_.z + uv.x * along_.y};
}

glm::vec2 CutPlane::coordinates(glm::vec3 point) const
{
    if (horizontal_)
        return {point.x, point.z};
    return {glm::dot(glm::vec2(point.x - point_.x, point.z - point_.z), along_), point.y};
}

std::optional<PlaneRect> CutPlane::cut(const core::Aabb& box) const
{
    if (horizontal_) {
        if (point_.y < box.lo.y || point_.y > box.hi.y)
            return std::nullopt;
        return PlaneRect{{box.lo.x, box.lo.z}, {box.hi.x, box.hi.z}};
    }
    // The piece of the line point + u * along (in x and z) inside the extent of the box in x and z.
    const glm::vec2 from{point_.x, point_.z};
    const glm::vec2 lo{box.lo.x, box.lo.z}, hi{box.hi.x, box.hi.z};
    float first = std::numeric_limits<float>::lowest();
    float last = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 2; ++axis) {
        if (along_[axis] == 0.0f) {
            if (from[axis] < lo[axis] || from[axis] > hi[axis])
                return std::nullopt;
            continue;
        }
        const float a = (lo[axis] - from[axis]) / along_[axis];
        const float b = (hi[axis] - from[axis]) / along_[axis];
        first = std::max(first, std::min(a, b));
        last = std::min(last, std::max(a, b));
    }
    if (first > last)
        return std::nullopt;
    return PlaneRect{{first, box.lo.y}, {last, box.hi.y}};
}

} // namespace thesis::tracing
