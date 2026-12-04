// ============================================================================
// OPTIONAL REFERENCE (outside the 38-file core reading order)
// ============================================================================
// PURPOSE:
// Declares the shared `gPrimitiveBounds` storage buffer (Descriptor Set 0,
// binding 8) ONCE so both primitive shaders (`brick2012.slang`, `bitmask`, `box`)
// and RT-pipeline intersection shaders (`pipeline_stages.slang`) share the same
// binding declaration without duplicate-binding conflicts.
// ============================================================================

import types;
#include "thesis/shared/Bindings.h"

[[vk::binding(THESIS_BINDING_PRIMITIVE_BOUNDS, 0)]]
public StructuredBuffer<Aabb> gPrimitiveBounds;
