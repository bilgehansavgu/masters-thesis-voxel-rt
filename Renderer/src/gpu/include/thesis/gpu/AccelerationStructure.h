#pragma once

// Side: GPU

// ============================================================================
// READING ORDER: FILE 37E (after RayTracingPipeline.h — END OF CORE READING ORDER!)
// ============================================================================
// PURPOSE:
// RAII wrapper for a Vulkan Hardware Acceleration Structure
// (`VkAccelerationStructureKHR`, used for both BLAS and TLAS inside `BoxBvh`,
// FILE 25E) plus its GPU-timed build helper `buildAccelerationStructure`.
//
// Notice `AccelerationStructureBuild` returns THREE benchmark quantities:
//   - `structure` (owns the final BLAS/TLAS VRAM buffer — `structure.size()`),
//   - `gpuMilliseconds` (hardware timestamp query around the GPU build command),
//   - `scratchBytes` (temporary peak VRAM required during the build, freed
//     right after — important when analyzing memory budgets on large scenes!).
//
// CONGRATULATIONS — YOU HAVE REACHED THE END OF THE CORE THESIS READING ORDER!
// You now understand every layer from PLY mesh -> 3D voxelizer -> 5 encodings
// (box, inline, split, inline_mip, split_mip, bitmask) -> GPU brick DDA +
// hierarchical mipmap skipping -> 8 tracers (null, grid, octree, software BVH,
// hardware RayQuery, hardware RT pipeline + SER) -> unified FramePipeline ->
// shading/work heatmaps -> reproducible benchmark -> Vulkan RAII wrappers.
// ============================================================================

#include "thesis/gpu/Buffer.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace thesis::gpu {

class Context;

// The GPU's own search structure (bottom or top level), with the buffer that stores it.
class AccelerationStructure {
public:
    AccelerationStructure() = default;
    AccelerationStructure(const Context& context, VkAccelerationStructureTypeKHR type, VkDeviceSize size);
    ~AccelerationStructure();
    AccelerationStructure(AccelerationStructure&& other) noexcept;
    AccelerationStructure& operator=(AccelerationStructure&& other) noexcept;
    AccelerationStructure(const AccelerationStructure&) = delete;
    AccelerationStructure& operator=(const AccelerationStructure&) = delete;

    [[nodiscard]] VkAccelerationStructureKHR handle() const { return handle_; }
    [[nodiscard]] VkDeviceAddress address() const { return address_; }
    [[nodiscard]] VkDeviceSize size() const { return storage_.size(); }

private:
    void release() noexcept;

    const Context* context_ = nullptr;
    Buffer storage_;
    VkAccelerationStructureKHR handle_ = VK_NULL_HANDLE;
    VkDeviceAddress address_ = 0;
};

struct AccelerationStructureBuild {
    AccelerationStructure structure;
    double gpuMilliseconds = 0.0;
    VkDeviceSize scratchBytes = 0; // temporary memory the build needed (freed afterwards)
};

// Builds one acceleration structure from a single geometry and waits for it. The build's GPU
// time is measured with timestamp queries.
[[nodiscard]] AccelerationStructureBuild buildAccelerationStructure(const Context& context,
                                                                    VkAccelerationStructureTypeKHR type,
                                                                    const VkAccelerationStructureGeometryKHR& geometry,
                                                                    std::uint32_t primitiveCount,
                                                                    VkBuildAccelerationStructureFlagsKHR flags);

} // namespace thesis::gpu
