#pragma once

// Side: GPU

#include "thesis/gpu/Context.h"

#include <vulkan/vulkan.h>

namespace thesis::gpu {

// Storage buffer writes of one shader become visible to the next shader (e.g. rays -> tracer ->
// shading). Both sides are every stage of Context::storageShaderStages(), so the barrier holds
// whether a step runs as a compute shader or as a ray tracing pipeline.
void shaderToShaderBarrier(const Context& context, VkCommandBuffer cmd);

// The writes of `srcStage` become visible to every read of every later command, in this
// submission and in later ones. For one-off work such as an upload or a build.
// WHY a barrier although Context::submitAndWait waits for a fence: a fence makes the writes
// available, but its second access scope is empty, so it makes them visible to no later read.
void writesVisibleToLaterCommands(VkCommandBuffer cmd, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess);

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                  VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                  VkAccessFlags2 dstAccess);

} // namespace thesis::gpu
