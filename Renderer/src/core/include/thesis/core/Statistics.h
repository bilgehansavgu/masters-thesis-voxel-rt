#pragma once

// Side: CPU

#include <cstddef>
#include <cstdint>
#include <span>

namespace thesis::core {

struct Summary {
    std::size_t count = 0;
    double median = 0.0;
    double mean = 0.0;
    double min = 0.0;
    double max = 0.0;
    double standardDeviation = 0.0; // sample standard deviation (n - 1)
};

// Median of `values`; 0 for an empty span. For an even count, the mean of the middle two.
[[nodiscard]] double median(std::span<const double> values);

[[nodiscard]] Summary summarize(std::span<const double> values);

// The units derived from a measurement. Every table, results file and window panel computes them
// here, so a unit means the same thing wherever it is shown.

// Millions of rays traced per second: `rayCount` rays in `traceMs` milliseconds. 0 if no time was
// measured.
[[nodiscard]] double megaRaysPerSecond(std::uint64_t rayCount, double traceMs);

// Bits of GPU memory for each filled voxel: `bytes` x 8 / `voxelCount`. 0 for a model without voxels.
[[nodiscard]] double bitsPerVoxel(std::uint64_t bytes, std::uint64_t voxelCount);

} // namespace thesis::core
