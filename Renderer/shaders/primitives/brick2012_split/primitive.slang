// ============================================================================
// READING ORDER: FILE 23B (wires SplitLayout + NoMipmap into brick2012.slang)
// ============================================================================
// Primitive kind "brick2012_split": 16-bit split cells + separate `attributes`
// buffer, plain 1x1 column DDA (`NoMipmap`).
// ============================================================================

import types;
import work;
import brick2012;
import brick2012_split;

public bool intersectPrimitive(Ray ray, uint primitiveId, out PrimitiveHit hit, inout WorkCounter work)
{
    return intersectBrick<SplitLayout, NoMipmap>(ray, primitiveId, hit, work);
}

public uint primitiveAttributes(uint primitiveId, PrimitiveHit hit, inout WorkCounter work)
{
    return brickAttributes<SplitLayout>(primitiveId, hit, work);
}
