#pragma once

// Side: CPU

#include "thesis/metrics/SystemInfo.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace thesis::metrics {

// One condition that a measurement for the thesis needs, and what was found.
struct PreflightCheck {
    std::string name; // what is checked, such as "on charger"
    bool passed = false;
    std::string detail; // what was found, in words
};

// The conditions checked before a benchmark. Thesis numbers come only from runs that pass all of
// them; the results file records the checks either way.
struct Preflight {
    std::vector<PreflightCheck> checks;
    bool ignored = false; // the benchmark ran although a check failed (--ignore-preflight)

    [[nodiscard]] bool passed() const;
    // One line for each failed check: "<name>: <detail>".
    [[nodiscard]] std::string failures() const;
    [[nodiscard]] nlohmann::json toJson() const;
};

// What the checks read. Kept apart from the capture, so a test can hand in any state.
struct PreflightInput {
    nlohmann::json build;                                // buildInfo()
    nlohmann::json system;                               // captureSystemState()
    std::optional<std::vector<GpuProcess>> gpuProcesses; // gpuProcesses(); nullopt: cannot be read
    std::uint32_t ownProcessId = 0;                      // left out of the GPU process check
    bool validation = false;                             // the Vulkan validation layer is on
};

// The checks:
//   clean build:          built from a commit with no change to the renderer's files, so the git
//                         commit in the results file names the exact code (and the program cannot
//                         be older than the code it names: the commit is written at build time)
//   release build:        timings come from the Release configuration
//   validation off:       the validation layer slows the GPU work down
//   on charger:           on battery the laptop GPU runs at a lower power limit
//   no other GPU program: another program on the GPU takes GPU time and changes the clock
// A condition that cannot be read fails: a number for the thesis needs every condition known.
[[nodiscard]] Preflight evaluatePreflight(const PreflightInput& input);

// The state of this program and this computer now.
[[nodiscard]] PreflightInput capturePreflightInput(bool validation);

} // namespace thesis::metrics
