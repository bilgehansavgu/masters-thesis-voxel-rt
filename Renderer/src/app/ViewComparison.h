#pragma once

// Side: CPU

#include "thesis/core/Camera.h"
#include "thesis/core/HitComparison.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace thesis::app {

// The result of "Compare this view": both runs at one camera pose (compareView in Benchmark.h).
struct ViewMeasurement {
    std::string tracer, encoding;
    std::filesystem::path file;
    double medianMs = 0.0;
    double megaRaysPerSecond = 0.0; // the rays of one frame / medianMs
    double spreadPercent = 0.0;
    double cellsPerRay = 0.0;
    double skipsPerRay = 0.0;
    double primitiveTestsPerHit = 0.0;
    double cellsPerHit = 0.0;
    std::optional<double> warpUseCells;
    std::optional<double> structureStepsPerHit;
    double hitRatePercent = 0.0;
    bool settled = false;
    std::uint64_t sceneBytes = 0;
    std::uint64_t structureBytes = 0;
    std::uint64_t voxelCount = 0; // 0: the scene has no voxels
};
struct ViewComparison {
    core::OrbitCamera camera;
    std::vector<ViewMeasurement> rows;
    // The second run's hits against the first run's, with the rule of the agreement test:
    // a last-bit difference in the distance is not a disagreement.
    core::HitComparison hits;
};

} // namespace thesis::app
