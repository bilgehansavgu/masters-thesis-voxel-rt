// The preflight before a benchmark (metrics::Preflight.h): which states pass, which fail and what
// the failure says, and that the GPU process list of the driver is read with the right layout.

#include "GpuTestHelpers.h"

#include "thesis/gpu/Context.h"
#include "thesis/metrics/Preflight.h"
#include "thesis/metrics/SystemInfo.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <string>

using Catch::Matchers::ContainsSubstring;
using thesis::metrics::evaluatePreflight;
using thesis::metrics::GpuProcess;
using thesis::metrics::Preflight;
using thesis::metrics::PreflightInput;

namespace {

constexpr std::uint32_t kOwnId = 4242;

// A state that passes every check.
PreflightInput cleanState()
{
    PreflightInput input;
    input.build = {{"git_commit", "0123456789abcdef"}, {"git_dirty", false}, {"configuration", "Release"}};
    input.system = {{"power", {{"on_charger", true}}}};
    input.gpuProcesses = std::vector<GpuProcess>{{kOwnId, "thesis_renderer.exe"}};
    input.ownProcessId = kOwnId;
    input.validation = false;
    return input;
}

bool failedOnly(const Preflight& preflight, const std::string& name)
{
    return std::all_of(preflight.checks.begin(), preflight.checks.end(),
                       [&](const auto& check) { return check.passed == (check.name != name); });
}

} // namespace

TEST_CASE("Preflight passes a clean state", "[preflight]")
{
    const Preflight preflight = evaluatePreflight(cleanState());
    CHECK(preflight.passed());
    CHECK(preflight.failures().empty());
    CHECK(preflight.checks.size() == 5);
    CHECK(preflight.toJson()["passed"] == true);
}

TEST_CASE("Preflight fails each condition on its own", "[preflight]")
{
    PreflightInput input = cleanState();
    std::string failed;

    SECTION("uncommitted changes")
    {
        input.build["git_dirty"] = true;
        failed = "clean build";
    }
    SECTION("no git commit")
    {
        input.build["git_commit"] = "unversioned";
        failed = "clean build";
    }
    SECTION("debug build")
    {
        input.build["configuration"] = "Debug";
        failed = "release build";
    }
    SECTION("validation on")
    {
        input.validation = true;
        failed = "validation off";
    }
    SECTION("on battery")
    {
        input.system["power"]["on_charger"] = false;
        failed = "on charger";
    }
    SECTION("power source unknown")
    {
        input.system = nlohmann::json::object();
        failed = "on charger";
    }
    SECTION("process list unknown")
    {
        input.gpuProcesses.reset();
        failed = "no other GPU program";
    }
    SECTION("another program on the GPU")
    {
        input.gpuProcesses->push_back({77, "UnrealEditor.exe"});
        failed = "no other GPU program";
    }

    const Preflight preflight = evaluatePreflight(input);
    CHECK_FALSE(preflight.passed());
    CHECK(failedOnly(preflight, failed));
    CHECK_THAT(preflight.failures(), ContainsSubstring(failed + ": "));
}

TEST_CASE("Preflight names the other GPU programs", "[preflight]")
{
    PreflightInput input = cleanState();
    input.gpuProcesses->push_back({77, "UnrealEditor.exe"});
    input.gpuProcesses->push_back({78, ""});
    const std::string failures = evaluatePreflight(input).failures();
    CHECK_THAT(failures, ContainsSubstring("UnrealEditor.exe (process 77)"));
    CHECK_THAT(failures, ContainsSubstring("unnamed program (process 78)"));
    CHECK_THAT(failures, !ContainsSubstring("thesis_renderer.exe"));
}

TEST_CASE("Preflight results file records the checks", "[preflight]")
{
    PreflightInput input = cleanState();
    input.system["power"]["on_charger"] = false;
    Preflight preflight = evaluatePreflight(input);
    preflight.ignored = true;
    const nlohmann::json json = preflight.toJson();
    CHECK(json["passed"] == false);
    CHECK(json["ignored"] == true);
    REQUIRE(json["checks"].size() == 5);
    CHECK(json["checks"][3]["name"] == "on charger");
    CHECK(json["checks"][3]["passed"] == false);
}

// The process list comes from NVML through a struct written by hand (SystemInfo.cpp). With a
// wrong layout the ids come out wrong, so this program, which has the GPU open, would be missing.
TEST_CASE("GPU process list contains this program", "[preflight][gpu]")
{
    const thesis::gpu::Context context(thesis::tests::testContextOptions("preflight test"));
    const auto processes = thesis::metrics::gpuProcesses();
    if (!processes) {
        SKIP("NVML cannot list the programs on the GPU on this computer");
    }
    const std::uint32_t own = thesis::metrics::currentProcessId();
    const bool listed = std::any_of(processes->begin(), processes->end(),
                                    [&](const GpuProcess& process) { return process.processId == own; });
    CHECK(listed);
}
