// ============================================================================
// READING ORDER: 30 / 38  (Prev: BoxBvh.h -> Next: HardwarePipelineTracer.cpp)
// ============================================================================
// PURPOSE:
// The entire inline Hardware RT compute shader — look how shockingly concise
// it is (~55 lines!) because fixed-function RT cores replace the whole BVH
// stack traversal loop!
//
// HOW `RayQuery` WORKS WITH PROCEDURAL VOXEL PRIMITIVES (STEP BY STEP):
//   1. `RayQuery<RAY_FLAG_FORCE_OPAQUE> query`: declares a hardware traversal
//      object. Because all voxel bricks are opaque, `RAY_FLAG_FORCE_OPAQUE`
//      lets RT cores skip any-hit shader checks.
//   2. `query.TraceRayInline(gScene, ...)`: initializes RT-core BVH traversal
//      on the TLAS (`gScene`) with `[ray.tMin, ray.tMax]`.
//   3. `while (query.Proceed())`: hands control to the RT core! The RT core
//      walks the hardware BVH until the ray hits a procedural primitive's AABB
//      (a brick box or leaf box), then pauses and returns `true` to our shader.
//   4. Inside the `while` body: we call the EXACT SAME `closest.test(ray,
//      query.CandidatePrimitiveIndex())` used by every software tracer!
//   5. **CRITICAL FEEDBACK LINE**:
//        `if (closest.test(...)) query.CommitProceduralPrimitiveHit(closest.t);`
//      Calling `CommitProceduralPrimitiveHit(closest.t)` tells the RT core:
//      "I found an actual voxel hit at `closest.t` — shrink your active ray
//      `tMax` to `closest.t` right now!"
//      On the next `query.Proceed()`, the RT core automatically prunes every
//      farther BVH branch behind `closest.t`!
// ============================================================================

// Hardware tracer: the ray tracing cores walk the GPU-built BVH and hand us every primitive box
// the ray touches; we answer with the same primitive test the software tracer uses.
// Compiled once per primitive kind; `primitive` resolves to shaders/primitives/<kind>/.

import types;
import closest;
#include "thesis/shared/Bindings.h"
#include "thesis/tracers/hardware/HardwareShared.h"

struct TraceParams
{
    uint rayCount;
    uint pad0;
    uint pad1;
    uint pad2;
};

[[vk::push_constant]] ConstantBuffer<TraceParams> gParams;

[[vk::binding(THESIS_BINDING_RAYS, 0)]] StructuredBuffer<Ray> gRays;
[[vk::binding(THESIS_BINDING_HITS, 0)]] RWStructuredBuffer<Hit> gHits;
[[vk::binding(THESIS_BINDING_HARDWARE_SCENE, 0)]] RaytracingAccelerationStructure gScene;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 threadId : SV_DispatchThreadID)
{
    uint rayIndex = threadId.x;
    if (rayIndex >= gParams.rayCount)
        return;

    Ray ray = gRays[rayIndex];
    ClosestHit closest = ClosestHit.none(ray, rayIndex);

    RayDesc desc;
    desc.Origin = ray.origin;
    desc.TMin = ray.tMin;
    desc.Direction = ray.direction;
    desc.TMax = ray.tMax;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(gScene, RAY_FLAG_NONE, 0xFF, desc);

    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_PROCEDURAL_PRIMITIVE)
        {
            // Tells the hardware to skip everything farther than this hit.
            if (closest.test(ray, query.CandidatePrimitiveIndex()))
                query.CommitProceduralPrimitiveHit(closest.t);
        }
    }

    gHits[rayIndex] = closest.finish();
    closest.work.store(rayIndex);
}
