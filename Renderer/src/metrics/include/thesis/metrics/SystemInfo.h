#pragma once

// Side: CPU

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace thesis::metrics {

// One program that has the GPU open, as the driver reports it.
struct GpuProcess {
    std::uint32_t processId = 0;
    std::string name; // the program file name; empty when Windows does not tell it
};

// Live GPU health snapshot for the window (NVIDIA via NVML; available == false otherwise).
struct GpuTelemetry {
    bool available = false;
    std::optional<std::uint32_t> graphicsClockMhz;
    std::optional<std::uint32_t> memoryClockMhz;
    std::optional<std::uint32_t> temperatureC;
    std::optional<double> powerDrawW;
    std::optional<double> powerLimitW;
    std::string performanceState;
};

// Conditions that change benchmark numbers on a laptop, captured at one moment:
//   power:  on charger or battery, Windows power plan and power mode
//   gpu:    clocks, temperature, power draw and power limit, performance state (NVIDIA, via NVML)
// Fields that cannot be read are reported as unavailable rather than guessed.
[[nodiscard]] nlohmann::json captureSystemState();

// The "gpu" part of captureSystemState() alone: cheap enough to record after each repeat.
[[nodiscard]] nlohmann::json captureGpuState();

// Typed live GPU telemetry for the window's status display. Cheap enough to poll once per second.
[[nodiscard]] GpuTelemetry captureGpuTelemetry();

// The GPU's current graphics clock, if it can be read (NVIDIA only). Cheap enough to poll.
[[nodiscard]] std::optional<std::uint32_t> currentGraphicsClockMhz();

// Every program that has the GPU open for graphics or compute work, this one included (NVIDIA
// only, via NVML). nullopt: the list cannot be read.
[[nodiscard]] std::optional<std::vector<GpuProcess>> gpuProcesses();

// The process id of this program.
[[nodiscard]] std::uint32_t currentProcessId();

// Which code produced a result: git commit (captured at build time), configuration, compiler.
[[nodiscard]] nlohmann::json buildInfo();

} // namespace thesis::metrics
