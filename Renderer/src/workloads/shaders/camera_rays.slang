// ============================================================================
// READING ORDER: 35 / 38  (Prev: trace_pipeline_reorder.slang -> Next: shade_work.slang)
// ============================================================================
// PURPOSE:
// Stage 1 of every rendered frame: turns the pinhole camera basis vectors
// (`Camera::frame()`) into a 1D list of primary rays (`gRays`).
//
// KEY THESIS DETAIL — `THESIS_RAY_INDEX(rayOrder, x, y, width, height)`:
// Notice line 39 does NOT just write `gRays[y * width + x]`!
// Instead it uses the shared macro from `RayOrder.h` (#2):
//   - Row-major order: 32 threads in a warp trace a thin 32x1 horizontal strip
//     across the screen.
//   - Tiled (8x4) order: 32 threads in a warp trace a compact 8x4 pixel tile!
//     Adjacent pixels in 2D hit the SAME bricks and share the SAME BVH/octree
//     branches, dramatically cutting warp divergence and L1 cache thrashing!
//
// Because every compute tracer simply indexes `gRays[threadId.x]`, changing
// `gCamera.rayOrder` lets us benchmark Row vs. Tiled ray coherence across ALL
// tracers without touching a single tracer shader!
// ============================================================================

// Ray workload: one primary ray per pixel from a pinhole camera, written in the ray order of the
// batch (thesis/shared/RayOrder.h).

import types;
#include "thesis/shared/Bindings.h"
#include "thesis/shared/RayOrder.h"

struct CameraParams
{
    float4 origin;
    float4 forward;
    float4 right;  // scaled: the image plane at distance 1 spans [-1, 1]
    float4 up;     // scaled likewise
    uint width;
    uint height;
    uint rayOrder; // THESIS_RAY_ORDER_*
    uint pad1;
};

[[vk::push_constant]] ConstantBuffer<CameraParams> gCamera;

[[vk::binding(THESIS_BINDING_RAYS, 0)]] RWStructuredBuffer<Ray> gRays;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 threadId : SV_DispatchThreadID)
{
    if (threadId.x >= gCamera.width || threadId.y >= gCamera.height)
        return;

    float2 pixelCenter = float2(threadId.xy) + 0.5;
    float2 ndc = pixelCenter / float2(gCamera.width, gCamera.height) * 2.0 - 1.0;  // y grows downwards

    Ray ray;
    ray.origin = gCamera.origin.xyz;
    ray.tMin = 0.0;
    ray.direction = normalize(gCamera.forward.xyz + ndc.x * gCamera.right.xyz - ndc.y * gCamera.up.xyz);
    ray.tMax = 1.0e30;
    gRays[THESIS_RAY_INDEX(gCamera.rayOrder, threadId.x, threadId.y, gCamera.width, gCamera.height)] = ray;
}
