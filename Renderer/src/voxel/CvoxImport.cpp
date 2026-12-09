#include "thesis/voxel/CvoxImport.h"

#include "thesis/voxel/OctNormal.h"
#include "thesis/voxel/VoxelFile.h"

#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <miniz.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <execution>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>

namespace thesis::voxel {
namespace {

static_assert(std::endian::native == std::endian::little, "the .cvox reader copies little-endian numbers as they are");

using Clock = std::chrono::steady_clock;

double secondsSince(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}

constexpr std::uint32_t kChunkVoxels = 16; // voxels along one side of a chunk
constexpr std::uint32_t kBlockVoxels = 4;  // voxels along one side of a block, and blocks along one side of a chunk
constexpr std::uint32_t kChildren = 64;    // blocks in a chunk, voxels in a block

// Reads numbers from the front of the "data" entry and fails with the place where it was cut short.
class DataReader {
public:
    explicit DataReader(std::span<const std::uint8_t> data) : data_(data) {}

    template <typename T>
    T read(const char* what)
    {
        T value;
        take(&value, sizeof(T), what);
        return value;
    }

    std::vector<std::uint32_t> readArray(std::size_t count, const char* what)
    {
        std::vector<std::uint32_t> values(count);
        take(values.data(), count * sizeof(std::uint32_t), what);
        return values;
    }

    void skipString(const char* what)
    {
        while (true) {
            if (read<std::uint8_t>(what) == 0)
                return;
        }
    }

    void skip(std::size_t bytes, const char* what)
    {
        need(bytes, what);
        offset_ += bytes;
    }

private:
    void need(std::size_t bytes, const char* what) const
    {
        if (data_.size() - offset_ < bytes) {
            throw std::runtime_error(".cvox data ends at byte " + std::to_string(data_.size()) + " while reading " +
                                     what + " at byte " + std::to_string(offset_));
        }
    }

    void take(void* target, std::size_t bytes, const char* what)
    {
        need(bytes, what);
        std::memcpy(target, data_.data() + offset_, bytes);
        offset_ += bytes;
    }

    std::span<const std::uint8_t> data_;
    std::size_t offset_ = 0;
};

glm::uvec3 chunksPerAxis(const glm::uvec3& size)
{
    return (size + (kChunkVoxels - 1)) / kChunkVoxels;
}

std::uint32_t state(std::uint32_t entry)
{
    return entry >> kCvoxStateShift;
}

// The filled voxels of one block as 64 bits, bit x + 4 * (y + 4 * z), and where the block is.
struct FilledBlock {
    std::uint64_t key = 0; // x + bx * (y + by * z) of the block, with bx, by the blocks per axis
    std::uint64_t filled = 0;
};

// Every block of the scene with at least one filled voxel inside the scene size, sorted by key.
class BlockOccupancy {
public:
    explicit BlockOccupancy(const CvoxContent& content)
        : size_(content.size), blocksPerAxis_(chunksPerAxis(content.size) * kBlockVoxels)
    {
        const glm::uvec3 chunks = chunksPerAxis(content.size);
        const std::uint64_t chunkCount = static_cast<std::uint64_t>(chunks.x) * chunks.y * chunks.z;
        for (std::uint64_t c = 0; c < chunkCount; ++c) {
            const glm::uvec3 chunk(static_cast<std::uint32_t>(c % chunks.x),
                                   static_cast<std::uint32_t>(c / chunks.x % chunks.y),
                                   static_cast<std::uint32_t>(c / (static_cast<std::uint64_t>(chunks.x) * chunks.y)));
            const std::uint32_t chunkEntry = content.chunks[c];
            const std::uint32_t chunkState = state(chunkEntry);
            if (chunkState == kCvoxStateEmpty)
                continue;
            if (chunkState != kCvoxStateUniform && chunkState != kCvoxStateParent)
                fail("chunk", c, "has the unknown state 3");

            const std::uint64_t firstBlock = chunkEntry & kCvoxIndexMask;
            if (chunkState == kCvoxStateParent && firstBlock + kChildren > content.blocks.size())
                fail("chunk", c, "points past the end of the block array");

            for (std::uint32_t b = 0; b < kChildren; ++b) {
                const glm::uvec3 block = chunk * kBlockVoxels + glm::uvec3(b % 4, b / 4 % 4, b / 16);
                std::uint64_t filled = ~0ull;
                if (chunkState == kCvoxStateParent) {
                    filled = blockVoxels(content, firstBlock + b);
                }
                add(block, filled);
            }
        }
        std::sort(blocks_.begin(), blocks_.end(),
                  [](const FilledBlock& a, const FilledBlock& b) { return a.key < b.key; });
    }

    [[nodiscard]] const std::vector<FilledBlock>& blocks() const { return blocks_; }
    [[nodiscard]] const glm::uvec3& blocksPerAxis() const { return blocksPerAxis_; }

    [[nodiscard]] glm::uvec3 blockOf(std::uint64_t key) const
    {
        return {static_cast<std::uint32_t>(key % blocksPerAxis_.x),
                static_cast<std::uint32_t>(key / blocksPerAxis_.x % blocksPerAxis_.y),
                static_cast<std::uint32_t>(key / (static_cast<std::uint64_t>(blocksPerAxis_.x) * blocksPerAxis_.y))};
    }

    // The filled voxels of block (x, y, z); 0 for a block outside the scene or without voxels.
    [[nodiscard]] std::uint64_t filled(const glm::ivec3& block) const
    {
        for (int axis = 0; axis < 3; ++axis) {
            if (block[axis] < 0 || static_cast<std::uint32_t>(block[axis]) >= blocksPerAxis_[axis])
                return 0;
        }
        const std::uint64_t key = keyOf(glm::uvec3(block));
        const auto found = std::lower_bound(blocks_.begin(), blocks_.end(), key,
                                            [](const FilledBlock& entry, std::uint64_t k) { return entry.key < k; });
        return found != blocks_.end() && found->key == key ? found->filled : 0;
    }

private:
    [[noreturn]] static void fail(const char* what, std::uint64_t index, const char* problem)
    {
        throw std::runtime_error(std::string(".cvox ") + what + " " + std::to_string(index) + " " + problem);
    }

    [[nodiscard]] std::uint64_t keyOf(const glm::uvec3& block) const
    {
        return block.x + static_cast<std::uint64_t>(blocksPerAxis_.x) *
                             (block.y + static_cast<std::uint64_t>(blocksPerAxis_.y) * block.z);
    }

    static std::uint64_t blockVoxels(const CvoxContent& content, std::uint64_t blockIndex)
    {
        const std::uint32_t blockEntry = content.blocks[blockIndex];
        const std::uint32_t blockState = state(blockEntry);
        if (blockState == kCvoxStateEmpty)
            return 0;
        if (blockState == kCvoxStateUniform)
            return ~0ull;
        if (blockState != kCvoxStateParent)
            fail("block", blockIndex, "has the unknown state 3");

        const std::uint64_t firstPair = blockEntry & kCvoxIndexMask;
        if (firstPair + kChildren / 2 > content.voxels.size())
            fail("block", blockIndex, "points past the end of the voxel array");
        std::uint64_t filled = 0;
        for (std::uint32_t v = 0; v < kChildren; ++v) {
            const std::uint32_t voxel = (content.voxels[firstPair + v / 2] >> (16 * (v & 1))) & 0xFFFFu;
            if ((voxel & kCvoxVoxelFilled) != 0)
                filled |= 1ull << v;
        }
        return filled;
    }

    // Keeps only the voxels inside the scene size: a chunk at the far edge reaches past it.
    void add(const glm::uvec3& block, std::uint64_t filled)
    {
        const glm::uvec3 first = block * kBlockVoxels;
        for (std::uint32_t v = 0; v < kChildren && filled != 0; ++v) {
            const glm::uvec3 voxel = first + glm::uvec3(v % 4, v / 4 % 4, v / 16);
            if (voxel.x >= size_.x || voxel.y >= size_.y || voxel.z >= size_.z)
                filled &= ~(1ull << v);
        }
        if (filled != 0)
            blocks_.push_back({keyOf(block), filled});
    }

    glm::uvec3 size_;
    glm::uvec3 blocksPerAxis_;
    std::vector<FilledBlock> blocks_;
};

// One brick of the voxel model, with the normals from the neighbourhood of each filled voxel.
std::optional<VoxelBrick> makeBrick(const BlockOccupancy& occupancy, const glm::uvec3& coordinate, std::uint32_t n,
                                    std::uint64_t& voxelsWithoutNormal)
{
    // The voxels of the brick and one voxel around it, so that every neighbour is at hand.
    const std::uint32_t padded = n + 2;
    std::vector<std::uint8_t> filled(static_cast<std::size_t>(padded) * padded * padded, 0);
    const glm::ivec3 low = glm::ivec3(coordinate * n) - 1;
    const glm::ivec3 high = low + glm::ivec3(padded) - 1;
    const auto floorDiv = [](int value) { return value >= 0 ? value / 4 : (value - 3) / 4; };
    const glm::ivec3 firstBlock(floorDiv(low.x), floorDiv(low.y), floorDiv(low.z));
    const glm::ivec3 lastBlock(floorDiv(high.x), floorDiv(high.y), floorDiv(high.z));
    bool any = false;
    for (int bz = firstBlock.z; bz <= lastBlock.z; ++bz) {
        for (int by = firstBlock.y; by <= lastBlock.y; ++by) {
            for (int bx = firstBlock.x; bx <= lastBlock.x; ++bx) {
                std::uint64_t bits = occupancy.filled({bx, by, bz});
                while (bits != 0) {
                    const int v = std::countr_zero(bits);
                    bits &= bits - 1;
                    const glm::ivec3 voxel = glm::ivec3(bx, by, bz) * 4 + glm::ivec3(v % 4, v / 4 % 4, v / 16);
                    const glm::ivec3 local = voxel - low;
                    if (glm::any(glm::lessThan(local, glm::ivec3(0))) ||
                        glm::any(glm::greaterThanEqual(local, glm::ivec3(static_cast<int>(padded)))))
                        continue;
                    filled[local.x + padded * (local.y + padded * static_cast<std::size_t>(local.z))] = 1;
                    any = true;
                }
            }
        }
    }
    if (!any)
        return std::nullopt;

    const auto at = [&](int x, int y, int z) {
        return filled[x + padded * (y + padded * static_cast<std::size_t>(z))] != 0;
    };
    VoxelBrick brick;
    brick.coordinate = coordinate;
    brick.occupancy.assign(voxelsPerBrick(n) / 64, 0);
    for (std::uint32_t z = 0; z < n; ++z) {
        for (std::uint32_t y = 0; y < n; ++y) {
            for (std::uint32_t x = 0; x < n; ++x) {
                const int px = static_cast<int>(x) + 1;
                const int py = static_cast<int>(y) + 1;
                const int pz = static_cast<int>(z) + 1;
                if (!at(px, py, pz))
                    continue;
                setFilled(brick.occupancy, voxelIndex(n, x, y, z));
                // WHY: a .cvox scene stores no surface normal. The directions to the empty
                // neighbours point out of the surface; their sum is the plainest estimate that
                // uses only the voxels, and it matches the face normal on flat, axis-aligned walls.
                glm::vec3 normal(0.0f);
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (!at(px + dx, py + dy, pz + dz))
                                normal += glm::vec3(dx, dy, dz);
                        }
                    }
                }
                if (glm::dot(normal, normal) == 0.0f) {
                    normal = {0.0f, 1.0f, 0.0f};
                    ++voxelsWithoutNormal;
                }
                brick.normals.push_back(encodeNormal(glm::normalize(normal)));
            }
        }
    }
    if (brick.normals.empty())
        return std::nullopt;
    return brick;
}

} // namespace

CvoxContent parseCvoxData(std::span<const std::uint8_t> data)
{
    DataReader reader(data);
    CvoxContent content;
    content.version = reader.read<std::int32_t>("the version");
    if (content.version != kCvoxVersion) {
        throw std::runtime_error(".cvox version " + std::to_string(content.version) + " is not supported (only " +
                                 std::to_string(kCvoxVersion) + ")");
    }
    for (int axis = 0; axis < 3; ++axis) {
        const std::int32_t length = reader.read<std::int32_t>("the scene size");
        if (length <= 0)
            throw std::runtime_error(".cvox scene size " + std::to_string(length) + " is not positive");
        content.size[axis] = static_cast<std::uint32_t>(length);
    }
    const std::int32_t typeCount = reader.read<std::int32_t>("the type count");
    if (typeCount < 0)
        throw std::runtime_error(".cvox type count " + std::to_string(typeCount) + " is negative");
    content.typeCount = static_cast<std::uint32_t>(typeCount);
    const std::uint32_t chunkCount = reader.read<std::uint32_t>("the chunk count");
    const std::uint32_t blockCount = reader.read<std::uint32_t>("the block count");
    const std::uint32_t voxelCount = reader.read<std::uint32_t>("the voxel count");

    const glm::uvec3 chunks = chunksPerAxis(content.size);
    const std::uint64_t expectedChunks = static_cast<std::uint64_t>(chunks.x) * chunks.y * chunks.z;
    if (chunkCount != expectedChunks) {
        throw std::runtime_error(".cvox has " + std::to_string(chunkCount) + " chunks, its size needs " +
                                 std::to_string(expectedChunks));
    }

    // A type is a name, two colours (6 floats), two materials (2 int32) and a roughness (float).
    for (std::uint32_t type = 0; type < content.typeCount; ++type) {
        reader.skipString("a type name");
        reader.skip(6 * sizeof(float) + 2 * sizeof(std::int32_t) + sizeof(float), "a type");
    }
    content.chunks = reader.readArray(chunkCount, "the chunks");
    content.blocks = reader.readArray(blockCount, "the blocks");
    content.voxels = reader.readArray(voxelCount / 2, "the voxels");
    return content;
}

CvoxContent readCvoxFile(const std::filesystem::path& path)
{
    const auto fail = [&](const std::string& problem) {
        throw std::runtime_error("'" + path.string() + "': " + problem);
    };

    std::ifstream file(path, std::ios::binary);
    if (!file)
        fail("cannot open the file");
    const std::vector<char> archiveBytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, archiveBytes.data(), archiveBytes.size(), 0))
        fail(std::string("not a ZIP archive (") + mz_zip_get_error_string(mz_zip_get_last_error(&zip)) + ")");

    std::vector<std::uint8_t> data;
    std::string problem;
    const int entry = mz_zip_reader_locate_file(&zip, "data", nullptr, 0);
    mz_zip_archive_file_stat stat{};
    if (entry < 0) {
        problem = "the archive has no \"data\" entry";
    } else if (!mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(entry), &stat)) {
        problem = "cannot read the \"data\" entry";
    } else {
        data.resize(static_cast<std::size_t>(stat.m_uncomp_size));
        if (!mz_zip_reader_extract_to_mem(&zip, static_cast<mz_uint>(entry), data.data(), data.size(), 0)) {
            problem = std::string("cannot unzip the \"data\" entry (") +
                      mz_zip_get_error_string(mz_zip_get_last_error(&zip)) + ")";
        }
    }
    mz_zip_reader_end(&zip);
    if (!problem.empty())
        fail(problem);

    try {
        return parseCvoxData(data);
    } catch (const std::runtime_error& error) {
        fail(error.what());
    }
    throw std::logic_error("unreachable");
}

VoxelModel cvoxToVoxelModel(const CvoxContent& content, const std::string& name, std::uint32_t brickSize,
                            std::uint64_t* voxelsWithoutNormal)
{
    if (!isSupportedBrickSize(brickSize))
        throw std::invalid_argument("Brick size " + std::to_string(brickSize) + " is not supported (8, 16 or 32)");
    const glm::uvec3 chunks = chunksPerAxis(content.size);
    if (content.chunks.size() != static_cast<std::uint64_t>(chunks.x) * chunks.y * chunks.z)
        throw std::runtime_error(".cvox chunk array does not match the scene size");

    const std::uint32_t n = brickSize;
    VoxelModel model;
    model.name = name;
    model.grid.brickSize = n;
    model.grid.voxelSize = 1.0f;
    model.grid.origin = glm::vec3(0.0f);
    model.grid.size = (content.size + (n - 1)) / n * n;
    model.source.mesh = name + ".cvox";
    model.source.rule = "cvox";
    model.source.resolution = std::max({content.size.x, content.size.y, content.size.z});

    const BlockOccupancy occupancy(content);

    // The bricks that hold a filled block, in the order of the voxel model. Every supported brick
    // size is a multiple of 4, so each block lies inside one brick.
    const glm::uvec3 bricksPerAxis = model.grid.size / n;
    const auto brickOrder = [&](const glm::uvec3& brick) {
        return brick.x + static_cast<std::uint64_t>(bricksPerAxis.x) *
                             (brick.y + static_cast<std::uint64_t>(bricksPerAxis.y) * brick.z);
    };
    std::vector<std::uint64_t> orders;
    orders.reserve(occupancy.blocks().size());
    for (const FilledBlock& block : occupancy.blocks()) {
        orders.push_back(brickOrder(occupancy.blockOf(block.key) * kBlockVoxels / n));
    }
    std::sort(orders.begin(), orders.end());
    orders.erase(std::unique(orders.begin(), orders.end()), orders.end());

    // Each brick goes to its own slot, so the result does not depend on the number of threads.
    std::vector<std::optional<VoxelBrick>> bricks(orders.size());
    std::vector<std::uint64_t> withoutNormal(orders.size(), 0);
    std::vector<std::size_t> jobs(orders.size());
    for (std::size_t i = 0; i < jobs.size(); ++i)
        jobs[i] = i;
    std::for_each(std::execution::par, jobs.begin(), jobs.end(), [&](std::size_t i) {
        const std::uint64_t order = orders[i];
        const glm::uvec3 coordinate(
            static_cast<std::uint32_t>(order % bricksPerAxis.x),
            static_cast<std::uint32_t>(order / bricksPerAxis.x % bricksPerAxis.y),
            static_cast<std::uint32_t>(order / (static_cast<std::uint64_t>(bricksPerAxis.x) * bricksPerAxis.y)));
        bricks[i] = makeBrick(occupancy, coordinate, n, withoutNormal[i]);
    });

    std::uint64_t totalWithoutNormal = 0;
    for (std::size_t i = 0; i < bricks.size(); ++i) {
        if (bricks[i])
            model.bricks.push_back(std::move(*bricks[i]));
        totalWithoutNormal += withoutNormal[i];
    }
    if (voxelsWithoutNormal != nullptr)
        *voxelsWithoutNormal = totalWithoutNormal;
    model.validate();
    return model;
}

CvoxImportReport importCvox(const std::filesystem::path& cvoxFile, const CvoxImportOptions& options)
{
    CvoxImportReport report;

    const Clock::time_point readStart = Clock::now();
    const CvoxContent content = readCvoxFile(cvoxFile);
    report.readSeconds = secondsSince(readStart);
    report.sceneSize = content.size;
    report.types = content.typeCount;

    const Clock::time_point convertStart = Clock::now();
    const VoxelModel model =
        cvoxToVoxelModel(content, cvoxFile.stem().string(), options.brickSize, &report.voxelsWithoutNormal);
    report.convertSeconds = secondsSince(convertStart);
    report.grid = model.grid;
    report.bricks = model.bricks.size();
    report.voxels = model.voxelCount();

    const Clock::time_point writeStart = Clock::now();
    report.output =
        options.output.empty() ? std::filesystem::path(cvoxFile).replace_extension(".voxels") : options.output;
    if (report.output.has_parent_path())
        std::filesystem::create_directories(report.output.parent_path());
    saveVoxelModel(report.output, model);
    report.writeSeconds = secondsSince(writeStart);
    report.fileBytes = std::filesystem::file_size(report.output);
    return report;
}

} // namespace thesis::voxel
