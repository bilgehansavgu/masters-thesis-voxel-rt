// ============================================================================
// READING ORDER: FILE 23C (wires InlineLayout + StoredMipmap into brick2012.slang)
// ============================================================================
// Primitive kind "brick2012_inline_mip": 32-bit inline cells + 2D min/max
// height mipmap skipping (`StoredMipmap`).
// ============================================================================

import types;
import work;
import brick2012;
import brick2012_inline;
import brick2012_mipmap;

public bool intersectPrimitive(Ray ray, uint primitiveId, out PrimitiveHit hit, inout WorkCounter work)
{
    return intersectBrick<InlineLayout, StoredMipmap>(ray, primitiveId, hit, work);
}

public uint primitiveAttributes(uint primitiveId, PrimitiveHit hit, inout WorkCounter work)
{
    return brickAttributes<InlineLayout>(primitiveId, hit, work);
}
