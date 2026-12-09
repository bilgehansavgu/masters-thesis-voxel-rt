#include "thesis/metrics/Preflight.h"

#include <algorithm>
#include <string>

namespace thesis::metrics {
namespace {

PreflightCheck checkCleanBuild(const nlohmann::json& build)
{
    const std::string commit = build.value("git_commit", std::string("unversioned"));
    if (commit == "unversioned") {
        return {"clean build", false, "the build recorded no git commit"};
    }
    const std::string shortCommit = commit.substr(0, 10);
    if (build.value("git_dirty", true)) {
        return {"clean build", false,
                "built from " + shortCommit + " with uncommitted changes in the renderer: commit them and build again"};
    }
    return {"clean build", true, "built from " + shortCommit + ", no uncommitted changes"};
}

PreflightCheck checkReleaseBuild(const nlohmann::json& build)
{
    const std::string configuration = build.value("configuration", std::string("unknown"));
    return {"release build", configuration == "Release", "configuration " + configuration};
}

PreflightCheck checkValidation(bool validation)
{
    return {"validation off", !validation, validation ? "the validation layer is on" : "the validation layer is off"};
}

PreflightCheck checkCharger(const nlohmann::json& system)
{
    const nlohmann::json* charger = nullptr;
    if (system.contains("power") && system["power"].contains("on_charger")) {
        charger = &system["power"]["on_charger"];
    }
    if (charger == nullptr || !charger->is_boolean()) {
        return {"on charger", false, "the power source cannot be read"};
    }
    return {"on charger", charger->get<bool>(),
            charger->get<bool>() ? "on charger" : "on battery: plug in the charger"};
}

PreflightCheck checkOtherGpuPrograms(const std::optional<std::vector<GpuProcess>>& processes, std::uint32_t ownId)
{
    if (!processes) {
        return {"no other GPU program", false, "the list of programs on the GPU cannot be read (NVML)"};
    }
    std::string others;
    for (const GpuProcess& process : *processes) {
        if (process.processId == ownId) {
            continue;
        }
        others += (others.empty() ? "" : ", ") +
                  (process.name.empty() ? std::string("unnamed program") : process.name) + " (process " +
                  std::to_string(process.processId) + ")";
    }
    if (!others.empty()) {
        return {"no other GPU program", false, "also on the GPU: " + others + ". Close them"};
    }
    return {"no other GPU program", true, "only this program is on the GPU"};
}

} // namespace

bool Preflight::passed() const
{
    return std::all_of(checks.begin(), checks.end(), [](const PreflightCheck& check) { return check.passed; });
}

std::string Preflight::failures() const
{
    std::string text;
    for (const PreflightCheck& check : checks) {
        if (!check.passed) {
            text += check.name + ": " + check.detail + "\n";
        }
    }
    return text;
}

nlohmann::json Preflight::toJson() const
{
    nlohmann::json list = nlohmann::json::array();
    for (const PreflightCheck& check : checks) {
        list.push_back({{"name", check.name}, {"passed", check.passed}, {"detail", check.detail}});
    }
    return {{"passed", passed()}, {"ignored", ignored}, {"checks", list}};
}

Preflight evaluatePreflight(const PreflightInput& input)
{
    Preflight preflight;
    preflight.checks = {checkCleanBuild(input.build), checkReleaseBuild(input.build), checkValidation(input.validation),
                        checkCharger(input.system), checkOtherGpuPrograms(input.gpuProcesses, input.ownProcessId)};
    return preflight;
}

PreflightInput capturePreflightInput(bool validation)
{
    PreflightInput input;
    input.build = buildInfo();
    input.system = captureSystemState();
    input.gpuProcesses = gpuProcesses();
    input.ownProcessId = currentProcessId();
    input.validation = validation;
    return input;
}

} // namespace thesis::metrics
