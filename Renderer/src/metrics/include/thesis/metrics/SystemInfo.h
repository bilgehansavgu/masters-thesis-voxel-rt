#pragma once

// Side: CPU

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace thesis::metrics {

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

// Which code produced a result: git commit (captured at build time), configuration, compiler.
[[nodiscard]] nlohmann::json buildInfo();

} // namespace thesis::metrics
