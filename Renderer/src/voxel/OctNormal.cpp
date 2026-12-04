// ============================================================================
// READING ORDER: FILE 7B (after OctNormal.h, before normals.slang as File 7C)
// ============================================================================
// PURPOSE:
// CPU implementation of 16-bit octahedral normal encoding (`encodeNormal`) and
// decoding (`decodeNormal`), bit-for-bit aligned with `shaders/common/normals.slang`.
//
// KEY MATH STEPS:
//   - `encodeNormal`:
//       1. Project onto octahedron: `(x, y) = (nx, ny) / (|nx| + |ny| + |nz|)`.
//       2. If `nz < 0` (lower hemisphere), reflect across the 4 diamond edges:
//          `foldedX = (1 - |y|) * signNotZero(x)`, `foldedY = (1 - |x|) * signNotZero(y)`.
//       3. Map `[-1, 1] -> [0, 255]` (`toByte`) and pack into `uint16_t`: `x | (y << 8)`.
//   - `decodeNormal`: Unpacks bytes back to `[-1, 1]`, reconstructs `z = 1 - |x| - |y|`,
//     unfolds if `z < 0`, and normalizes back onto the unit sphere.
// ============================================================================

#include "thesis/voxel/OctNormal.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace thesis::voxel {
namespace {

float signNotZero(float value)
{
    return value >= 0.0f ? 1.0f : -1.0f;
}

std::uint16_t toByte(float value) // [-1, 1] -> [0, 255]
{
    return static_cast<std::uint16_t>(std::lround(std::clamp(value * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f));
}

float fromByte(std::uint16_t value) // [0, 255] -> [-1, 1]
{
    return static_cast<float>(value) / 255.0f * 2.0f - 1.0f;
}

} // namespace

std::uint16_t encodeNormal(const glm::vec3& normal)
{
    const float sum = std::abs(normal.x) + std::abs(normal.y) + std::abs(normal.z);
    if (sum == 0.0f) {
        return encodeNormal({0.0f, 0.0f, 1.0f});
    }
    float x = normal.x / sum;
    float y = normal.y / sum;
    if (normal.z < 0.0f) { // fold the lower half of the octahedron outwards
        const float foldedX = (1.0f - std::abs(y)) * signNotZero(x);
        const float foldedY = (1.0f - std::abs(x)) * signNotZero(y);
        x = foldedX;
        y = foldedY;
    }
    return static_cast<std::uint16_t>(toByte(x) | (toByte(y) << 8));
}

glm::vec3 decodeNormal(std::uint16_t packed)
{
    float x = fromByte(packed & 0xFFu);
    float y = fromByte(static_cast<std::uint16_t>(packed >> 8));
    const float z = 1.0f - std::abs(x) - std::abs(y);
    const float fold = std::max(-z, 0.0f);
    x += x >= 0.0f ? -fold : fold;
    y += y >= 0.0f ? -fold : fold;
    return glm::normalize(glm::vec3(x, y, z));
}

} // namespace thesis::voxel
