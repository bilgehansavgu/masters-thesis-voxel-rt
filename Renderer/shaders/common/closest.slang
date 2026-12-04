// ============================================================================
// READING ORDER: 15 / 38  (Prev: aabb.slang -> Next: brick2012.slang)
// ============================================================================
// PURPOSE:
// Tracks the closest hit found so far for one ray (`ClosestHit`), unifying how
// EVERY searching tracer (software grid/octree/BVH, hardware RayQuery, and
// hardware RT pipelines) invokes the active primitive kind (`import primitive;`).
//
// THREE DESIGN PATTERNS HERE:
// 1. Ray Shortening (`shortened.tMax = t`):
//    Every `closest.test(ray, primitiveId)` passes a ray truncated to the closest
//    hit distance `t` found so far, so `intersectBrick` exits immediately past `t`!
// 2. Deferred Attribute Fetch (`closest.finish()`):
//    During search, `test()` only stores `PrimitiveHit` (`t`, `face`, `detail`).
//    Only ONCE, after the entire scene search ends, does `finish()` call
//    `primitiveAttributes()` to fetch and pack the winning voxel's normal!
// 3. Multi-Stage RT Pipeline Constructors (`resume()` and `found()`):
//    Compute tracers call `ClosestHit.none(ray, rayIndex)`. Ray tracing pipeline
//    intersection shaders call `ClosestHit.resume(...)` (resuming `WorkCounter`
//    from `gRayWork`), and closest-hit shaders call `ClosestHit.found(...)` before
//    `finish()`!
// ============================================================================

import types;
import work;
import primitive;

public struct ClosestHit
{
    public float t;         // distance of the closest hit; the ray's tMax while there is none
    public uint  primitive; // kNoHit while there is none
    PrimitiveHit hit;
    public WorkCounter work;

    // `rayIndex` is the index of the ray in the ray list. The counting variant needs it to know
    // whether this is the ray of the ray log.
    public static ClosestHit none(Ray ray, uint rayIndex)
    {
        return noHitYet(ray, WorkCounter.start(rayIndex));
    }

    // For a shader of a ray tracing pipeline that runs in the middle of a ray (an intersection
    // shader): the closest hit so far is only known as a distance, the ray's tMax (RayTCurrent),
    // and the work so far is in the work list (WorkCounter.resume).
    public static ClosestHit resume(Ray ray, uint rayIndex)
    {
        // Not through none(): that would start a new count (a clock read and a ray log read)
        // only to throw it away.
        return noHitYet(ray, WorkCounter.resume(rayIndex));
    }

    // No hit yet: the ray reaches to its tMax, with the work counted so far.
    static ClosestHit noHitYet(Ray ray, WorkCounter work)
    {
        ClosestHit closest;
        closest.t = ray.tMax;
        closest.primitive = kNoHit;
        closest.hit.t = ray.tMax;
        closest.hit.face = 0;
        closest.hit.detail = 0;
        closest.work = work;
        return closest;
    }

    // The hit that an earlier shader of the same ray found and the hardware kept as the closest
    // (in a ray tracing pipeline's closest-hit shader). finish() then reads its attributes.
    public static ClosestHit found(uint primitiveId, PrimitiveHit hit, uint rayIndex)
    {
        ClosestHit closest;
        closest.t = hit.t;
        closest.primitive = primitiveId;
        closest.hit = hit;
        closest.work = WorkCounter.resume(rayIndex);
        return closest;
    }

    // What the primitive kind reported for the closest hit (valid when primitive != kNoHit).
    public PrimitiveHit primitiveHit() { return hit; }

    // Tests the ray against one primitive. Returns true if that primitive is now the closest hit.
    // The test ends at the closest hit so far: nothing behind it can matter.
    [mutating] public bool test(Ray ray, uint primitiveId)
    {
        work.primitiveTest(primitiveId);
        Ray shortened = ray;
        shortened.tMax = t;
        PrimitiveHit candidate;
        if (!intersectPrimitive(shortened, primitiveId, candidate, work) || candidate.t >= t)
            return false;
        t = candidate.t;
        primitive = primitiveId;
        work.closerHit(primitiveId, t);
        hit = candidate;
        return true;
    }

    // The entry for the hit list. Reads the attributes of the hit point: one read for each ray.
    [mutating] public Hit finish()
    {
        Hit result;
        result.t = t;
        result.primitive = primitive;
        result.face = 0;
        result.attributes = 0;
        if (primitive != kNoHit)
        {
            result.face = hit.face;
            result.attributes = primitiveAttributes(primitive, hit, work);
        }
        work.result(result);
        return result;
    }
};
