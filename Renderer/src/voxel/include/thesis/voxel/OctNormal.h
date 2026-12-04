#pragma once

// Side: CPU

// ============================================================================
// READING ORDER: FILE 7A (read with OctNormal.cpp as 7B and normals.slang as 7C)
// ============================================================================
// PURPOSE:
// Compresses a 3D unit surface normal (`glm::vec3`, 12 bytes = 96 bits) into a
// single 16-bit integer (`std::uint16_t`, 2 bytes = 16 bits) — a **6x memory
// savings** with under ~1 degree of angular error!
//
// HOW OCTAHEDRAL MAPPING WORKS:
// 1. Project the unit sphere onto the unit octahedron (`|x| + |y| + |z| = 1`)
//    by dividing `(x, y, z)` by its L1 norm `|x| + |y| + |z|`.
// 2. The upper hemisphere (`z >= 0`) sits inside the diamond `|x| + |y| <= 1`
//    inside the 2D square `[-1, 1]^2`.
// 3. The lower hemisphere (`z < 0`) is unfolded across the 4 diagonal edges of
//    the diamond into the 4 empty corner triangles of `[-1, 1]^2`!
// 4. Quantize the resulting 2D square coordinates `(x, y) in [-1, 1]^2` into
//    two 8-bit unsigned integers (`0..255`) packed into `uint16_t`.
// ============================================================================

#include <glm/vec3.hpp>

#include <cstdint>

namespace thesis::voxel {

// A unit vector packed into 16 bits with the octahedral mapping: the sphere is projected onto
// an octahedron, the octahedron is unfolded into a square, and each of the two square
// coordinates is stored in 8 bits. The largest error is about one degree.
[[nodiscard]] std::uint16_t encodeNormal(const glm::vec3& normal);
[[nodiscard]] glm::vec3 decodeNormal(std::uint16_t packed);

} // namespace thesis::voxel
