// ============================================================================
// READING ORDER: 14 / 38  (Prev: work.slang -> Next: closest.slang)
// ============================================================================
// PURPOSE:
// Ray vs. Axis-Aligned Bounding Box (AABB) Slab Tests shared by all tracers and
// primitive kinds:
//   - `intersectAabb`: Entry hit distance `t` and face `0..5` (`-X,+X,-Y,+Y,-Z,+Z`).
//   - `clipRayToBox`: Clips `[tMin, tMax]` to `[tEnter, tExit]` inside a box (used
//     by grid and octree tracers when entering their root grid).
//   - `safeInverse` + `boxEntry`: Fast precomputed-inverse slab test used in tight
//     inner loops (like BVH traversal in `trace_software_bvh.slang`).
//
// NUMERICAL EDGE CASE — ZERO RAY DIRECTION (`direction[axis] == 0.0`):
// A naive `1.0 / ray.direction` produces `0.0 * Infinity = NaN` if a ray runs
// parallel to a box face AND its origin lies right on that face!
//   - `intersectAabb` and `clipRayToBox` branch explicitly on `direction[axis] == 0.0`.
//   - `safeInverse` replaces tiny/zero components with finite `kFlatInverse = 1e20`,
//     and `boxEntry` treats flat axes whose origin lies in `[lo, hi]` as `[-kNever, +kNever]`.
// ============================================================================

import types;

// Returns true if `ray` enters `box` at a distance t with tMin <= t <= tMax. `face` is the side
// the ray enters through: 0..5 = -X, +X, -Y, +Y, -Z, +Z.
// Rays that start inside the box report no hit for it (cameras are outside). A direction
// component of zero is a case of its own, as in clipRayToBox: a ray in the plane of a side
// runs inside the box along that axis.
public bool intersectAabb(Ray ray, Aabb box, out float t, out uint face)
{
    t = 0.0;
    face = 0;

    const float3 lo = box.lo();
    const float3 hi = box.hi();
    float tEnter = -kNever;
    float tExit = kNever;
    uint enterAxis = 0;
    for (uint axis = 0; axis < 3; ++axis)
    {
        if (ray.direction[axis] == 0.0)
        {
            if (ray.origin[axis] < lo[axis] || ray.origin[axis] > hi[axis])
                return false;
            continue;
        }
        const float tA = (lo[axis] - ray.origin[axis]) / ray.direction[axis];
        const float tB = (hi[axis] - ray.origin[axis]) / ray.direction[axis];
        const float tNear = min(tA, tB);
        if (tNear > tEnter) // on a tie, the first axis: x, then y, then z
        {
            tEnter = tNear;
            enterAxis = axis;
        }
        tExit = min(tExit, max(tA, tB));
    }

    if (tEnter > tExit || tEnter < ray.tMin || tEnter > ray.tMax)
        return false;

    t = tEnter;
    face = enterAxis * 2 + (ray.direction[enterAxis] > 0.0 ? 0 : 1);
    return true;
}

// The part of the ray inside the box from `lo` to `hi`: from tEnter to tExit, inside the limits
// tMin and tMax of the ray. Returns false if there is none. A ray that starts inside the box
// gets tEnter = tMin. A direction component of zero is a case of its own, because a division
// gives no usable number when the origin lies on a side of the box.
public bool clipRayToBox(Ray ray, float3 lo, float3 hi, out float tEnter, out float tExit)
{
    tEnter = ray.tMin;
    tExit = ray.tMax;
    for (uint axis = 0; axis < 3; ++axis)
    {
        if (ray.direction[axis] == 0.0)
        {
            if (ray.origin[axis] < lo[axis] || ray.origin[axis] > hi[axis])
                return false;
            continue;
        }
        const float tA = (lo[axis] - ray.origin[axis]) / ray.direction[axis];
        const float tB = (hi[axis] - ray.origin[axis]) / ray.direction[axis];
        tEnter = max(tEnter, min(tA, tB));
        tExit = min(tExit, max(tA, tB));
    }
    return tEnter <= tExit;
}

// What safeInverse gives for a direction component of (almost) zero: very large and finite.
static const float kFlatInverse = 1.0e20;

// 1 / direction for box tests that run many times for one ray. A component of (almost) zero
// becomes kFlatInverse, so the products in boxEntry never give "not a number".
public float3 safeInverse(float3 direction)
{
    const float tiny = 1.0 / kFlatInverse;
    return float3(abs(direction.x) < tiny ? kFlatInverse : 1.0 / direction.x,
                  abs(direction.y) < tiny ? kFlatInverse : 1.0 / direction.y,
                  abs(direction.z) < tiny ? kFlatInverse : 1.0 / direction.z);
}

// The distance at which the ray enters the box from `lo` to `hi`, or kNever if it misses the
// box between tMin and tMax. A ray that starts inside the box gets tMin.
// `inverseDirection` comes from safeInverse.
public float boxEntry(float3 origin, float3 inverseDirection, float3 lo, float3 hi, float tMin, float tMax)
{
    const float3 t0 = (lo - origin) * inverseDirection;
    const float3 t1 = (hi - origin) * inverseDirection;
    float3 tNear = min(t0, t1);
    float3 tFar = max(t0, t1);
    // A flat axis (direction component of zero) runs the ray parallel to its two sides: between
    // them for every t, or for none. For an origin on a side the product above is 0, no distance
    // at all, and the box would be lost; as in clipRayToBox, the origin decides instead.
    for (uint axis = 0; axis < 3; ++axis)
    {
        if (inverseDirection[axis] == kFlatInverse && origin[axis] >= lo[axis] && origin[axis] <= hi[axis])
        {
            tNear[axis] = -kNever;
            tFar[axis] = kNever;
        }
    }
    const float tEnter = max(max(max(tNear.x, tNear.y), tNear.z), tMin);
    const float tExit = min(min(min(tFar.x, tFar.y), tFar.z), tMax);
    return tEnter <= tExit ? tEnter : kNever;
}
