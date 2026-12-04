// ============================================================================
// READING ORDER: 4 / 38  (Prev: OctNormal.cpp -> Next: Voxelizer.cpp)
// ============================================================================
// PURPOSE:
// Unpacks a 16-bit octahedral normal (`bits 0..7 = x`, `bits 8..15 = y`) back
// into a 3D unit vector on the GPU during shading (`shade.slang`).
//
// HOW THE BRANCHLESS LOWER-HEMISPHERE UNFOLD WORKS:
//   - `z = 1.0 - |x| - |y|`:
//     * If `z >= 0` (upper hemisphere), `fold = max(-z, 0.0) = 0`, so `x` and `y`
//       stay untouched!
//     * If `z < 0` (lower hemisphere, folded into a corner triangle of `[-1,1]^2`),
//       `fold = -z > 0`, and shifting `x` and `y` toward 0 by `fold` mathematically
//       equals the exact reflection across the diagonal edge `|x| + |y| = 1`!
//   - `normalize(float3(x, y, z))` projects the octahedron point back onto the sphere.
//
// `tests/TestNormals.cpp` runs this shader for all 65,536 possible 16-bit values
// and checks that CPU and GPU agree everywhere!
// ============================================================================

public float3 decodeNormal(uint packed)
{
    float x = float(packed & 0xFF) / 255.0 * 2.0 - 1.0;
    float y = float((packed >> 8) & 0xFF) / 255.0 * 2.0 - 1.0;
    const float z = 1.0 - abs(x) - abs(y);
    const float fold = max(-z, 0.0);
    x += x >= 0.0 ? -fold : fold;
    y += y >= 0.0 ? -fold : fold;
    return normalize(float3(x, y, z));
}
