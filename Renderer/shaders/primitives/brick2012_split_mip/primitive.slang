// ============================================================================
// READING ORDER: FILE 23D (wires SplitLayout + StoredMipmap into brick2012.slang)
// ============================================================================
// Primitive kind "brick2012_split_mip": 16-bit split cells + separate normals
// + 2D min/max height mipmap skipping (`StoredMipmap`).
// ============================================================================

import types;
import work;
import brick2012;
import brick2012_split;
import brick2012_mipmap;

public bool intersectPrimitive(Ray ray, uint primitiveId, out PrimitiveHit hit, inout WorkCounter work)
{
    return intersectBrick<SplitLayout, StoredMipmap>(ray, primitiveId, hit, work);
}

public uint primitiveAttributes(uint primitiveId, PrimitiveHit hit, inout WorkCounter work)
{
    return brickAttributes<SplitLayout>(primitiveId, hit, work);
}
