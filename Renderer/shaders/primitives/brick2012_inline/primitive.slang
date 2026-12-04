// ============================================================================
// READING ORDER: FILE 23A (wires InlineLayout + NoMipmap into brick2012.slang)
// ============================================================================
// Primitive kind "brick2012_inline": 32-bit inline cells, plain 1x1 column DDA
// (`NoMipmap` strips all mipmap code at compile time!).
// ============================================================================

import types;
import work;
import brick2012;
import brick2012_inline;

public bool intersectPrimitive(Ray ray, uint primitiveId, out PrimitiveHit hit, inout WorkCounter work)
{
    return intersectBrick<InlineLayout, NoMipmap>(ray, primitiveId, hit, work);
}

public uint primitiveAttributes(uint primitiveId, PrimitiveHit hit, inout WorkCounter work)
{
    return brickAttributes<InlineLayout>(primitiveId, hit, work);
}
