// Tests for the cuts through search structures that the window draws: the geometry of a cut
// plane, and the cells of a grid frame that a cut holds. No GPU needed. The cuts of the tracers'
// own structures, with the steps of a ray in them, are tested in TestBrickTracing.cpp.

#include "thesis/tracing/CutPlane.h"
#include "thesis/tracing/GridFrame.h"
#include "thesis/tracing/GridFrameCut.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace thesis;
using Catch::Approx;

namespace {

void checkRect(const std::optional<tracing::PlaneRect>& rect, glm::vec2 lo, glm::vec2 hi)
{
    REQUIRE(rect);
    CHECK(rect->lo.x == Approx(lo.x).margin(1e-5));
    CHECK(rect->lo.y == Approx(lo.y).margin(1e-5));
    CHECK(rect->hi.x == Approx(hi.x).margin(1e-5));
    CHECK(rect->hi.y == Approx(hi.y).margin(1e-5));
}

// A frame of 4 x 2 x 4 cells of size 1 from the origin.
tracing::GridFrame smallFrame()
{
    tracing::GridFrame frame;
    frame.origin = glm::vec3(0.0f);
    frame.cellSize = glm::vec3(1.0f);
    frame.size = {4, 2, 4};
    return frame;
}

} // namespace

TEST_CASE("a vertical cut plane holds its line and meets a box in a rectangle", "[cuts]")
{
    // The line from (1, 2, 1) along (3, 1, 4). Its part in x and z has length 5: u = 5 s.
    const glm::vec3 origin{1.0f, 2.0f, 1.0f}, direction{3.0f, 1.0f, 4.0f};
    const tracing::CutPlane plane = tracing::CutPlane::vertical(origin, direction);
    CHECK_FALSE(plane.isHorizontal());
    CHECK(plane.along().x == Approx(0.6f));
    CHECK(plane.along().y == Approx(0.8f));
    for (const float s : {0.0f, 0.5f, 2.0f}) {
        const glm::vec3 point = origin + s * direction;
        const glm::vec2 uv = plane.coordinates(point);
        CHECK(uv.x == Approx(5.0f * s).margin(1e-5));
        CHECK(uv.y == Approx(2.0f + s));
        CHECK(glm::length(plane.world(uv) - point) < 1e-5f);
    }

    // In x and z the line is (1 + 0.6 u, 1 + 0.8 u). It is inside x in [4, 7] for u in [5, 10] and
    // inside z in [3, 9] for u in [2.5, 10]: inside both for u in [5, 10].
    checkRect(plane.cut({{4.0f, 0.0f, 3.0f}, {7.0f, 1.0f, 9.0f}}), {5.0f, 0.0f}, {10.0f, 1.0f});
    // Inside z in [0, 2] only for u up to 1.25: no u is inside both.
    CHECK_FALSE(plane.cut({{4.0f, 0.0f, 0.0f}, {7.0f, 1.0f, 2.0f}}));
    // Behind the start of the line counts too: the plane goes on in both directions. Inside x in
    // [-2, -0.2] for u in [-5, -2], inside z in [-5, 0] for u in [-7.5, -1.25].
    checkRect(plane.cut({{-2.0f, 5.0f, -5.0f}, {-0.2f, 6.0f, 0.0f}}), {-5.0f, 5.0f}, {-2.0f, 6.0f});
}

TEST_CASE("a vertical cut plane along an axis, through a face, and of a vertical line", "[cuts]")
{
    // Along z at x = 2: the box with its low face at x = 2 holds the plane, faces count.
    const tracing::CutPlane alongZ = tracing::CutPlane::vertical({2.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f});
    checkRect(alongZ.cut({{2.0f, 0.0f, 1.0f}, {3.0f, 1.0f, 4.0f}}), {1.0f, 0.0f}, {4.0f, 1.0f});
    CHECK_FALSE(alongZ.cut({{0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 4.0f}}));

    // A vertical line lies in every vertical plane through it: the one along x is taken.
    const tracing::CutPlane up = tracing::CutPlane::vertical({1.0f, 0.0f, 1.0f}, {0.0f, -1.0f, 0.0f});
    CHECK(up.along() == glm::vec2(1.0f, 0.0f));
    CHECK_THROWS_AS(tracing::CutPlane::vertical(glm::vec3(0.0f), glm::vec3(0.0f)), std::invalid_argument);
}

TEST_CASE("a horizontal cut plane meets the boxes around its height", "[cuts]")
{
    const tracing::CutPlane plane = tracing::CutPlane::horizontal(0.5f);
    CHECK(plane.isHorizontal());
    checkRect(plane.cut({{0.0f, 0.0f, 1.0f}, {2.0f, 1.0f, 3.0f}}), {0.0f, 1.0f}, {2.0f, 3.0f});
    CHECK_FALSE(plane.cut({{0.0f, 0.6f, 1.0f}, {2.0f, 1.0f, 3.0f}}));
    CHECK(plane.world({2.0f, 3.0f}) == glm::vec3(2.0f, 0.5f, 3.0f));
    CHECK(plane.coordinates({2.0f, 7.0f, 3.0f}) == glm::vec2(2.0f, 3.0f));
}

TEST_CASE("a horizontal cut through a grid frame holds the layer at its height", "[cuts]")
{
    const tracing::GridFrame frame = smallFrame();
    // On the side between the two layers: the upper one.
    const tracing::GridFrameCut middle(frame, tracing::CutPlane::horizontal(1.0f));
    CHECK(middle.cellCount() == 16);
    CHECK(middle.u() == std::vector<float>{0.0f, 1.0f, 2.0f, 3.0f, 4.0f});
    CHECK(middle.v() == std::vector<float>{0.0f, 1.0f, 2.0f, 3.0f, 4.0f});
    CHECK(middle.cell(2, 3) == glm::uvec3(2, 1, 3));
    // The top of the frame belongs to the top layer; above it there is no cell.
    CHECK(tracing::GridFrameCut(frame, tracing::CutPlane::horizontal(2.0f)).cell(0, 0) == glm::uvec3(0, 1, 0));
    CHECK(tracing::GridFrameCut(frame, tracing::CutPlane::horizontal(2.5f)).cellCount() == 0);

    // The cut cells inside a cube: only cubes around layer 1 hold any.
    const auto inCube = middle.inside({2, 0, 0}, 2, middle.all());
    REQUIRE(inCube);
    CHECK((inCube->i0 == 2 && inCube->i1 == 4 && inCube->j0 == 0 && inCube->j1 == 2));
    CHECK_FALSE(middle.inside({0, 0, 0}, 1, middle.all()));
    checkRect(middle.rect(*inCube), {2.0f, 0.0f}, {4.0f, 2.0f});
}

TEST_CASE("a vertical cut through a grid frame holds the columns its line crosses", "[cuts]")
{
    const tracing::GridFrame frame = smallFrame();
    const float root2 = std::sqrt(2.0f);

    // The diagonal from (0, 0.5) in x and z: it crosses z = 1, x = 1, z = 2, x = 2, z = 3, x = 3
    // and leaves at z = 4, each 0.5 further along x. Seven columns, from bottom to top.
    const tracing::GridFrameCut diagonal(frame, tracing::CutPlane::vertical({0.0f, 0.0f, 0.5f}, {1.0f, 0.3f, 1.0f}));
    REQUIRE(diagonal.u().size() == 8);
    for (std::size_t i = 0; i < 8; ++i)
        CHECK(diagonal.u()[i] == Approx(0.5f * root2 * static_cast<float>(i)).margin(1e-5));
    CHECK(diagonal.v() == std::vector<float>{0.0f, 1.0f, 2.0f});
    CHECK(diagonal.cellCount() == 14);
    const glm::uvec2 columns[] = {{0, 0}, {0, 1}, {1, 1}, {1, 2}, {2, 2}, {2, 3}, {3, 3}};
    for (std::size_t i = 0; i < 7; ++i)
        CHECK(diagonal.cell(i, 1) == glm::uvec3(columns[i].x, 1, columns[i].y));

    // The columns inside a cube follow each other along u.
    const auto low = diagonal.inside({0, 0, 0}, 2, diagonal.all());
    REQUIRE(low);
    CHECK((low->i0 == 0 && low->i1 == 3 && low->j0 == 0 && low->j1 == 2));
    checkRect(diagonal.rect(*low), {0.0f, 0.0f}, {1.5f * root2, 2.0f});
    const auto high = diagonal.inside({2, 0, 2}, 2, diagonal.all());
    REQUIRE(high);
    CHECK((high->i0 == 4 && high->i1 == 7));
    CHECK_FALSE(diagonal.inside({2, 0, 0}, 2, diagonal.all()));
}

TEST_CASE("a vertical cut through corners and sides of cells takes each column once", "[cuts]")
{
    const tracing::GridFrame frame = smallFrame();
    // Through the corners (1, 1), (2, 2), (3, 3): it crosses x and z there at once.
    const tracing::GridFrameCut corners(frame, tracing::CutPlane::vertical(glm::vec3(0.0f), {1.0f, 0.0f, 1.0f}));
    REQUIRE(corners.u().size() == 5);
    for (std::size_t i = 0; i < 4; ++i)
        CHECK(corners.cell(i, 0) == glm::uvec3(i, 0, i));

    // On the side x = 2 between two columns of cells: the upper one, x = 2.
    const tracing::GridFrameCut side(frame, tracing::CutPlane::vertical({2.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));
    REQUIRE(side.all().i1 == 4);
    for (std::size_t i = 0; i < 4; ++i)
        CHECK(side.cell(i, 0) == glm::uvec3(2, 0, i));

    // A line outside the frame: no cell.
    const tracing::GridFrameCut outside(frame, tracing::CutPlane::vertical({10.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));
    CHECK(outside.cellCount() == 0);
    CHECK(outside.all().empty());
}
