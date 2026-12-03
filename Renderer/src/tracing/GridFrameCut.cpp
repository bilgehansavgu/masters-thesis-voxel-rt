#include "thesis/tracing/GridFrameCut.h"

#include <algorithm>

namespace thesis::tracing {

namespace {

// The sides between the cells along one axis, and the two ends: origin + k * cellSize, k = 0 .. count.
std::vector<float> sides(float origin, float cellSize, std::uint32_t count)
{
    std::vector<float> at(count + 1);
    for (std::uint32_t k = 0; k <= count; ++k)
        at[k] = origin + static_cast<float>(k) * cellSize;
    return at;
}

} // namespace

GridFrameCut::GridFrameCut(const GridFrame& frame, const CutPlane& plane) : horizontal_(plane.isHorizontal())
{
    const glm::vec3 top = frame.origin + glm::vec3(frame.size) * frame.cellSize;
    if (horizontal_) {
        const float y = plane.height();
        if (y < frame.origin.y || y > top.y)
            return;
        layer_ = frame.cellOf({frame.origin.x, y, frame.origin.z}).y;
        u_ = sides(frame.origin.x, frame.cellSize.x, frame.size.x);
        v_ = sides(frame.origin.z, frame.cellSize.z, frame.size.z);
        return;
    }

    const auto through = plane.cut({frame.origin, top});
    if (!through || through->hi.x <= through->lo.x)
        return;
    // Where the line crosses the sides between cells, in order along u.
    const glm::vec3 start = plane.world({0.0f, 0.0f});
    const glm::vec2 along = plane.along();
    std::vector<float> crossings{through->lo.x, through->hi.x};
    for (const int axis : {0, 2}) {
        const float direction = axis == 0 ? along.x : along.y;
        if (direction == 0.0f)
            continue;
        for (std::uint32_t k = 1; k < frame.size[axis]; ++k) {
            const float side = frame.origin[axis] + static_cast<float>(k) * frame.cellSize[axis];
            const float at = (side - start[axis]) / direction;
            if (at > through->lo.x && at < through->hi.x)
                crossings.push_back(at);
        }
    }
    std::sort(crossings.begin(), crossings.end());
    // WHY: where the line passes through a corner of four cells, it crosses a side along x and a
    // side along z at one point. Rounding can put the two crossings a little apart; the cell
    // between them would be a column that the line only touches. Crossings this close are one.
    const float same = 1e-5f * std::min(frame.cellSize.x, frame.cellSize.z);
    for (const float at : crossings) {
        if (u_.empty() || at - u_.back() > same)
            u_.push_back(at);
    }
    u_.back() = through->hi.x;
    if (u_.size() < 2) {
        u_.clear();
        return;
    }
    for (std::size_t i = 0; i + 1 < u_.size(); ++i) {
        const glm::uvec3 cell = frame.cellOf(plane.world({0.5f * (u_[i] + u_[i + 1]), frame.origin.y}));
        columns_.push_back({cell.x, cell.z});
    }
    v_ = sides(frame.origin.y, frame.cellSize.y, frame.size.y);
}

GridFrameCut::Range GridFrameCut::all() const
{
    if (u_.size() < 2 || v_.size() < 2)
        return {};
    return {0, u_.size() - 1, 0, v_.size() - 1};
}

std::uint64_t GridFrameCut::cellCount() const
{
    const Range range = all();
    return static_cast<std::uint64_t>(range.i1) * range.j1;
}

glm::uvec3 GridFrameCut::cell(std::size_t i, std::size_t j) const
{
    const auto ui = static_cast<std::uint32_t>(i), uj = static_cast<std::uint32_t>(j);
    if (horizontal_)
        return {ui, layer_, uj};
    const glm::uvec2 column = columns_.at(i);
    return {column.x, uj, column.y};
}

std::optional<GridFrameCut::Range> GridFrameCut::inside(glm::uvec3 first, std::uint32_t side, const Range& within) const
{
    const auto clip = [](std::size_t& lo, std::size_t& hi, std::uint32_t from, std::uint32_t count) {
        lo = std::max<std::size_t>(lo, from);
        hi = std::min<std::size_t>(hi, static_cast<std::size_t>(from) + count);
    };
    Range range = within;
    if (horizontal_) {
        if (layer_ < first.y || layer_ - first.y >= side)
            return std::nullopt;
        clip(range.i0, range.i1, first.x, side);
        clip(range.j0, range.j1, first.z, side);
    } else {
        clip(range.j0, range.j1, first.y, side);
        // The line crosses the square of the cube in x and z once, so its columns follow each other.
        range.i0 = within.i1;
        range.i1 = within.i0;
        for (std::size_t i = within.i0; i < within.i1; ++i) {
            const glm::uvec2 column = columns_[i];
            if (column.x >= first.x && column.x - first.x < side && column.y >= first.z && column.y - first.z < side) {
                range.i0 = std::min(range.i0, i);
                range.i1 = i + 1;
            }
        }
    }
    if (range.empty())
        return std::nullopt;
    return range;
}

PlaneRect GridFrameCut::rect(const Range& range) const
{
    return {{u_.at(range.i0), v_.at(range.j0)}, {u_.at(range.i1), v_.at(range.j1)}};
}

} // namespace thesis::tracing
