#pragma once

// Side: CPU

#include "thesis/voxel/VoxelModel.h"

#include <glm/vec3.hpp>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace thesis::voxel {

// The voxel file of the NAADF engine (Ulschmid et al., "NAADF: Globally Illuminated Voxel Worlds
// Accelerated with Nested Axis-Aligned Distance Fields", CGF 2026; github.com/cg-tuwien/NAADF),
// read so that the scenes of that paper can be traced here. The layout follows ModelData.Save()
// and ModelData.Load() of that engine, file version 3.
//
// A .cvox file is a ZIP archive with one entry, "data". All numbers are little endian:
//   int32 version, int32 size x, y, z (voxels, +y up), int32 type count,
//   uint32 chunk count, block count, voxel count,
//   one entry per type: a NUL-terminated name, 6 floats (two colours), 2 int32, 1 float,
//   uint32 chunks[chunk count], uint32 blocks[block count], uint32 voxels[voxel count / 2].
//
// Three levels: a chunk is 4^3 blocks, a block is 4^3 voxels, so a chunk is 16^3 voxels.
// Chunk (x, y, z) is entry x + cx * (y + cy * z) with cx, cy the chunks per axis, rounded up.
// A chunk or block entry keeps its state in the top two bits:
//   0 = empty, 1 = filled with one type (low 30 bits), 2 = parent (low 30 bits = first child).
// The 64 blocks of a parent chunk start at that index in `blocks`, in order x + 4 * (y + 4 * z).
// The 64 voxels of a parent block start at that index in `voxels`, two 16-bit voxels per uint32,
// the even voxel in the low half. A voxel is filled when its bit 15 is set.
struct CvoxContent {
    std::int32_t version = 0;
    glm::uvec3 size{0}; // voxels along each axis
    std::uint32_t typeCount = 0;
    std::vector<std::uint32_t> chunks;
    std::vector<std::uint32_t> blocks;
    std::vector<std::uint32_t> voxels; // two voxels per entry
};

// The bits of a chunk or block entry, and of a voxel.
inline constexpr std::uint32_t kCvoxStateShift = 30;
inline constexpr std::uint32_t kCvoxStateEmpty = 0;
inline constexpr std::uint32_t kCvoxStateUniform = 1;
inline constexpr std::uint32_t kCvoxStateParent = 2;
inline constexpr std::uint32_t kCvoxIndexMask = 0x3FFFFFFFu;
inline constexpr std::uint32_t kCvoxVoxelFilled = 0x8000u;
inline constexpr std::int32_t kCvoxVersion = 3;

// Reads the "data" entry, already unzipped. Throws std::runtime_error when it is cut short, has
// another version, or its counts do not fit its size.
[[nodiscard]] CvoxContent parseCvoxData(std::span<const std::uint8_t> data);
// Unzips and reads a .cvox file. Throws std::runtime_error naming the file when it is missing,
// not a ZIP archive, has no "data" entry, or parseCvoxData() refuses the entry.
[[nodiscard]] CvoxContent readCvoxFile(const std::filesystem::path& path);

// The voxels of a .cvox scene as a voxel model with bricks of `brickSize`: voxel (x, y, z) of the
// scene is voxel (x, y, z) of the grid, the voxel size is 1 and the origin is 0. Voxel types
// (colour, material) are dropped: the voxel model has none.
//
// A .cvox file has no normals, so each filled voxel gets the normal of its 3 x 3 x 3
// neighbourhood: the sum of the directions to the empty neighbours, normalized. Voxels without an
// empty neighbour, or whose empty neighbours cancel out, get +y.
// `voxelsWithoutNormal`, if set, gets the number of voxels that got +y that way.
// Throws std::runtime_error when an index points outside its array, and std::invalid_argument for
// an unsupported brick size.
[[nodiscard]] VoxelModel cvoxToVoxelModel(const CvoxContent& content, const std::string& name, std::uint32_t brickSize,
                                          std::uint64_t* voxelsWithoutNormal = nullptr);

struct CvoxImportOptions {
    std::uint32_t brickSize = 32;
    // The voxel file to write. Empty: "<file name>.voxels" next to the .cvox file.
    std::filesystem::path output;
};

struct CvoxImportReport {
    glm::uvec3 sceneSize{0};
    std::uint32_t types = 0;
    VoxelGrid grid;
    std::uint64_t bricks = 0;
    std::uint64_t voxels = 0;
    std::uint64_t voxelsWithoutNormal = 0; // the voxels that got +y, see cvoxToVoxelModel()
    double readSeconds = 0.0;
    double convertSeconds = 0.0;
    double writeSeconds = 0.0;
    std::filesystem::path output;
    std::uint64_t fileBytes = 0;
};

// .cvox file to voxel file: readCvoxFile(), cvoxToVoxelModel(), saveVoxelModel().
CvoxImportReport importCvox(const std::filesystem::path& cvoxFile, const CvoxImportOptions& options);

} // namespace thesis::voxel
