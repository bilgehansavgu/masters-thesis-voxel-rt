// ============================================================================
// READING ORDER: 33 / 38  (Prev: pipeline_stages.slang -> Next: trace_pipeline_reorder.slang)
// ============================================================================
// PURPOSE:
// Entry points for the plain `hardware_pipeline` tracer (standard Vulkan
// `TraceRay` without SER).
//
// FOLLOW ONE RAY THROUGH THE 4 RT-PIPELINE STAGES:
//   1. `rayGeneration`: reads `gRays[DispatchRaysIndex().x]`, initializes
//      `payload.hit = makeMiss(ray)`, and calls `TraceRay(...)`.
//   2. `intersectBrick`: invoked by the RT core for EVERY candidate brick AABB
//      along the ray; runs the exact same brick DDA as every other tracer and
//      reports hits via `ReportHit`.
//   3. `closestHit` (if any brick reported a hit) OR `miss` (if none did):
//      `closestHit` decodes the winning normal once into `payload.hit`.
//   4. Back in `rayGeneration`: `endRay()` writes `payload.hit` to `gHits`.
//
// Compare this 4-stage pipeline against `trace_hardware.slang` (#30) —
// same RT cores, same BVH, same brick test, purely comparing multi-stage
// `vkCmdTraceRaysKHR` scheduling vs. inline compute `RayQuery`!
// ============================================================================

// Hardware pipeline tracer: the same search as the hardware tracer (the GPU builds and walks the
// BVH), but as a ray tracing pipeline instead of a ray query in a compute shader. The brick test
// runs in an intersection shader, which the GPU calls for every box its walk reaches.
// Compiled once per primitive kind; `primitive` resolves to shaders/primitives/<kind>/.

import types;
import closest;
import pipeline_stages;

[shader("raygeneration")]
void rayGeneration()
{
    const uint rayIndex = DispatchRaysIndex().x;
    if (rayIndex >= gParams.rayCount)
        return;
    const Ray ray = gRays[rayIndex];
    beginRay(rayIndex);
    Payload payload;
    payload.hit = makeMiss(ray);
    TraceRay(gScene, RAY_FLAG_FORCE_OPAQUE, 0xFF, 0, 0, 0, rayDesc(ray), payload);
    endRay(rayIndex, payload.hit);
}

[shader("intersection")]
void intersectBrick()
{
    testBrick();
}

[shader("closesthit")]
void closestHit(inout Payload payload, PrimitiveHit hit)
{
    finishHit(payload, hit);
}

// The payload already holds the miss.
[shader("miss")]
void miss(inout Payload payload) {}
