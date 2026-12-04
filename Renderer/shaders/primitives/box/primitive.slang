// ============================================================================
// OPTIONAL REFERENCE (outside the 38-file core reading order)
// ============================================================================
// Primitive kind "box": every primitive is a solid axis-aligned box.
//
// Every primitive kind (`box`, `bitmask`, `brick2012_*`) implements two functions
// in `shaders/primitives/<kind>/primitive.slang`:
//   1. `intersectPrimitive(Ray, uint primitiveId, out PrimitiveHit, inout WorkCounter)`
//      Called for every candidate AABB the outer search structure reaches.
//   2. `primitiveAttributes(uint primitiveId, PrimitiveHit, inout WorkCounter)`
//      Called ONCE per ray for the winning hit (`ClosestHit::finish()`) to return
//      `Hit.attributes` (normal + `THESIS_HIT_HAS_NORMAL`, or `0` for plain boxes).
//
// Every tracer compiles once per primitive kind (`import primitive;`) — changing
// what lives inside a box NEVER touches any tracer!
// ============================================================================

import types;
import work;
import aabb;
import bounds;

public bool intersectPrimitive(Ray ray, uint primitiveId, out PrimitiveHit hit, inout WorkCounter work)
{
    hit.detail = 0;
    return intersectAabb(ray, gPrimitiveBounds[primitiveId], hit.t, hit.face);
}

// A box stores nothing for a hit point. The shading uses the face of the box.
public uint primitiveAttributes(uint primitiveId, PrimitiveHit hit, inout WorkCounter work)
{
    return 0;
}
