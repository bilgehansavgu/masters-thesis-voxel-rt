// Tests for the encoding socket. The rule for every encoding: decoding the encoded data gives
// back the input voxels exactly. New encodings are covered automatically. No GPU needed.

#include "VoxelTestHelpers.h"

#include "thesis/bitmask/BitmaskBuffers.h"
#include "thesis/brick2012/BrickBuffers.h"
#include "thesis/brick2012/ColumnBrick.h"
#include "thesis/encoding/StatisticsTable.h"
#include "thesis/encodings/BuiltInEncodings.h"
#include "thesis/mesh/TriangleMesh.h"
#include "thesis/shared/Bindings.h"
#include "thesis/shared/Brick2012.h"
#include "thesis/voxel/Voxelizer.h"

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace thesis;

namespace {

encoding::EncodingRegistry makeRegistry()
{
    encoding::EncodingRegistry registry;
    plugins::registerBuiltInEncodings(registry);
    return registry;
}

// Deterministic pseudo-random bits (SplitMix64), the same on every platform.
std::uint64_t hash(std::uint64_t value)
{
    value += 0x9E3779B97F4A7C15ull;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
    return value ^ (value >> 31);
}

std::uint64_t hashOf(const glm::uvec3& p)
{
    return hash(p.x + 4096ull * (p.y + 4096ull * p.z));
}

// Models that together cover the cases an encoding must handle.
struct NamedModel {
    std::string name;
    voxel::VoxelModel model;
};

std::vector<NamedModel> testModels()
{
    std::vector<NamedModel> models;
    const mesh::TriangleMesh sphere = mesh::makeSphere({0.0f, 0.0f, 0.0f}, 1.0f, 48);
    for (const std::uint32_t brickSize : {8u, 16u, 32u}) {
        models.push_back({"sphere, bricks of " + std::to_string(brickSize),
                          voxel::voxelize(sphere, {64, brickSize, voxel::VoxelizationRule::Sampled})});
    }
    models.push_back(
        {"sphere, conservative", voxel::voxelize(sphere, {64, 16, voxel::VoxelizationRule::Conservative})});

    // Noise: about a third of all voxels filled, so most columns have several short runs.
    models.push_back({"noise", tests::makeModel(16, {2, 1, 2}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
                          const std::uint64_t h = hashOf(p);
                          return h % 3 == 0 ? std::optional<std::uint16_t>(static_cast<std::uint16_t>(h >> 20))
                                            : std::nullopt;
                      })});

    // One brick with the special columns: empty, one voxel at each end, a full column, a
    // column of single voxels with gaps, and two runs that touch the ends.
    models.push_back(
        {"special columns", tests::makeModel(8, {1, 1, 1}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
             const std::uint16_t normal = static_cast<std::uint16_t>(0x7F7F + p.x + 8 * p.y + 64 * p.z);
             const bool filled = (p.x == 1 && p.y == 0 && p.z == 0) || (p.x == 2 && p.y == 0 && p.z == 7) ||
                                 (p.x == 3 && p.y == 0) || (p.x == 4 && p.y == 0 && p.z % 2 == 0) ||
                                 (p.x == 5 && p.y == 0 && (p.z <= 1 || p.z >= 6)) || (p.x == 7 && p.y == 7);
             return filled ? std::optional<std::uint16_t>(normal) : std::nullopt;
         })});

    // A single voxel in the last brick of a larger grid: brick coordinates and offsets.
    models.push_back(
        {"one voxel", tests::makeModel(8, {3, 2, 4}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
             return p == glm::uvec3(23, 15, 31) ? std::optional<std::uint16_t>(std::uint16_t{0x1234}) : std::nullopt;
         })});
    return models;
}

} // namespace

TEST_CASE("every encoding returns the input voxels", "[encoding]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    REQUIRE(registry.names().size() >= 2);
    const std::vector<NamedModel> models = testModels();

    for (const std::string& name : registry.names()) {
        const auto encoder = registry.create(name);
        CHECK(encoder->name() == name);
        for (const NamedModel& input : models) {
            INFO(name << " on " << input.name);
            input.model.validate();
            const encoding::EncodedModel encoded = encoder->encode(input.model);

            // The scene is ready for the GPU: one primitive per brick, named after the encoding.
            CHECK(encoded.scene.primitiveKind == name);
            CHECK(encoded.scene.primitiveBounds.size() == input.model.bricks.size());
            CHECK_FALSE(encoded.scene.bounds.empty());

            const voxel::VoxelModel decoded = encoder->decode(encoded.scene);
            decoded.validate();
            CHECK(decoded.grid == input.model.grid);
            CHECK(tests::listVoxels(decoded) == tests::listVoxels(input.model));
            CHECK(voxel::sameVoxels(decoded, input.model));

            // The same input gives the same bytes: results can be reproduced.
            const encoding::EncodedModel again = encoder->encode(input.model);
            REQUIRE(again.scene.primitiveData.size() == encoded.scene.primitiveData.size());
            for (std::size_t i = 0; i < encoded.scene.primitiveData.size(); ++i) {
                CHECK(again.scene.primitiveData[i].bytes == encoded.scene.primitiveData[i].bytes);
            }

            const encoding::MemoryReport memory = encoding::memoryReport(encoded.scene);
            CHECK(memory.buffers.size() == encoded.scene.primitiveData.size() + 1);
            CHECK(encoded.statistics.at("memory").at("total_bytes").get<std::uint64_t>() == memory.totalBytes);
            CHECK(encoded.statistics.at("voxels").get<std::uint64_t>() == input.model.voxelCount());
        }
    }
}

TEST_CASE("statistics become tables for people", "[encoding][statistics]")
{
    const nlohmann::json statistics = {{"encoding", "name"},
                                       {"voxels", 10},
                                       {"memory", {{"buffers", nlohmann::json::array()}, {"total_bytes", 64}}},
                                       {"cells", {{"total", 8}, {"empty", 5}, {"height", 3}}},
                                       {"runs_by_length", {{"1", 4}, {"4_to_7", 2}, {"8_or_more", 1}}},
                                       {"axis_choice", {{"paper_rule", 7}, {"best_axis", 6}}},
                                       {"flag", true},
                                       {"empty_object", nlohmann::json::object()}};
    const std::vector<encoding::StatisticsTable> tables = encoding::statisticsTables(statistics);

    // The plain numbers of the top level first, then the table with a total, then the others in
    // JSON order. Strings, booleans and objects that hold more than numbers are left out.
    REQUIRE(tables.size() == 4);
    CHECK(tables[0].title.empty());
    REQUIRE(tables[0].rows.size() == 1);
    CHECK(tables[0].rows[0].label == "Voxels");
    CHECK(tables[0].rows[0].value == 10.0);

    CHECK(tables[1].title == "Cells");
    CHECK(tables[1].partsOfWhole);
    REQUIRE(tables[1].rows.size() == 3);
    CHECK(tables[1].rows.back().total); // the total goes under its parts
    CHECK(tables[1].whole() == 8.0);

    CHECK(tables[2].title == "Axis choice");
    CHECK_FALSE(tables[2].partsOfWhole);

    CHECK(tables[3].title == "Runs by length");
    CHECK(tables[3].partsOfWhole);
    CHECK(tables[3].whole() == 7.0); // no total entry: the sum of the rows
    REQUIRE(tables[3].rows.size() == 3);
    CHECK(tables[3].rows[1].label == "4-7");
    CHECK(tables[3].rows[2].label == "8+");

    CHECK(encoding::statisticsTables(nullptr).empty());
    CHECK_THROWS_AS(encoding::statisticsTables(nlohmann::json::array()), std::invalid_argument);
}

TEST_CASE("the statistics of every encoding become tables whose parts add up", "[encoding][statistics]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    for (const std::string& name : registry.names()) {
        const auto encoder = registry.create(name);
        for (const NamedModel& input : testModels()) {
            INFO(name << " on " << input.name);
            for (const nlohmann::json& numbers :
                 {encoder->encode(input.model).statistics, encoder->analyze(input.model)}) {
                for (const encoding::StatisticsTable& table : encoding::statisticsTables(numbers)) {
                    CHECK_FALSE(table.rows.empty());
                    if (!table.partsOfWhole)
                        continue;
                    // A table that splits one whole: its parts sum to the total it names.
                    double parts = 0.0;
                    for (const encoding::StatisticsTable::Row& row : table.rows)
                        parts += row.total ? 0.0 : row.value;
                    CHECK(parts == table.whole());
                }
            }
        }
    }
}

TEST_CASE("every encoding has settings of its own", "[encoding]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    const std::vector<std::string> names = registry.names();
    for (std::size_t i = 0; i < names.size(); ++i) {
        INFO(names[i]);
        const auto encoder = registry.create(names[i]);
        const std::vector<encoding::EncodingSetting> settings = encoder->settings();
        // Without settings the window cannot offer the encoding.
        CHECK_FALSE(settings.empty());
        for (std::size_t j = 0; j < i; ++j) {
            INFO("and " << names[j]);
            CHECK(settings != registry.create(names[j])->settings());
        }
        // The twin stores the same bricks with skipping the other way: exactly one setting differs.
        if (!encoder->skippingTwin().empty()) {
            const std::vector<encoding::EncodingSetting> twin = registry.create(encoder->skippingTwin())->settings();
            REQUIRE(twin.size() == settings.size());
            std::size_t differences = 0;
            for (std::size_t k = 0; k < settings.size(); ++k) {
                CHECK(twin[k].name == settings[k].name);
                differences += twin[k].value != settings[k].value ? 1u : 0u;
            }
            CHECK(differences == 1);
        }
    }
}

TEST_CASE("the encoding switches reach every encoding and keep the other settings", "[encoding]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    const encoding::EncodingChoices choices = encoding::EncodingChoices::of(registry);
    const std::size_t count = registry.names().size();
    for (std::size_t from = 0; from < count; ++from) {
        for (std::size_t to = 0; to < count; ++to) {
            INFO(registry.names()[from] << " -> " << registry.names()[to]);
            // Setting each switch to the value of the target, one after the other, ends at the target.
            std::size_t current = from;
            for (const encoding::EncodingSetting& wanted : choices.settingsOf(to)) {
                const std::size_t next = choices.pick(current, wanted.name, wanted.value);
                CHECK(choices.valueOf(next, wanted.name) == wanted.value);
                current = next;
            }
            CHECK(current == to);
        }
    }
    const auto isAscii = [](const std::string& text) {
        return std::all_of(text.begin(), text.end(), [](unsigned char c) { return c < 0x80; });
    };
    // Every value of every switch belongs to some encoding and carries a UI description.
    for (const encoding::EncodingChoices::Switch& option : choices.switches()) {
        for (const std::string& value : option.values) {
            CHECK_NOTHROW(choices.pick(0, option.setting, value));
            const std::string& tip = choices.valueDescription(option.setting, value);
            CHECK_FALSE(tip.empty());
            CHECK(isAscii(tip));
        }
    }
    CHECK(choices.valueDescription("no such setting", "x").empty());
    CHECK_THROWS_AS(choices.pick(0, "no such setting", "x"), std::invalid_argument);

    // Two encodings with the same settings are a programming error: the switches could not reach both.
    CHECK_THROWS_AS(encoding::EncodingChoices({{{"A", "1"}}, {{"A", "1"}}}), std::logic_error);
    // Keeping the other settings: from (A 1, B 1), setting A to 2 picks (A 2, B 1), not (A 2, B 2).
    const encoding::EncodingChoices grid(
        {{{"A", "1", "first"}, {"B", "1"}}, {{"A", "2", "second"}, {"B", "2"}}, {{"A", "2", "second"}, {"B", "1"}}});
    CHECK(grid.pick(0, "A", "2") == 2);
    CHECK(grid.describe(2) == "A 2, B 1");
    CHECK(grid.valueDescription("A", "1") == "first");
    CHECK(grid.valueDescription("A", "2") == "second");
}

TEST_CASE("brick bounds enclose exactly the filled voxels", "[encoding]")
{
    const voxel::VoxelModel model =
        tests::makeModel(8, {2, 1, 1}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
            // Brick 0: voxels (1,2,3) and (4,2,6). Brick 1: voxel (8+7, 0, 0).
            const bool filled = p == glm::uvec3(1, 2, 3) || p == glm::uvec3(4, 2, 6) || p == glm::uvec3(15, 0, 0);
            return filled ? std::optional<std::uint16_t>(std::uint16_t{0}) : std::nullopt;
        });
    const encoding::EncodingRegistry registry = makeRegistry();
    for (const std::string& name : registry.names()) {
        INFO(name);
        const core::Scene scene = registry.create(name)->encode(model).scene;
        REQUIRE(scene.primitiveBounds.size() == 2);
        // makeModel: origin (-1, 2, 0.5), voxel size 0.25.
        CHECK(scene.primitiveBounds[0].lo == glm::vec3(-1.0f + 0.25f * 1, 2.0f + 0.25f * 2, 0.5f + 0.25f * 3));
        CHECK(scene.primitiveBounds[0].hi == glm::vec3(-1.0f + 0.25f * 5, 2.0f + 0.25f * 3, 0.5f + 0.25f * 7));
        CHECK(scene.primitiveBounds[1].lo == glm::vec3(-1.0f + 0.25f * 15, 2.0f, 0.5f));
        CHECK(scene.primitiveBounds[1].hi == glm::vec3(-1.0f + 0.25f * 16, 2.0f + 0.25f, 0.5f + 0.25f));
    }
}

// A leaf of the brick size is the brick: the scene is the one of encode() without options, to
// the byte. So results with and without --leaf-size of the brick size are the same measurement.
TEST_CASE("a leaf of the brick size gives the scene of one primitive per brick", "[encoding][leaves]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    for (const std::string& name : registry.names()) {
        const auto encoder = registry.create(name);
        for (const NamedModel& input : testModels()) {
            INFO(name << " on " << input.name);
            const core::Scene plain = encoder->encode(input.model).scene;
            const core::Scene leaves = encoder->encode(input.model, {input.model.grid.brickSize}).scene;
            REQUIRE(leaves.primitiveBounds.size() == plain.primitiveBounds.size());
            for (std::size_t i = 0; i < plain.primitiveBounds.size(); ++i) {
                CHECK(leaves.primitiveBounds[i].lo == plain.primitiveBounds[i].lo);
                CHECK(leaves.primitiveBounds[i].hi == plain.primitiveBounds[i].hi);
            }
            REQUIRE(leaves.primitiveData.size() == plain.primitiveData.size());
            for (std::size_t i = 0; i < plain.primitiveData.size(); ++i)
                CHECK(leaves.primitiveData[i].bytes == plain.primitiveData[i].bytes);
        }
    }
}

// Cut into leaves, a brick becomes one primitive for each cube of leafSize^3 voxels with a filled
// voxel. Each box lies inside one such cube and is the box around exactly its filled voxels, and
// every filled voxel is in the box of its cube. The voxels stay the same.
TEST_CASE("leaves are the boxes around the filled voxels of each cube of a brick", "[encoding][leaves]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    std::size_t splitting = 0;
    for (const std::string& name : registry.names()) {
        const auto encoder = registry.create(name);
        if (!encoder->splitsLeaves())
            continue;
        ++splitting;
        for (const NamedModel& input : testModels()) {
            const voxel::VoxelGrid& grid = input.model.grid;
            for (std::uint32_t leafSize = 2; leafSize < grid.brickSize; leafSize *= 2) {
                INFO(name << " on " << input.name << ", leaves of " << leafSize);
                const encoding::EncodedModel encoded = encoder->encode(input.model, {leafSize});
                const core::Scene& scene = encoded.scene;
                REQUIRE(encoded.bricks.size() == scene.primitiveBounds.size());

                // Each box in voxels of the whole grid. It must lie in one cube of its brick.
                const auto keyOf = [](glm::uvec3 c) { return c.x + 65536ull * (c.y + 65536ull * c.z); };
                std::map<std::uint64_t, std::size_t> boxOfCube;
                std::vector<glm::uvec3> lo(scene.primitiveBounds.size()), hi(scene.primitiveBounds.size());
                for (std::size_t i = 0; i < scene.primitiveBounds.size(); ++i) {
                    const glm::vec3 from = (scene.primitiveBounds[i].lo - grid.origin) / grid.voxelSize;
                    const glm::vec3 to = (scene.primitiveBounds[i].hi - grid.origin) / grid.voxelSize;
                    lo[i] = glm::uvec3(glm::round(from));
                    hi[i] = glm::uvec3(glm::round(to)) - 1u; // the last voxel inside
                    const glm::uvec3 cube = lo[i] / leafSize;
                    CHECK(hi[i] / leafSize == cube);
                    CHECK(cube / (grid.brickSize / leafSize) == encoded.bricks[i].coordinate);
                    CHECK(boxOfCube.emplace(keyOf(cube), i).second); // one box per cube
                }

                // Every filled voxel lies in the box of its cube, and the voxels reach every side of it.
                std::vector<glm::uvec3> seenLo(lo.size(), glm::uvec3(~0u)), seenHi(lo.size(), glm::uvec3(0u));
                std::size_t outside = 0;
                for (const tests::GridVoxel& voxel : tests::listVoxels(input.model)) {
                    const auto box = boxOfCube.find(keyOf(voxel.position / leafSize));
                    if (box == boxOfCube.end() || glm::any(glm::lessThan(voxel.position, lo[box->second])) ||
                        glm::any(glm::greaterThan(voxel.position, hi[box->second]))) {
                        ++outside;
                        continue;
                    }
                    seenLo[box->second] = glm::min(seenLo[box->second], voxel.position);
                    seenHi[box->second] = glm::max(seenHi[box->second], voxel.position);
                }
                CHECK(outside == 0);
                std::size_t loose = 0;
                for (std::size_t i = 0; i < lo.size(); ++i)
                    loose += seenLo[i] == lo[i] && seenHi[i] == hi[i] ? 0 : 1;
                CHECK(loose == 0);
                CHECK(encoded.statistics.at("leaves").get<std::size_t>() == scene.primitiveBounds.size());

                const voxel::VoxelModel decoded = encoder->decode(scene);
                CHECK(voxel::sameVoxels(decoded, input.model));
            }
        }
    }
    CHECK(splitting > 0);
}

// A leaf size the encoding cannot make is an error, never a quiet fallback to whole bricks.
TEST_CASE("an encoding refuses a leaf size it cannot make", "[encoding][leaves]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    const voxel::VoxelModel model = testModels().front().model;
    const std::uint32_t n = model.grid.brickSize;
    for (const std::string& name : registry.names()) {
        INFO(name);
        const auto encoder = registry.create(name);
        for (const std::uint32_t wrong : {1u, 3u, 2 * n})
            CHECK_THROWS_AS(encoder->encode(model, {wrong}), std::invalid_argument);
        if (encoder->splitsLeaves())
            CHECK_NOTHROW(encoder->encode(model, {n / 2}));
        else
            CHECK_THROWS_AS(encoder->encode(model, {n / 2}), std::invalid_argument);
    }
}

// The window offers the leaf sizes of leafSizeChoices(). Each must encode, and every other power
// of two up to the brick size must either be refused or mean one primitive per brick.
TEST_CASE("the leaf sizes offered are exactly those an encoding makes", "[encoding][leaves]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    for (const std::string& name : registry.names()) {
        const auto encoder = registry.create(name);
        for (const NamedModel& input : testModels()) {
            const std::uint32_t n = input.model.grid.brickSize;
            INFO(name << " on " << input.name << ", bricks of " << n);
            const std::vector<std::uint32_t> choices = encoding::leafSizeChoices(n, encoder->splitsLeaves());
            REQUIRE(!choices.empty());
            CHECK(choices.front() == 0);
            CHECK(std::is_sorted(choices.begin() + 1, choices.end(), std::greater<>()));
            for (const std::uint32_t leafSize : choices)
                CHECK_NOTHROW(encoder->encode(input.model, {leafSize}));
            for (std::uint32_t leafSize = 2; leafSize < n; leafSize *= 2) {
                const bool offered = std::find(choices.begin(), choices.end(), leafSize) != choices.end();
                CHECK(offered == encoder->splitsLeaves());
            }
        }
    }
    CHECK(encoding::leafSizeChoices(32, true) == std::vector<std::uint32_t>{0, 16, 8, 4, 2});
    CHECK(encoding::leafSizeChoices(8, true) == std::vector<std::uint32_t>{0, 4, 2});
    CHECK(encoding::leafSizeChoices(32, false) == std::vector<std::uint32_t>{0});
}

// When the brick size or the encoding changes, the leaf size stays only if it is still offered;
// otherwise the scene goes back to one primitive per brick (leaf size 0).
TEST_CASE("a leaf size the new bricks cannot have falls back to whole bricks", "[encoding][leaves]")
{
    CHECK(encoding::keptLeafSize(8, 32, true) == 8);
    CHECK(encoding::keptLeafSize(8, 16, true) == 8);
    CHECK(encoding::keptLeafSize(8, 8, true) == 0);   // a leaf as large as the brick is the brick
    CHECK(encoding::keptLeafSize(16, 8, true) == 0);  // larger than the brick
    CHECK(encoding::keptLeafSize(8, 32, false) == 0); // the encoding keeps one primitive per brick
    CHECK(encoding::keptLeafSize(0, 32, false) == 0);
    CHECK(encoding::keptLeafSize(0, 8, true) == 0);
    CHECK(encoding::keptLeafSize(3, 32, true) == 0); // no power of two
}

// A full 3D checkerboard has the most runs a brick can have: 16 single voxels in each of the
// 1024 columns. The 16-bit pointer cell of the split layout cannot address that much run data,
// so the encoder must say so instead of writing wrong offsets. The inline layout must cope.
TEST_CASE("split layout refuses a brick with too many runs", "[encoding]")
{
    const voxel::VoxelModel checkerboard =
        tests::makeModel(32, {1, 1, 1}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
            return (p.x + p.y + p.z) % 2 == 0 ? std::optional<std::uint16_t>(std::uint16_t{0x8080}) : std::nullopt;
        });
    const encoding::EncodingRegistry registry = makeRegistry();
    CHECK_THROWS(registry.create("brick2012_split")->encode(checkerboard));

    const auto inlineEncoder = registry.create("brick2012_inline");
    CHECK(voxel::sameVoxels(inlineEncoder->decode(inlineEncoder->encode(checkerboard).scene), checkerboard));
}

// The mipmap is checked against the columns directly: for every square of every level, the
// lowest and the highest filled voxel of all columns of the square, found by a loop over them.
TEST_CASE("the min/max mipmap holds the lowest and the highest voxel of each square", "[encoding][mipmap]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    const std::vector<NamedModel> models = testModels();
    const auto bytesAt = [](const core::Scene& scene, std::uint32_t binding) -> const std::vector<std::byte>* {
        for (const core::PrimitiveData& data : scene.primitiveData) {
            if (data.binding == binding) {
                return &data.bytes;
            }
        }
        return nullptr;
    };

    std::size_t encodingsWithMipmap = 0;
    std::size_t expectedWithMipmap = 0;
    for (const std::string& name : registry.names()) {
        const auto encoder = registry.create(name);
        expectedWithMipmap += encoder->skipsEmptySpace() ? models.size() : 0;
        for (const NamedModel& input : models) {
            INFO(name << " on " << input.name);
            const core::Scene scene = encoder->encode(input.model).scene;
            const std::vector<std::byte>* mipmap = bytesAt(scene, THESIS_BINDING_BRICK_MIPMAP);
            const bool hasMipmap = encoder->skipsEmptySpace();
            if (!hasMipmap) {
                // Only the 2012 header has a mipmap field, and not every encoding is of the 2012
                // format. A 2012 encoding without mipmap that writes levels fails its decode().
                CHECK(mipmap == nullptr);
                continue;
            }
            brick2012::BrickModelHeader header;
            std::memcpy(&header, bytesAt(scene, THESIS_BINDING_BRICK_HEADER)->data(), sizeof(header));
            const std::uint32_t n = header.brickSize;
            REQUIRE(mipmap != nullptr);
            REQUIRE((1u << (header.mipmapLevels + 1)) == n); // the last level has 2 x 2 cells
            const std::size_t cellsOfBrick = THESIS_MIP_CELLS_OF_BRICK(n);
            REQUIRE(mipmap->size() >= input.model.bricks.size() * cellsOfBrick * sizeof(std::uint16_t));
            const std::vector<std::byte>& table = *bytesAt(scene, THESIS_BINDING_BRICK_TABLE);

            std::size_t wrong = 0;
            std::size_t cellsWithVoxels = 0;
            for (std::size_t b = 0; b < input.model.bricks.size(); ++b) {
                brick2012::BrickRecord record;
                std::memcpy(&record, table.data() + b * sizeof(record), sizeof(record));
                const brick2012::ColumnBrick columns =
                    brick2012::toColumns(input.model.bricks[b], n, record.position >> THESIS_BRICK_AXIS_SHIFT);
                for (std::uint32_t level = 1; level <= header.mipmapLevels; ++level) {
                    const std::uint32_t side = n >> level;
                    for (std::uint32_t y = 0; y < side; ++y) {
                        for (std::uint32_t x = 0; x < side; ++x) {
                            std::uint32_t lowest = 63;
                            std::uint32_t highest = 0;
                            for (std::uint32_t v = y << level; v < (y + 1) << level; ++v) {
                                for (std::uint32_t u = x << level; u < (x + 1) << level; ++u) {
                                    for (const brick2012::Run& run : columns.runs(u + n * v)) {
                                        lowest = std::min<std::uint32_t>(lowest, run.start);
                                        highest = std::max<std::uint32_t>(highest, run.start + run.length - 1u);
                                    }
                                }
                            }
                            std::uint16_t stored;
                            const std::size_t index =
                                b * cellsOfBrick + THESIS_MIP_LEVEL_START(n, level) + x + side * y;
                            std::memcpy(&stored, mipmap->data() + index * sizeof(stored), sizeof(stored));
                            wrong += stored != (lowest | (highest << THESIS_MIP_HIGH_SHIFT)) ? 1 : 0;
                            cellsWithVoxels += lowest <= highest ? 1 : 0;
                        }
                    }
                }
            }
            CHECK(wrong == 0);
            CHECK(cellsWithVoxels > 0);
            ++encodingsWithMipmap;
        }
    }
    CHECK(expectedWithMipmap > 0);
    CHECK(encodingsWithMipmap == expectedWithMipmap);
}

TEST_CASE("columns along each axis give back the brick", "[encoding]")
{
    const voxel::VoxelModel model =
        tests::makeModel(16, {1, 1, 1}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
            const std::uint64_t h = hashOf(p);
            return h % 4 == 0 ? std::optional<std::uint16_t>(static_cast<std::uint16_t>(h >> 16)) : std::nullopt;
        });
    REQUIRE(model.bricks.size() == 1);
    const voxel::VoxelBrick& brick = model.bricks.front();

    for (std::uint32_t axis = 0; axis < 3; ++axis) {
        INFO("axis " << axis);
        const brick2012::ColumnBrick columns = brick2012::toColumns(brick, 16, axis);
        CHECK(brick2012::fromColumns(columns, brick.coordinate) == brick);

        brick2012::ColumnStatistics statistics;
        statistics.add(columns);
        CHECK(statistics.voxels == brick.normals.size());
        CHECK(statistics.emptyCells + statistics.heightCells + statistics.pointerCells == 16 * 16);
        CHECK(statistics.bricksByAxis[axis] == 1);
    }
}

TEST_CASE("primary axis follows the normals", "[encoding]")
{
    // A flat layer of voxels at z = 3 whose normals point along z: columns along z hold one voxel each.
    const voxel::VoxelModel layer =
        tests::makeModel(8, {1, 1, 1}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
            return p.z == 3 ? std::optional<std::uint16_t>(std::uint16_t{0x7F7F}) : std::nullopt; // packed (0, 0, 1)
        });
    REQUIRE(layer.bricks.size() == 1);
    CHECK(brick2012::choosePrimaryAxis(layer.bricks.front()) == 2);

    brick2012::ColumnStatistics statistics;
    statistics.add(brick2012::toColumns(layer.bricks.front(), 8, 2));
    CHECK(statistics.heightCells == 64);
    CHECK(statistics.pointerCells == 0);

    const brick2012::AxisChoiceStatistics choice = brick2012::axisChoiceStatistics(layer);
    CHECK(choice.pointerCellsPaperRule == 0);
    CHECK(choice.bricksWhereBestDiffers == 0);
}

// The round trip proves that an encoding loses nothing. It does not prove that it stores
// nothing extra. These tests do: every buffer must have exactly the size its layout says.
//
namespace {

// The sizes in bytes of the buffers of one encoded scene, by buffer name.
using BufferSizes = std::map<std::string, std::uint64_t>;

BufferSizes sizesOf(const core::Scene& scene)
{
    BufferSizes sizes;
    for (const encoding::MemoryReport::Buffer& buffer : encoding::memoryReport(scene).buffers) {
        sizes[buffer.name] = buffer.bytes;
    }
    return sizes;
}

// Bytes of a buffer of `words` 16-bit words: padded to whole 32-bit words, never empty.
std::uint64_t bytesOf16(std::uint64_t words)
{
    return std::max<std::uint64_t>((2 * words + 3) / 4 * 4, 4);
}

} // namespace

// One brick of 8 x 8 x 8 voxels, sizes counted by hand. Four voxels, normals along z, so the 2012
// encodings put their columns along z:
//   A = (2, 3, 4)                         column (2, 3): one voxel, a height cell
//   B = (5, 5, 1), (5, 5, 2), (5, 5, 5)   column (5, 5): runs [1, 2] and [5], a pointer cell
TEST_CASE("every buffer of a hand-counted brick has the size of its layout", "[encoding][memory]")
{
    const voxel::VoxelModel model =
        tests::makeModel(8, {1, 1, 1}, [](const glm::uvec3& p) -> std::optional<std::uint16_t> {
            const bool filled = p == glm::uvec3(2, 3, 4) || p == glm::uvec3(5, 5, 1) || p == glm::uvec3(5, 5, 2) ||
                                p == glm::uvec3(5, 5, 5);
            return filled ? std::optional<std::uint16_t>(std::uint16_t{0x7F7F}) : std::nullopt; // packed (0, 0, 1)
        });
    REQUIRE(model.voxelCount() == 4);

    const std::uint64_t bounds = sizeof(core::Aabb); // one box: 32 bytes
    // The 2012 format: header 48 bytes, one 16-byte brick record, 64 cells.
    //   inline  cells of 32 bits. Indirection: the two run words of column B, then its three
    //           normals: 5 words = 10 bytes, padded to 12. The normal of A is in its cell.
    //   split   cells of 16 bits. Indirection: 8 row words, then for column B the index of its
    //           first normal and two run words: 11 words = 22 bytes, padded to 24. Attributes:
    //           four normals, 8 bytes.
    //   mipmap  (64 - 4) / 3 = 20 cells of 16 bits: 40 bytes.
    // The bitmask: header 48 bytes, one 8-byte brick record, 512 bits = 64 bytes of masks, 8 row
    // counts of 16 bits, four normals of 16 bits.
    const std::map<std::string, BufferSizes> expected{
        {"brick2012_inline",
         {{"bounds", bounds}, {"header", 48}, {"brick table", 16}, {"cells", 256}, {"indirection", 12}}},
        {"brick2012_split",
         {{"bounds", bounds},
          {"header", 48},
          {"brick table", 16},
          {"cells", 128},
          {"indirection", 24},
          {"attributes", 8}}},
        {"brick2012_inline_mip",
         {{"bounds", bounds},
          {"header", 48},
          {"brick table", 16},
          {"cells", 256},
          {"indirection", 12},
          {"mipmap", 40}}},
        {"brick2012_split_mip",
         {{"bounds", bounds},
          {"header", 48},
          {"brick table", 16},
          {"cells", 128},
          {"indirection", 24},
          {"attributes", 8},
          {"mipmap", 40}}},
        {"bitmask",
         {{"bounds", bounds}, {"header", 48}, {"brick table", 8}, {"masks", 64}, {"row counts", 16}, {"normals", 8}}},
    };

    const encoding::EncodingRegistry registry = makeRegistry();
    const auto isAscii = [](const std::string& text) {
        return std::all_of(text.begin(), text.end(), [](unsigned char c) { return c < 0x80; });
    };
    for (const auto& entry : registry.entries()) {
        INFO(entry.name);
        CHECK_FALSE(entry.description.empty());
        CHECK(isAscii(entry.description));
    }
    for (const auto& [name, sizes] : expected) {
        INFO(name);
        REQUIRE(registry.contains(name));
        const encoding::EncodedModel encoded = registry.create(name)->encode(model);
        CHECK(sizesOf(encoded.scene) == sizes);
        std::uint64_t total = 0;
        for (const auto& [buffer, bytes] : sizes) {
            total += bytes;
        }
        const encoding::MemoryReport report = encoding::memoryReport(encoded.scene);
        CHECK(report.totalBytes == total);
        for (const encoding::MemoryReport::Buffer& buffer : report.buffers) {
            INFO("buffer " << buffer.name);
            CHECK_FALSE(buffer.description.empty());
            CHECK(isAscii(buffer.description));
        }
    }
}

// The same sizes as formulas of what a model holds, on models with many bricks. B bricks of N^3
// voxels, V filled voxels. The counts of cells and runs come from the statistics of the 2012
// encoder; the test of those counts is "columns along each axis give back the brick".
TEST_CASE("every buffer of a larger model has the size of its layout", "[encoding][memory]")
{
    const encoding::EncodingRegistry registry = makeRegistry();
    for (const NamedModel& input : testModels()) {
        const std::uint64_t b = input.model.bricks.size();
        const std::uint64_t n = input.model.grid.brickSize;
        const std::uint64_t v = input.model.voxelCount();

        const nlohmann::json columns = registry.create("brick2012_split")->encode(input.model).statistics;
        const auto count = [&](const char* group, const char* key) {
            return columns.at(group).at(key).get<std::uint64_t>();
        };
        const std::uint64_t pointerCells = count("cells", "pointer");
        const std::uint64_t pointerVoxels = columns.at("voxels_in_pointer_cells").get<std::uint64_t>();
        std::uint64_t runs = 0;
        for (const auto& [length, runsOfLength] : columns.at("pointer_runs_by_length").items()) {
            runs += runsOfLength.get<std::uint64_t>();
        }

        const std::uint64_t bounds = b * sizeof(core::Aabb);
        // inline: runs, then the normals of the pointer columns. split: one row word per row of
        // each brick, then per pointer column the index of its first normal and its runs.
        const BufferSizes inlineLayout{{"bounds", bounds},
                                       {"header", 48},
                                       {"brick table", 16 * b},
                                       {"cells", 4 * b * n * n},
                                       {"indirection", bytesOf16(runs + pointerVoxels)}};
        const BufferSizes splitLayout{{"bounds", bounds},
                                      {"header", 48},
                                      {"brick table", 16 * b},
                                      {"cells", 2 * b * n * n},
                                      {"indirection", bytesOf16(b * n + pointerCells + runs)},
                                      {"attributes", bytesOf16(v)}};
        const std::uint64_t mipmap = bytesOf16(b * THESIS_MIP_CELLS_OF_BRICK(n));
        BufferSizes inlineMip = inlineLayout;
        inlineMip["mipmap"] = mipmap;
        BufferSizes splitMip = splitLayout;
        splitMip["mipmap"] = mipmap;
        const std::map<std::string, BufferSizes> expected{
            {"brick2012_inline", inlineLayout},
            {"brick2012_split", splitLayout},
            {"brick2012_inline_mip", inlineMip},
            {"brick2012_split_mip", splitMip},
            {"bitmask",
             {{"bounds", bounds},
              {"header", 48},
              {"brick table", 8 * b},
              {"masks", b * n * n * n / 8},
              {"row counts", bytesOf16(b * n)},
              {"normals", bytesOf16(v)}}},
        };

        for (const auto& [name, sizes] : expected) {
            INFO(name << " on " << input.name);
            CHECK(sizesOf(registry.create(name)->encode(input.model).scene) == sizes);
        }
    }
}
