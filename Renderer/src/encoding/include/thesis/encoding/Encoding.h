#pragma once

// Side: CPU

// ============================================================================
// READING ORDER: 6 / 38  (Prev: Voxelizer.cpp -> Next: Brick2012.h)
// ============================================================================
// PURPOSE:
// Defines the central contract (`IEncoding`) that turns a `VoxelModel` into
// GPU-ready buffers (`core::Scene`) and decodes them back losslessly:
//   `sameVoxels(decode(encode(model).scene), model) == true`!
//
// NEW THESIS CAPABILITIES IN `IEncoding`:
//   1. Sub-Brick Leaf Boxes (`EncodeOptions::leafSize` & `splitsLeaves()`):
//      Instead of 1 AABB per brick (e.g., 32^3 voxels), an encoding that supports
//      `splitsLeaves()` (all 4 `brick2012_*` encodings) can dice each brick into
//      smaller `leafSize^3` sub-cubes (16^3, 8^3, 4^3, 2^3). Every non-empty sub-cube
//      gets its OWN tight AABB in `scene.primitiveBounds`, while sharing the SAME
//      underlying brick cell/indirection/mipmap buffers! This lets the hardware/software
//      BVH skip large empty regions inside big bricks without changing brick compression!
//   2. Empty-Space Skipping Pairs (`skipsEmptySpace()` & `skippingTwin()`):
//      Lets `--compare-skipping` and the GUI pair mipmap-off vs. mipmap-on encodings
//      without hardcoding encoding names (`ARCHITECTURE.md` §1.5).
//   3. Self-Describing Switches (`settings()` & `EncodingChoices`):
//      Each encoding returns `(setting, value)` pairs (`Bit layout`, `Mipmap`), so
//      the window builds UI toggles automatically for any new encoding plugin.
// ============================================================================

#include "thesis/core/Registry.h"
#include "thesis/core/Scene.h"
#include "thesis/voxel/VoxelModel.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace thesis::encoding {

// Where one brick sits: its coordinate in the brick grid (core::Scene::primitiveGrid), and the
// axis along which the encoding stores its columns (0 = x, 1 = y, 2 = z).
struct BrickPlace {
    glm::uvec3 coordinate{0};
    int columnAxis = 1;
};

// One design choice of an encoding, for people: the name of the setting, its value here, and
// an explanation of that value for hover tooltips in the window.
struct EncodingSetting {
    std::string name;
    std::string value;
    std::string description;
    bool operator==(const EncodingSetting& other) const { return name == other.name && value == other.value; }
};

// How an encoding turns the bricks of a model into primitives, the boxes a tracer searches.
struct EncodeOptions {
    // Voxels along one side of a leaf: the cube of a brick that one primitive covers. Each brick
    // is cut into cubes of this size, and each cube with a filled voxel becomes one primitive, with
    // the box around its filled voxels. The bricks themselves are stored as without leaves.
    // A power of two from 2 to the brick size; 0 means the brick size: one primitive per brick.
    std::uint32_t leafSize = 0;
};

// The leaf sizes (EncodeOptions::leafSize) to choose from for bricks of `brickSize`: 0 (one
// primitive per brick) first, then, if the encoding splitsLeaves(), every power of two below the
// brick size, largest first, down to 2. encode() accepts each of them.
[[nodiscard]] std::vector<std::uint32_t> leafSizeChoices(std::uint32_t brickSize, bool splitsLeaves);
// The leaf size that stays when the brick size or the encoding changes: `leafSize` if it is one
// of leafSizeChoices(brickSize, splitsLeaves), else 0 (one primitive per brick). A leaf size equal
// to the brick size is 0 too: both make one primitive per brick.
[[nodiscard]] std::uint32_t keptLeafSize(std::uint32_t leafSize, std::uint32_t brickSize, bool splitsLeaves);

// What an encoding makes of a voxel model.
struct EncodedModel {
    // One primitive per leaf (EncodeOptions), so one per brick unless bricks are cut into leaves.
    // `primitiveBounds` are the boxes around the filled voxels of each leaf, `primitiveData` are
    // the buffers of the encoding, and `primitiveKind` is the name of the encoding. Ready for
    // tracing::GpuScene::upload.
    core::Scene scene;
    // Numbers that describe the encoded data, e.g. how many cells are of each kind. An object of
    // numbers and objects of numbers: the window shows each as a table (StatisticsTable.h). An
    // object with a "total" entry, or named "<what>_by_<how>", splits one whole into parts.
    nlohmann::json statistics;
    // The brick of each primitive, in primitive order. For the window, which shows one brick of a ray.
    std::vector<BrickPlace> bricks;
};

// THE ENCODING SOCKET. An encoding turns a voxel model into the buffers that the GPU reads, and
// back. The 2012 brick format is the first family of encodings; a baseline format is added the
// same way. New encodings are plugins: see src/encodings/ and cmake/ThesisPlugins.cmake.
//
// The name of an encoding is also its primitive kind: shaders/primitives/<name>/primitive.slang
// is the shader code that reads its buffers.
//
// The rule every encoding must keep: sameVoxels(decode(encode(model).scene), model).
class IEncoding {
public:
    virtual ~IEncoding() = default;

    [[nodiscard]] virtual std::string_view name() const = 0;
    // Throws std::runtime_error if the model cannot be stored in this encoding. Throws
    // std::invalid_argument for a leaf size that is no power of two from 2 to the brick size, or
    // that is below the brick size for an encoding that does not cut bricks (splitsLeaves()).
    [[nodiscard]] EncodedModel encode(const voxel::VoxelModel& model, const EncodeOptions& options = {}) const;
    // Rebuilds the voxels from the buffers alone. Name and source of the model are not restored.
    [[nodiscard]] virtual voxel::VoxelModel decode(const core::Scene& scene) const = 0;
    // Extra numbers for reports that are too slow to compute on every encode(), e.g. what a
    // different design choice would have cost. Null if the encoding has none. Same shape as
    // EncodedModel::statistics.
    [[nodiscard]] virtual nlohmann::json analyze(const voxel::VoxelModel& /*model*/) const { return nullptr; }

    // True if the brick test skips empty space inside a brick (the min/max mipmap of the 2012
    // format).
    [[nodiscard]] virtual bool skipsEmptySpace() const { return false; }
    // The encoding that stores the same bricks with skipping switched the other way, or empty if
    // there is none. The window and the benchmark compare the two ("skipping off / on").
    [[nodiscard]] virtual std::string skippingTwin() const { return {}; }
    // The design choices that make this encoding, as (setting, value) pairs for people, e.g.
    // ("Bit layout", "inline") and ("Mipmap", "on"). No two encodings have the same list. The window
    // builds one switch per setting from these lists (EncodingChoices), so it never names an encoding.
    [[nodiscard]] virtual std::vector<EncodingSetting> settings() const { return {}; }
    // True if the encoding can cut a brick into leaves, several primitives that share the data of
    // the brick (EncodeOptions::leafSize).
    [[nodiscard]] virtual bool splitsLeaves() const { return false; }

protected:
    // encode() after its checks. `leafSize` is the brick size, or a smaller one if splitsLeaves().
    [[nodiscard]] virtual EncodedModel encodeModel(const voxel::VoxelModel& model, std::uint32_t leafSize) const = 0;
};

using EncodingRegistry = core::Registry<IEncoding>;

// The settings of every encoding of a registry, and the switches they make. A switch is one
// setting with every value that some encoding has. Picking a value picks the encoding that has
// that value and keeps as many of the other settings as it can.
class EncodingChoices {
public:
    struct Switch {
        std::string setting;
        std::vector<std::string> values; // in the order the encodings were registered
    };

    // One list of settings per encoding, in registry order.
    explicit EncodingChoices(std::vector<std::vector<EncodingSetting>> settingsOfEach);
    [[nodiscard]] static EncodingChoices of(const EncodingRegistry& registry);

    [[nodiscard]] const std::vector<Switch>& switches() const { return switches_; }
    [[nodiscard]] const std::vector<EncodingSetting>& settingsOf(std::size_t encoding) const
    {
        return settings_.at(encoding);
    }
    // The value of `setting` in `encoding`, or empty if that encoding has no such setting.
    [[nodiscard]] std::string valueOf(std::size_t encoding, std::string_view setting) const;
    // The hover explanation of `value` for `setting`, or empty if none was provided.
    [[nodiscard]] std::string valueDescription(std::string_view setting, std::string_view value) const;
    // The encoding to show when the user sets `setting` to `value`, starting from `current`.
    // Throws std::invalid_argument if no encoding has that value.
    [[nodiscard]] std::size_t pick(std::size_t current, std::string_view setting, std::string_view value) const;
    // "Bit layout inline, Mipmap off": the settings of `encoding` for people.
    [[nodiscard]] std::string describe(std::size_t encoding) const;

private:
    std::vector<std::vector<EncodingSetting>> settings_;
    std::vector<Switch> switches_;
};

// The size of every buffer of an encoded scene, in the order the GPU gets them.
struct MemoryReport {
    struct Buffer {
        std::string name;
        std::uint64_t bytes = 0;
        std::string description;
    };
    std::vector<Buffer> buffers; // the bounds first, then the buffers of the encoding
    std::uint64_t totalBytes = 0;

    [[nodiscard]] double bitsPerVoxel(std::uint64_t voxels) const;
    [[nodiscard]] nlohmann::json toJson(std::uint64_t voxels) const;
};

[[nodiscard]] MemoryReport memoryReport(const core::Scene& scene);

} // namespace thesis::encoding
