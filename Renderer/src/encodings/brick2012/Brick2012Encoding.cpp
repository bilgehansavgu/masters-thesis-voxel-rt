// ============================================================================
// READING ORDER: 10 / 38  (Prev: BrickBuffers.h -> Next: BitmaskBuffers.h)
// ============================================================================
// PURPOSE:
// Implements all 4 variants of the Reichl et al. (2012) brick encoding:
//   - `brick2012_inline`     (32-bit cells, inline normals, no mipmap)
//   - `brick2012_split`      (16-bit cells, separate `attributes` buffer, no mipmap)
//   - `brick2012_inline_mip` (inline + 2D min/max height mipmap pyramid)
//   - `brick2012_split_mip`  (split  + 2D min/max height mipmap pyramid)
//
// KEY MECHANISMS TO READ IN THIS FILE:
// 1. `encodeInline` vs. `encodeSplit`:
//    Notice how `encodeSplit` puts `N` row-prefix-sum words at the start of each
//    brick's `indirection` slice so a shader can locate a `HEIGHT` cell's normal
//    in `attributes` without storing any pointer inside the 16-bit cell!
// 2. `encodeMipmap` (2D Min/Max Height Pyramid):
//    Level 0 (not stored) is `[lowest, highest]` height per column.
//    Level `L` (`1 .. log2(N)-1`) takes the `min(lowest)` and `max(highest)` of
//    each `2 x 2` quad of level `L - 1` cells and packs them into 16 bits!
// 3. `leavesOf` (Sub-Brick Leaf Boxes, `leafSize < N`):
//    Iterates over every set occupancy bit (`bits &= bits - 1` clears the lowest
//    set bit; `std::countr_zero(bits)` gets its bit index in 1 hardware instruction!),
//    assigns each voxel to its `leafSize^3` sub-cube, and builds one tight world-space
//    AABB per non-empty leaf. Each leaf primitive gets a copy of its brick's `BrickRecord`
//    in `table`, so `decode()` detects distinct bricks wherever `record.cellBase` changes!
// 4. Parallel Error Handling (`EncodedBrick::error`):
//    Exceptions escaping `std::for_each(std::execution::par, ...)` call `std::terminate()`,
//    so worker threads record an error pointer and the main thread throws afterward.
// ============================================================================

#include "thesis/brick2012/BrickBuffers.h"
#include "thesis/brick2012/ColumnBrick.h"
#include "thesis/encoding/Encoding.h"
#include "thesis/shared/Bindings.h"
#include "thesis/shared/Brick2012.h"

#include <glm/common.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <execution>
#include <format>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>

namespace thesis::brick2012 {
namespace {

enum class Layout : std::uint32_t {
    Inline = THESIS_BRICK_LAYOUT_INLINE,
    Split = THESIS_BRICK_LAYOUT_SPLIT,
};

constexpr std::uint32_t kMaxBricksPerAxis = 1u << THESIS_BRICK_COORDINATE_BITS;

std::uint16_t packRun(const Run& run, bool last)
{
    return static_cast<std::uint16_t>(run.start | ((run.length - 1u) << THESIS_RUN_LENGTH_SHIFT) |
                                      (last ? THESIS_RUN_LAST_BIT : 0u));
}

Run unpackRun(std::uint16_t word)
{
    return {static_cast<std::uint8_t>(word & THESIS_RUN_START_MASK),
            static_cast<std::uint8_t>(((word >> THESIS_RUN_LENGTH_SHIFT) & THESIS_RUN_LENGTH_MASK) + 1u)};
}

// One brick encoded on its own. Offsets inside it count from the start of the brick's data.
struct EncodedBrick {
    std::uint32_t axis = 0;
    core::Aabb bounds{};
    std::vector<std::uint32_t> cells; // one value per cell; written as 16 or 32 bits
    std::vector<std::uint16_t> indirection;
    std::vector<std::uint16_t> attributes; // split layout only
    std::vector<std::uint16_t> mipmap;     // encodings with mipmap only
    std::vector<core::Aabb> leaves;        // one primitive each (encoding::EncodeOptions::leafSize)
    ColumnStatistics statistics;
    const char* error = nullptr; // set instead of throwing: this runs inside a parallel loop
};

void encodeInline(const ColumnBrick& columns, EncodedBrick& out)
{
    for (std::uint32_t cell = 0; cell < columns.cellCount(); ++cell) {
        const std::span<const Run> runs = columns.runs(cell);
        const std::span<const std::uint16_t> normals = columns.normals(cell);
        if (normals.empty()) {
            out.cells.push_back(THESIS_CELL_EMPTY);
        } else if (normals.size() == 1) {
            out.cells.push_back(THESIS_CELL_HEIGHT |
                                (static_cast<std::uint32_t>(runs[0].start) << THESIS_CELL_HEIGHT_SHIFT) |
                                (static_cast<std::uint32_t>(normals[0]) << THESIS_CELL_NORMAL_SHIFT));
        } else {
            const std::size_t offset = out.indirection.size();
            if (offset > THESIS_CELL_OFFSET_MAX_INLINE) {
                out.error = "has more run data than a pointer cell can address";
                return;
            }
            out.cells.push_back(THESIS_CELL_POINTER | (static_cast<std::uint32_t>(offset) << THESIS_CELL_OFFSET_SHIFT));
            for (std::size_t i = 0; i < runs.size(); ++i) {
                out.indirection.push_back(packRun(runs[i], i + 1 == runs.size()));
            }
            out.indirection.insert(out.indirection.end(), normals.begin(), normals.end());
        }
    }
}

void encodeSplit(const ColumnBrick& columns, EncodedBrick& out)
{
    const std::uint32_t n = columns.brickSize;
    std::uint32_t heightCellsTotal = 0;
    for (std::uint32_t cell = 0; cell < columns.cellCount(); ++cell) {
        heightCellsTotal += columns.normals(cell).size() == 1 ? 1u : 0u;
    }

    out.indirection.assign(n, 0); // word v: number of height cells in the rows before row v
    std::vector<std::uint16_t> pointerNormals;
    std::uint32_t heightCellsSoFar = 0;
    for (std::uint32_t cell = 0; cell < columns.cellCount(); ++cell) {
        if (cell % n == 0) {
            out.indirection[cell / n] = static_cast<std::uint16_t>(heightCellsSoFar);
        }
        const std::span<const Run> runs = columns.runs(cell);
        const std::span<const std::uint16_t> normals = columns.normals(cell);
        if (normals.empty()) {
            out.cells.push_back(THESIS_CELL_EMPTY);
        } else if (normals.size() == 1) {
            out.cells.push_back(THESIS_CELL_HEIGHT |
                                (static_cast<std::uint32_t>(runs[0].start) << THESIS_CELL_HEIGHT_SHIFT));
            out.attributes.push_back(normals[0]);
            ++heightCellsSoFar;
        } else {
            const std::size_t offset = out.indirection.size();
            if (offset > THESIS_CELL_OFFSET_MAX_SPLIT) {
                out.error = "has more run data than a 16-bit pointer cell can address";
                return;
            }
            out.cells.push_back(THESIS_CELL_POINTER | (static_cast<std::uint32_t>(offset) << THESIS_CELL_OFFSET_SHIFT));
            // Index of the column's first normal: after all height cells and earlier columns.
            out.indirection.push_back(static_cast<std::uint16_t>(heightCellsTotal + pointerNormals.size()));
            for (std::size_t i = 0; i < runs.size(); ++i) {
                out.indirection.push_back(packRun(runs[i], i + 1 == runs.size()));
            }
            pointerNormals.insert(pointerNormals.end(), normals.begin(), normals.end());
        }
    }
    out.attributes.insert(out.attributes.end(), pointerNormals.begin(), pointerNormals.end());
}

// Number of levels of the min/max mipmap of a brick with N = brickSize: log2(N) - 1.
std::uint32_t mipmapLevelsOf(std::uint32_t brickSize)
{
    return static_cast<std::uint32_t>(std::countr_zero(brickSize)) - 1u;
}

std::uint16_t packMipmapCell(std::uint32_t lowest, std::uint32_t highest)
{
    return static_cast<std::uint16_t>(lowest | (highest << THESIS_MIP_HIGH_SHIFT));
}

// The min/max mipmap of one brick: for each square of 2^L x 2^L cells, the lowest and the
// highest height of a filled voxel in its columns. Level 1 comes from the columns, each higher
// level from the four cells below it.
void encodeMipmap(const ColumnBrick& columns, EncodedBrick& out)
{
    const std::uint32_t n = columns.brickSize;
    out.mipmap.assign(THESIS_MIP_CELLS_OF_BRICK(n), std::uint16_t{THESIS_MIP_EMPTY});

    // Level 0 is not stored: the lowest and the highest filled voxel of each column.
    std::vector<std::uint16_t> below(columns.cellCount(), std::uint16_t{THESIS_MIP_EMPTY});
    for (std::uint32_t cell = 0; cell < columns.cellCount(); ++cell) {
        const std::span<const Run> runs = columns.runs(cell);
        if (!runs.empty()) {
            below[cell] = packMipmapCell(runs.front().start, runs.back().start + runs.back().length - 1u);
        }
    }

    for (std::uint32_t level = 1; level <= mipmapLevelsOf(n); ++level) {
        const std::uint32_t side = n >> level;
        const std::uint32_t start = THESIS_MIP_LEVEL_START(n, level);
        for (std::uint32_t y = 0; y < side; ++y) {
            for (std::uint32_t x = 0; x < side; ++x) {
                std::uint32_t lowest = THESIS_MIP_LOW_MASK;
                std::uint32_t highest = 0;
                for (std::uint32_t child = 0; child < 4; ++child) {
                    const std::uint16_t value = below[(2 * x + child % 2) + (2 * side) * (2 * y + child / 2)];
                    lowest = std::min<std::uint32_t>(lowest, value & THESIS_MIP_LOW_MASK);
                    highest = std::max<std::uint32_t>(highest, (value >> THESIS_MIP_HIGH_SHIFT) & THESIS_MIP_HIGH_MASK);
                }
                out.mipmap[start + x + side * y] = packMipmapCell(lowest, highest);
            }
        }
        below.assign(out.mipmap.begin() + start, out.mipmap.begin() + start + side * side);
    }
}

// The box around the filled voxels of a brick, in world space.
core::Aabb boundsOf(const ColumnBrick& columns, const glm::uvec3& coordinate, const voxel::VoxelGrid& grid)
{
    const std::uint32_t n = columns.brickSize;
    glm::uvec3 lo(n);
    glm::uvec3 hi(0);
    for (std::uint32_t cell = 0; cell < columns.cellCount(); ++cell) {
        const std::span<const Run> runs = columns.runs(cell);
        if (runs.empty()) {
            continue;
        }
        const std::uint32_t top = runs.back().start + runs.back().length - 1u;
        lo = glm::min(lo, voxelOfColumn(columns.axis, cell % n, cell / n, runs.front().start));
        hi = glm::max(hi, voxelOfColumn(columns.axis, cell % n, cell / n, top));
    }
    const glm::uvec3 first = coordinate * n;
    return core::Aabb{grid.origin + grid.voxelSize * glm::vec3(first + lo),
                      grid.origin + grid.voxelSize * glm::vec3(first + hi + 1u)};
}

// The leaves of a brick: for each cube of leafSize^3 voxels that holds a filled voxel, the box
// around its filled voxels, in world space. The cubes go in the order x + k * (y + k * z), with
// k = N / leafSize cubes along each side.
std::vector<core::Aabb> leavesOf(const voxel::VoxelBrick& brick, std::uint32_t n, std::uint32_t leafSize,
                                 const voxel::VoxelGrid& grid)
{
    const std::uint32_t k = n / leafSize;
    std::vector<glm::uvec3> lo(static_cast<std::size_t>(k) * k * k, glm::uvec3(n));
    std::vector<glm::uvec3> hi(lo.size(), glm::uvec3(0));
    std::vector<bool> filled(lo.size(), false);
    for (std::size_t word = 0; word < brick.occupancy.size(); ++word) {
        for (std::uint64_t bits = brick.occupancy[word]; bits != 0; bits &= bits - 1) {
            // Bit x + N * (y + N * z) is voxel (x, y, z) of the brick (VoxelModel.h).
            const auto index = static_cast<std::uint32_t>(word * 64 + std::countr_zero(bits));
            const glm::uvec3 voxel(index % n, (index / n) % n, index / (n * n));
            const glm::uvec3 cube = voxel / leafSize;
            const std::size_t leaf = cube.x + k * (cube.y + k * cube.z);
            lo[leaf] = glm::min(lo[leaf], voxel);
            hi[leaf] = glm::max(hi[leaf], voxel);
            filled[leaf] = true;
        }
    }
    const glm::uvec3 first = brick.coordinate * n;
    std::vector<core::Aabb> leaves;
    for (std::size_t leaf = 0; leaf < lo.size(); ++leaf) {
        if (filled[leaf]) {
            leaves.push_back(core::Aabb{grid.origin + grid.voxelSize * glm::vec3(first + lo[leaf]),
                                        grid.origin + grid.voxelSize * glm::vec3(first + hi[leaf] + 1u)});
        }
    }
    return leaves;
}

std::vector<std::byte> toBytes(const void* data, std::size_t bytes)
{
    // Padded to whole 32-bit words (a shader reads 32-bit words), and never empty.
    std::vector<std::byte> result(std::max<std::size_t>((bytes + 3) / 4 * 4, 4), std::byte{0});
    if (bytes > 0) {
        std::memcpy(result.data(), data, bytes);
    }
    return result;
}

const std::vector<std::byte>& bufferAt(const core::Scene& scene, std::uint32_t binding)
{
    for (const core::PrimitiveData& data : scene.primitiveData) {
        if (data.binding == binding) {
            return data.bytes;
        }
    }
    throw std::runtime_error("brick2012: scene '" + scene.name + "' has no buffer at binding " +
                             std::to_string(binding));
}

template <typename T>
T valueAt(const std::vector<std::byte>& bytes, std::uint64_t index)
{
    if ((index + 1) * sizeof(T) > bytes.size()) {
        throw std::runtime_error("brick2012: the encoded data ends too early");
    }
    T value;
    std::memcpy(&value, bytes.data() + index * sizeof(T), sizeof(T));
    return value;
}

class Brick2012Encoding final : public encoding::IEncoding {
public:
    Brick2012Encoding(Layout layout, bool mipmap) : layout_(layout), mipmap_(mipmap) {}

    std::string_view name() const override
    {
        if (layout_ == Layout::Inline) {
            return mipmap_ ? "brick2012_inline_mip" : "brick2012_inline";
        }
        return mipmap_ ? "brick2012_split_mip" : "brick2012_split";
    }

    bool splitsLeaves() const override { return true; }

protected:
    encoding::EncodedModel encodeModel(const voxel::VoxelModel& model, std::uint32_t leafSize) const override
    {
        model.validate();
        const std::uint32_t n = model.grid.brickSize;
        const glm::uvec3 bricksPerAxis = model.grid.size / n;
        if (std::max({bricksPerAxis.x, bricksPerAxis.y, bricksPerAxis.z}) > kMaxBricksPerAxis) {
            throw std::runtime_error(std::string(name()) + ": the grid has more than " +
                                     std::to_string(kMaxBricksPerAxis) + " bricks along one axis");
        }

        // 1. Encode every brick on its own, in parallel.
        std::vector<EncodedBrick> encoded(model.bricks.size());
        std::vector<std::size_t> order(model.bricks.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::for_each(std::execution::par, order.begin(), order.end(), [&](std::size_t i) {
            const voxel::VoxelBrick& brick = model.bricks[i];
            EncodedBrick& out = encoded[i];
            out.axis = choosePrimaryAxis(brick);
            const ColumnBrick columns = toColumns(brick, n, out.axis);
            out.statistics.add(columns);
            out.bounds = boundsOf(columns, brick.coordinate, model.grid);
            // A leaf of the brick size is the brick, with the box of the brick.
            out.leaves = leafSize == n ? std::vector<core::Aabb>{out.bounds} : leavesOf(brick, n, leafSize, model.grid);
            if (layout_ == Layout::Inline) {
                encodeInline(columns, out);
            } else {
                encodeSplit(columns, out);
            }
            if (mipmap_) {
                encodeMipmap(columns, out);
            }
        });

        // 2. Join the bricks into the buffers and note where each brick starts.
        const std::uint64_t cellsPerBrick = static_cast<std::uint64_t>(n) * n;
        std::uint64_t indirectionWords = 0;
        std::uint64_t attributeWords = 0;
        for (std::size_t i = 0; i < encoded.size(); ++i) {
            if (encoded[i].error != nullptr) {
                const glm::uvec3& at = model.bricks[i].coordinate;
                throw std::runtime_error(std::string(name()) + ": brick (" + std::to_string(at.x) + ", " +
                                         std::to_string(at.y) + ", " + std::to_string(at.z) + ") " + encoded[i].error);
            }
            indirectionWords += encoded[i].indirection.size();
            attributeWords += encoded[i].attributes.size();
        }
        if (std::max({cellsPerBrick * encoded.size(), indirectionWords, attributeWords}) > 0xFFFFFFFFull) {
            throw std::runtime_error(std::string(name()) + ": the model is too large for 32-bit offsets");
        }

        const std::size_t cellBytes = layout_ == Layout::Inline ? 4 : 2;
        std::vector<BrickRecord> table;
        std::vector<std::byte> cells(static_cast<std::size_t>(cellsPerBrick) * encoded.size() * cellBytes);
        std::vector<std::uint16_t> indirection;
        std::vector<std::uint16_t> attributes;
        std::vector<std::uint16_t> mipmap; // the same number of cells for each brick, in brick order
        if (mipmap_) {
            mipmap.reserve(encoded.size() * THESIS_MIP_CELLS_OF_BRICK(n));
        }
        table.reserve(encoded.size());
        indirection.reserve(static_cast<std::size_t>(indirectionWords));
        attributes.reserve(static_cast<std::size_t>(attributeWords));

        encoding::EncodedModel result;
        ColumnStatistics statistics;
        core::Scene& scene = result.scene;
        scene.name = model.name;
        scene.primitiveKind = std::string(name());
        // Every brick lies inside one cell of the brick grid.
        scene.primitiveGrid =
            core::RegularGrid{model.grid.origin, model.grid.voxelSize * static_cast<float>(n), bricksPerAxis};
        scene.primitiveBounds.reserve(encoded.size());
        std::size_t leafCount = 0;
        for (std::size_t i = 0; i < encoded.size(); ++i) {
            const EncodedBrick& brick = encoded[i];
            const glm::uvec3& at = model.bricks[i].coordinate;
            const auto cellBase = static_cast<std::uint32_t>(cellsPerBrick * i);
            // One primitive per leaf: each leaf has its own box and a copy of the record of its
            // brick, so the brick test finds the brick's data from the primitive alone.
            const BrickRecord record{at.x | (at.y << THESIS_BRICK_COORDINATE_BITS) |
                                         (at.z << (2 * THESIS_BRICK_COORDINATE_BITS)) |
                                         (brick.axis << THESIS_BRICK_AXIS_SHIFT),
                                     cellBase, static_cast<std::uint32_t>(indirection.size()),
                                     static_cast<std::uint32_t>(attributes.size())};
            for (const core::Aabb& leaf : brick.leaves) {
                result.bricks.push_back({at, static_cast<int>(brick.axis)});
                table.push_back(record);
                scene.primitiveBounds.push_back(leaf);
                scene.bounds.extend(leaf);
            }
            leafCount += brick.leaves.size();

            std::byte* target = cells.data() + static_cast<std::size_t>(cellBase) * cellBytes;
            if (layout_ == Layout::Inline) {
                std::memcpy(target, brick.cells.data(), brick.cells.size() * sizeof(std::uint32_t));
            } else {
                for (std::size_t cell = 0; cell < brick.cells.size(); ++cell) {
                    const auto value = static_cast<std::uint16_t>(brick.cells[cell]);
                    std::memcpy(target + cell * sizeof(value), &value, sizeof(value));
                }
            }
            indirection.insert(indirection.end(), brick.indirection.begin(), brick.indirection.end());
            attributes.insert(attributes.end(), brick.attributes.begin(), brick.attributes.end());
            mipmap.insert(mipmap.end(), brick.mipmap.begin(), brick.mipmap.end());
            statistics.add(brick.statistics);
        }

        const BrickModelHeader header{model.grid.origin,
                                      model.grid.voxelSize,
                                      model.grid.size,
                                      n,
                                      static_cast<std::uint32_t>(encoded.size()),
                                      static_cast<std::uint32_t>(layout_),
                                      mipmap_ ? mipmapLevelsOf(n) : 0u,
                                      0};
        const std::uint64_t totalCells = statistics.emptyCells + statistics.heightCells + statistics.pointerCells;
        std::string cellsDescription =
            layout_ == Layout::Inline
                ? "The 2D N x N column grid of every brick (4 B/cell: 32-bit inline words).\n"
                  "Allocates all N x N columns per brick, empty columns included."
                : "The 2D N x N column grid of every brick (2 B/cell: 16-bit split words, half the width of inline).\n"
                  "Allocates all N x N columns per brick, empty columns included.";
        if (totalCells > 0) {
            const double denom = static_cast<double>(totalCells);
            cellsDescription += std::format("\nThis scene: {:.1f}% empty, {:.1f}% single-voxel, {:.1f}% multi-voxel.",
                                            100.0 * static_cast<double>(statistics.emptyCells) / denom,
                                            100.0 * static_cast<double>(statistics.heightCells) / denom,
                                            100.0 * static_cast<double>(statistics.pointerCells) / denom);
        }

        scene.primitiveData.push_back(
            {THESIS_BINDING_BRICK_HEADER, "header", toBytes(&header, sizeof(header)),
             "Model-wide constants (48 B): world origin, voxel size, grid dimensions, brick size N, "
             "brick count, layout flag, and mipmap levels."});
        scene.primitiveData.push_back(
            {THESIS_BINDING_BRICK_TABLE, "brick table", toBytes(table.data(), table.size() * sizeof(BrickRecord)),
             "Directory of one 16 B record per primitive: brick grid coordinate, primary axis (X/Y/Z), "
             "and start offsets into the cell, indirection, and attribute buffers. A brick cut into "
             "leaves has one copy of its record per leaf."});
        scene.primitiveData.push_back(
            {THESIS_BINDING_BRICK_CELLS, "cells", std::move(cells), std::move(cellsDescription)});
        scene.primitiveData.push_back(
            {THESIS_BINDING_BRICK_INDIRECTION, "indirection",
             toBytes(indirection.data(), indirection.size() * sizeof(std::uint16_t)),
             layout_ == Layout::Inline
                 ? "Extra data for columns with 2+ voxels: 16-bit RLE runs (start height + length) "
                   "followed directly by the 16-bit octahedral normals of those voxels."
                 : "First N 16-bit row counts per brick (single-voxel cells before each row), then per "
                   "multi-voxel column: its first normal index followed by its 16-bit RLE runs (start + length)."});
        if (layout_ == Layout::Split) {
            scene.primitiveData.push_back({THESIS_BINDING_BRICK_ATTRIBUTES, "attributes",
                                           toBytes(attributes.data(), attributes.size() * sizeof(std::uint16_t)),
                                           "Packed 16-bit octahedral normals (2 B instead of 12 B for three floats) - "
                                           "one per filled voxel, zero bytes spent on empty space."});
        }
        if (mipmap_) {
            scene.primitiveData.push_back(
                {THESIS_BINDING_BRICK_MIPMAP, "mipmap", toBytes(mipmap.data(), mipmap.size() * sizeof(std::uint16_t)),
                 std::format("2D height pyramid of 16-bit [lowest, highest] filled voxel heights "
                             "((N^2 - 4)/3 words = {} B per {}^3 brick) used to skip empty column squares.",
                             2u * THESIS_MIP_CELLS_OF_BRICK(n), n)});
        }

        result.statistics = statistics.toJson();
        result.statistics["encoding"] = name();
        result.statistics["brick_size"] = n;
        result.statistics["leaf_size"] = leafSize;
        result.statistics["leaves"] = leafCount;
        result.statistics["mipmap_levels"] = header.mipmapLevels;
        result.statistics["memory"] = encoding::memoryReport(scene).toJson(statistics.voxels);
        return result;
    }

public:
    voxel::VoxelModel decode(const core::Scene& scene) const override
    {
        const std::vector<std::byte>& headerBytes = bufferAt(scene, THESIS_BINDING_BRICK_HEADER);
        const std::vector<std::byte>& table = bufferAt(scene, THESIS_BINDING_BRICK_TABLE);
        const std::vector<std::byte>& cells = bufferAt(scene, THESIS_BINDING_BRICK_CELLS);
        const std::vector<std::byte>& indirection = bufferAt(scene, THESIS_BINDING_BRICK_INDIRECTION);
        const std::vector<std::byte>* attributes =
            layout_ == Layout::Split ? &bufferAt(scene, THESIS_BINDING_BRICK_ATTRIBUTES) : nullptr;

        const auto header = valueAt<BrickModelHeader>(headerBytes, 0);
        // The mipmap is made from the columns, so decoding does not need it.
        if (header.layout != static_cast<std::uint32_t>(layout_) || !voxel::isSupportedBrickSize(header.brickSize) ||
            header.mipmapLevels != (mipmap_ ? mipmapLevelsOf(header.brickSize) : 0u)) {
            throw std::runtime_error(std::string(name()) + ": scene '" + scene.name + "' is not in this encoding");
        }
        const std::uint32_t n = header.brickSize;

        // One record per primitive. The leaves of one brick follow each other and copy the record
        // of their brick, so a brick is where the cell base changes.
        std::vector<std::size_t> firstRecords;
        const std::size_t records = table.size() / sizeof(BrickRecord);
        for (std::size_t i = 0; i < records; ++i) {
            if (i == 0 || valueAt<BrickRecord>(table, i).cellBase != valueAt<BrickRecord>(table, i - 1).cellBase) {
                firstRecords.push_back(i);
            }
        }
        if (firstRecords.size() != header.brickCount) {
            throw std::runtime_error(std::format("{}: scene '{}' has records of {} bricks, its header {}", name(),
                                                 scene.name, firstRecords.size(), header.brickCount));
        }

        voxel::VoxelModel model;
        model.name = scene.name;
        model.grid = {header.origin, header.voxelSize, header.gridSize, n};
        model.bricks.resize(header.brickCount);
        std::vector<std::string> errors(header.brickCount);
        std::vector<std::size_t> order(header.brickCount);
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::for_each(std::execution::par, order.begin(), order.end(), [&](std::size_t i) {
            try {
                const auto record = valueAt<BrickRecord>(table, firstRecords[i]);
                const glm::uvec3 coordinate(
                    record.position & THESIS_BRICK_COORDINATE_MASK,
                    (record.position >> THESIS_BRICK_COORDINATE_BITS) & THESIS_BRICK_COORDINATE_MASK,
                    (record.position >> (2 * THESIS_BRICK_COORDINATE_BITS)) & THESIS_BRICK_COORDINATE_MASK);
                ColumnBrick columns;
                columns.brickSize = n;
                columns.axis = record.position >> THESIS_BRICK_AXIS_SHIFT;
                if (columns.axis > 2) {
                    throw std::runtime_error(std::string(name()) + ": a brick record has an invalid primary axis");
                }
                if (layout_ == Layout::Inline) {
                    decodeInline(record, cells, indirection, columns);
                } else {
                    decodeSplit(record, cells, indirection, *attributes, columns);
                }
                model.bricks[i] = fromColumns(columns, coordinate);
            } catch (const std::exception& error) {
                errors[i] = error.what();
            }
        });
        for (const std::string& error : errors) {
            if (!error.empty()) {
                throw std::runtime_error(error);
            }
        }
        return model;
    }

    nlohmann::json analyze(const voxel::VoxelModel& model) const override
    {
        return {{"primary_axis_choice", axisChoiceStatistics(model).toJson()}};
    }

private:
    // Reads the run words of one column, starting at `word`. Returns the number of voxels.
    static std::uint32_t readRuns(const std::vector<std::byte>& indirection, std::uint64_t& word,
                                  std::vector<Run>& runs)
    {
        std::uint32_t voxels = 0;
        for (;;) {
            const auto packed = valueAt<std::uint16_t>(indirection, word++);
            runs.push_back(unpackRun(packed));
            voxels += runs.back().length;
            if ((packed & THESIS_RUN_LAST_BIT) != 0) {
                return voxels;
            }
        }
    }

    static void decodeInline(const BrickRecord& record, const std::vector<std::byte>& cells,
                             const std::vector<std::byte>& indirection, ColumnBrick& columns)
    {
        std::vector<Run> runs;
        std::vector<std::uint16_t> normals;
        for (std::uint32_t cell = 0; cell < columns.cellCount(); ++cell) {
            runs.clear();
            normals.clear();
            const auto value = valueAt<std::uint32_t>(cells, static_cast<std::uint64_t>(record.cellBase) + cell);
            const std::uint32_t kind = value & THESIS_CELL_KIND_MASK;
            if (kind == THESIS_CELL_HEIGHT) {
                runs.push_back(
                    {static_cast<std::uint8_t>((value >> THESIS_CELL_HEIGHT_SHIFT) & THESIS_CELL_HEIGHT_MASK), 1});
                normals.push_back(
                    static_cast<std::uint16_t>((value >> THESIS_CELL_NORMAL_SHIFT) & THESIS_CELL_NORMAL_MASK));
            } else if (kind == THESIS_CELL_POINTER) {
                std::uint64_t word =
                    static_cast<std::uint64_t>(record.indirectionBase) + (value >> THESIS_CELL_OFFSET_SHIFT);
                const std::uint32_t voxels = readRuns(indirection, word, runs);
                for (std::uint32_t k = 0; k < voxels; ++k) {
                    normals.push_back(valueAt<std::uint16_t>(indirection, word + k));
                }
            } else if (kind != THESIS_CELL_EMPTY) {
                throw std::runtime_error("brick2012_inline: a cell has an unknown kind");
            }
            columns.appendCell(runs, normals);
        }
    }

    // Finds every normal the way a shader has to: through the row words and the pointer words.
    static void decodeSplit(const BrickRecord& record, const std::vector<std::byte>& cells,
                            const std::vector<std::byte>& indirection, const std::vector<std::byte>& attributes,
                            ColumnBrick& columns)
    {
        const std::uint32_t n = columns.brickSize;
        const auto cellAt = [&](std::uint32_t cell) {
            return valueAt<std::uint16_t>(cells, static_cast<std::uint64_t>(record.cellBase) + cell);
        };
        const auto normalAt = [&](std::uint64_t index) {
            return valueAt<std::uint16_t>(attributes, static_cast<std::uint64_t>(record.attributeBase) + index);
        };

        std::vector<Run> runs;
        std::vector<std::uint16_t> normals;
        for (std::uint32_t cell = 0; cell < columns.cellCount(); ++cell) {
            runs.clear();
            normals.clear();
            const std::uint32_t value = cellAt(cell);
            const std::uint32_t kind = value & THESIS_CELL_KIND_MASK;
            if (kind == THESIS_CELL_HEIGHT) {
                const std::uint32_t row = cell / n;
                std::uint32_t index =
                    valueAt<std::uint16_t>(indirection, static_cast<std::uint64_t>(record.indirectionBase) + row);
                for (std::uint32_t earlier = row * n; earlier < cell; ++earlier) {
                    index += (cellAt(earlier) & THESIS_CELL_KIND_MASK) == THESIS_CELL_HEIGHT ? 1u : 0u;
                }
                runs.push_back(
                    {static_cast<std::uint8_t>((value >> THESIS_CELL_HEIGHT_SHIFT) & THESIS_CELL_HEIGHT_MASK), 1});
                normals.push_back(normalAt(index));
            } else if (kind == THESIS_CELL_POINTER) {
                std::uint64_t word =
                    static_cast<std::uint64_t>(record.indirectionBase) + (value >> THESIS_CELL_OFFSET_SHIFT);
                const std::uint32_t firstNormal = valueAt<std::uint16_t>(indirection, word++);
                const std::uint32_t voxels = readRuns(indirection, word, runs);
                for (std::uint32_t k = 0; k < voxels; ++k) {
                    normals.push_back(normalAt(static_cast<std::uint64_t>(firstNormal) + k));
                }
            } else if (kind != THESIS_CELL_EMPTY) {
                throw std::runtime_error("brick2012_split: a cell has an unknown kind");
            }
            columns.appendCell(runs, normals);
        }
    }

    bool skipsEmptySpace() const override { return mipmap_; }
    std::string skippingTwin() const override { return std::string(Brick2012Encoding(layout_, !mipmap_).name()); }
    std::vector<encoding::EncodingSetting> settings() const override
    {
        return {{"Bit layout", layout_ == Layout::Inline ? "inline" : "split",
                 layout_ == Layout::Inline
                     ? "Inline 2012 layout (Reichl et al. 2012)\n"
                       "Projects each N^3 brick onto a 2D N x N grid of 32-bit (4 B) columns:\n"
                       "- 0 voxels: empty | 1 voxel: height + 16-bit normal stored right in the cell\n"
                       "- 2+ voxels: pointer to 16-bit RLE runs (start, length) + normals in indirection\n"
                       "Trade-off: instant normal lookup on hit, but 2x wider cells (even empty columns take 4 B)."
                     : "Split 2012 layout\n"
                       "Same 2D column grid and RLE runs as inline, shrunk to 16-bit (2 B) cells by moving "
                       "all 16-bit normals into a separate attributes buffer (0 normal bytes on empty columns).\n"
                       "On a single-voxel hit, shading uses a per-row count and scans earlier cells in that row.\n"
                       "Trade-off: half the grid bandwidth during traversal, at the cost of a row scan on hit."},
                {"Mipmap", mipmap_ ? "on" : "off",
                 mipmap_ ? "2D min/max height mipmap (Reichl et al. 2012)\n"
                           "Adds a height pyramid per brick ((N^2 - 4)/3 16-bit words; 680 B at 32^3) holding the "
                           "lowest and highest filled voxel in each 2x2 .. (N/2)x(N/2) square of columns.\n"
                           "Rays passing above or below a square's range leap over the whole square in one step.\n"
                           "Trade-off: cuts column visits, but extra mipmap reads and warp divergence can cost time."
                         : "Plain 1x1 column walk\n"
                           "Steps across each brick's 2D grid one column at a time with no extra mipmap memory.\n"
                           "Keeps traversal logic simple and uniform across threads in a warp."}};
    }

    Layout layout_;
    bool mipmap_;
};

} // namespace
} // namespace thesis::brick2012

namespace thesis::plugins {

void registerBrick2012Encodings(encoding::EncodingRegistry& registry)
{
    registry.add(
        "brick2012_inline",
        "2012 brick format (inline): 32-bit primary grid cells (height + 16-bit normal inline) and 16-bit RLE runs "
        "in indirection for multi-voxel columns. Instant normal read on hit, 2x wider cells than split.",
        [] { return std::make_unique<brick2012::Brick2012Encoding>(brick2012::Layout::Inline, false); },
        core::Pick::Default);
    registry.add(
        "brick2012_split",
        "2012 brick format (split): 16-bit primary grid cells and 16-bit RLE runs, with 16-bit normals packed in "
        "a separate attributes buffer. Half the cell width of inline; scans earlier cells in the hit row for a normal.",
        [] { return std::make_unique<brick2012::Brick2012Encoding>(brick2012::Layout::Split, false); });
    registry.add("brick2012_inline_mip",
                 "Inline 2012 layout + 2D min/max height mipmap ((N^2 - 4)/3 16-bit words/brick) to skip squares of "
                 "columns the ray passes above or below.",
                 [] { return std::make_unique<brick2012::Brick2012Encoding>(brick2012::Layout::Inline, true); });
    registry.add("brick2012_split_mip",
                 "Split 2012 layout + 2D min/max height mipmap ((N^2 - 4)/3 16-bit words/brick) to skip squares of "
                 "columns the ray passes above or below.",
                 [] { return std::make_unique<brick2012::Brick2012Encoding>(brick2012::Layout::Split, true); });
}

} // namespace thesis::plugins
