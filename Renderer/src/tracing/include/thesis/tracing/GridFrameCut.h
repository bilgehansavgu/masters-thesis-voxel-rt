#pragma once

// Side: CPU

#include "thesis/tracing/CutPlane.h"
#include "thesis/tracing/GridFrame.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace thesis::tracing {

// The cells of a grid frame that a cut plane passes through, for the diagrams of the tracers whose
// structure stands on a grid frame. In the cut the cells form a grid whose lines need not be
// evenly spaced: cut cell (i, j) lies between u[i] and u[i + 1] and between v[j] and v[j + 1].
//
// A horizontal cut holds the layer of cells at its height. A vertical cut holds the columns of
// cells whose square in x and z its line crosses, in order along u, each from the bottom to the
// top of the frame. A plane on the side between two cells takes the upper one (the one with the
// larger x, y or z), so two neighbour cells never both lie in the cut.
class GridFrameCut {
public:
    // Cut cells i0 .. i1 - 1 along u and j0 .. j1 - 1 along v.
    struct Range {
        std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0;
        [[nodiscard]] bool empty() const { return i0 >= i1 || j0 >= j1; }
    };

    GridFrameCut(const GridFrame& frame, const CutPlane& plane);

    // The lines between the cells; both are empty if the plane misses the frame.
    [[nodiscard]] const std::vector<float>& u() const { return u_; }
    [[nodiscard]] const std::vector<float>& v() const { return v_; }
    [[nodiscard]] Range all() const;
    [[nodiscard]] std::uint64_t cellCount() const;
    // The cell of the frame that is cut cell (i, j).
    [[nodiscard]] glm::uvec3 cell(std::size_t i, std::size_t j) const;
    // The cut cells of `within` that lie in the cube of `side` cells along each axis from cell
    // `first`, or none.
    [[nodiscard]] std::optional<Range> inside(glm::uvec3 first, std::uint32_t side, const Range& within) const;
    // The rectangle that the cut cells of `range` cover.
    [[nodiscard]] PlaneRect rect(const Range& range) const;

private:
    bool horizontal_ = true;
    std::uint32_t layer_ = 0;         // horizontal: the y of its cells
    std::vector<glm::uvec2> columns_; // vertical: x and z of each column, in order along u
    std::vector<float> u_;
    std::vector<float> v_;
};

} // namespace thesis::tracing
