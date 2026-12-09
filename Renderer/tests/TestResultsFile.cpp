// Reading results files back (metrics::ResultsFile.h): the numbers and the case of a benchmark
// result, the files of a folder that are no benchmark result, and the points of a chart of a
// sweep, with its gaps and its conflicts.

#include "thesis/metrics/ResultsFile.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using thesis::metrics::BenchmarkResult;
using thesis::metrics::computePareto;
using thesis::metrics::fixedSettings;
using thesis::metrics::kBenchmarkSchema;
using thesis::metrics::makeCategorySweep;
using thesis::metrics::makeSweep;
using thesis::metrics::readBenchmarkResult;
using thesis::metrics::readResultsFolder;
using thesis::metrics::ResultNumber;
using thesis::metrics::varyingSettings;

namespace {

// An empty folder of its own for one test.
std::filesystem::path emptyFolder(const char* name)
{
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "thesis_tests" / name;
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    return folder;
}

void writeJson(const std::filesystem::path& file, const nlohmann::json& json)
{
    std::ofstream(file) << json.dump(1);
}

// A results file with the fields of app/Benchmark.cpp that the reader reads.
nlohmann::json benchmarkFile(const std::string& tracer, const std::string& encoding, int brickSize,
                             std::vector<double> repeatMedians, double medianMs)
{
    nlohmann::json run;
    run["schema"] = kBenchmarkSchema;
    run["tracer"] = tracer;
    run["build"] = {{"git_commit", "17670883a4d0474d7512cab16d48dd26d01a8353"}, {"git_dirty", true}};
    run["device"] = {{"name", "NVIDIA GeForce RTX 4070 Laptop GPU"}};
    run["scene"] = {{"name", "lucy-8192"}, {"encoding", encoding}, {"brick_size", brickSize}};
    // No "ray_order": a file from before the ray orders.
    run["config"] = {
        {"camera_path", "orbit, 360 degrees per repeat"},
        {"camera_start", {{"distance_factor", 0.3500000059604645}, {"yaw_degrees", 35.0}, {"pitch_degrees", 30.0}}},
        {"width", 1920},
        {"height", 1080}};
    nlohmann::json summary;
    summary["trace_ms"] = {{"median_of_repeat_medians", medianMs}, {"repeat_medians", repeatMedians}};
    return {{"run", run}, {"summary", summary}, {"frames", nlohmann::json::array()}};
}

void writeResult(const std::filesystem::path& folder, const std::string& tracer, const std::string& encoding,
                 int brickSize, double medianMs)
{
    writeJson(folder / (encoding + "_b" + std::to_string(brickSize) + "_" + tracer + ".json"),
              benchmarkFile(tracer, encoding, brickSize, {medianMs, medianMs}, medianMs));
}

} // namespace

TEST_CASE("A results file gives its trace time and its case", "[metrics]")
{
    const std::filesystem::path folder = emptyFolder("results_one");
    writeJson(folder / "run.json", benchmarkFile("tracer_a", "encoding_a", 32, {1.02, 0.99, 1.10}, 1.015));

    const auto result = readBenchmarkResult(folder / "run.json");
    REQUIRE(result);
    CHECK(result->tracer == "tracer_a");
    CHECK(result->traceMs == Catch::Approx(1.015));
    CHECK(result->fastestRepeatMs == Catch::Approx(0.99));
    CHECK(result->slowestRepeatMs == Catch::Approx(1.10));
    CHECK(result->setting("brick size").value == "32");
    CHECK(result->setting("brick size").number == 32.0);
    CHECK(result->setting("camera distance").value == "0.35");
    CHECK(result->setting("ray order").value == "rows");
    CHECK(result->setting("image").value == "1920 x 1080");
    CHECK(result->setting("commit").value == "1767088 dirty");
    CHECK_FALSE(result->setting("model").number);
    CHECK_THROWS_AS(result->setting("no such setting"), std::logic_error);
    // A file without --leaf-size (or from before the leaves): one primitive per brick, no number.
    CHECK(result->setting("leaf size").value == "whole brick");
    CHECK_FALSE(result->setting("leaf size").number);

    nlohmann::json withLeaves = benchmarkFile("tracer_a", "encoding_a", 32, {1.0}, 1.0);
    withLeaves["run"]["scene"]["leaf_size"] = 8;
    writeJson(folder / "leaves.json", withLeaves);
    CHECK(readBenchmarkResult(folder / "leaves.json")->setting("leaf size").number == 8.0);
}

TEST_CASE("A results folder tells results from other JSON files", "[metrics]")
{
    const std::filesystem::path folder = emptyFolder("results_folder");
    writeResult(folder, "tracer_a", "encoding_a", 32, 1.0);
    writeResult(folder, "tracer_c", "encoding_a", 32, 0.45);
    writeJson(folder / "plan.json", {{"name", "a plan"}, {"models", nlohmann::json::array()}});
    writeJson(folder / "model_report.json", {{"model", "lucy-8192"}, {"encodings", nlohmann::json::array()}});
    std::filesystem::create_directories(folder / "rejected");
    writeResult(folder / "rejected", "tracer_a", "encoding_a", 32, 9.0);

    const auto contents = readResultsFolder(folder);
    CHECK(contents.results.size() == 2);
    CHECK(contents.otherFiles.size() == 2);

    // A benchmark result without its numbers is an error that names the file, not a file to skip.
    nlohmann::json broken = benchmarkFile("tracer_a", "encoding_a", 16, {1.0}, 1.0);
    broken.erase("summary");
    writeJson(folder / "broken.json", broken);
    CHECK_THROWS_WITH(readResultsFolder(folder), Catch::Matchers::ContainsSubstring("broken.json"));
    CHECK_THROWS_AS(readResultsFolder(folder / "missing"), std::runtime_error);
}

TEST_CASE("A sweep has one line per tracer, a gap for a missing result and no conflicting point", "[metrics]")
{
    const std::filesystem::path folder = emptyFolder("results_sweep");
    for (int brick : {8, 16, 32}) {
        writeResult(folder, "tracer_a", "encoding_a", brick, 1.0 + brick / 100.0);
        writeResult(folder, "tracer_a", "encoding_b", brick, 2.0);
        writeResult(folder, "tracer_c", "encoding_a", brick, 0.45);
    }
    writeResult(folder, "tracer_b", "encoding_a", 16, 1.5); // not measured at 8 and 32
    // A second file for tracer_c at 16: the chart cannot know which one is right.
    writeJson(folder / "again_tracer_c.json", benchmarkFile("tracer_c", "encoding_a", 16, {0.5}, 0.5));
    const std::vector<BenchmarkResult> results = readResultsFolder(folder).results;

    const auto varying = varyingSettings(results);
    REQUIRE(varying.size() == 2);
    CHECK(varying[0].name == "encoding");
    CHECK_FALSE(varying[0].numeric);
    CHECK(varying[1].name == "brick size");
    CHECK(varying[1].numeric);
    CHECK(varying[1].values == std::vector<std::string>{"8", "16", "32"}); // by number, not by text

    const auto sweep = makeSweep(results, {"brick size", {{"encoding", "encoding_a"}}, {}, ""});
    CHECK(sweep.x == std::vector<double>{8.0, 16.0, 32.0});
    REQUIRE(sweep.lines.size() == 3);
    for (const auto& line : sweep.lines) {
        REQUIRE(line.points.size() == 3);
        if (line.tracer == "tracer_a") {
            REQUIRE(line.points[0]);
            CHECK(results[*line.points[0]].traceMs == Catch::Approx(1.08));
            CHECK(results[*line.points[0]].setting("encoding").value == "encoding_a");
        } else if (line.tracer == "tracer_b") {
            CHECK_FALSE(line.points[0]);
            CHECK(line.points[1]);
            CHECK_FALSE(line.points[2]);
        } else {
            CHECK(line.tracer == "tracer_c");
            CHECK(line.points[0]);
            CHECK_FALSE(line.points[1]);
            CHECK(line.points[2]);
        }
    }
    REQUIRE(sweep.conflicts.size() == 1);
    CHECK(sweep.conflicts[0].line == "tracer_c");
    CHECK(sweep.conflicts[0].x == 16.0);
    CHECK(sweep.conflicts[0].files.size() == 2);

    // Split instead of held: each encoding gets lines of its own, so no result is hidden.
    const auto split = makeSweep(results, {"brick size", {}, {"encoding"}, "tracer_a"});
    REQUIRE(split.lines.size() == 2);
    CHECK(split.lines[0].label == "tracer_a, encoding encoding_a");
    CHECK(split.lines[1].label == "tracer_a, encoding encoding_b");
    for (const auto& line : split.lines) {
        CHECK(line.tracer == "tracer_a");
        CHECK(std::ranges::all_of(line.points, [](const auto& point) { return point.has_value(); }));
    }

    // The chart must hold or split every other varying setting, and its axis must be a number.
    CHECK_THROWS_AS(makeSweep(results, {"brick size", {}, {}, ""}), std::logic_error);
    CHECK_THROWS_AS(makeSweep(results, {"encoding", {{"brick size", "8"}}, {}, ""}), std::logic_error);
    CHECK_THROWS_AS(makeSweep(results, {"model", {{"encoding", "encoding_a"}}, {}, ""}), std::logic_error);
}

TEST_CASE("A results file gives its costs, and a set of results its fixed conditions", "[metrics]")
{
    const std::filesystem::path folder = emptyFolder("results_costs");
    nlohmann::json file = benchmarkFile("tracer_a", "encoding_a", 32, {1.0}, 1.0);
    file["run"]["prepare"] = {{"memory_bytes", 2 * 1048576}, {"cpu_ms", 1.5}, {"gpu_ms", 0.5}};
    file["run"]["scene"]["memory"] = {{"total_bytes", 10 * 1048576}, {"bits_per_voxel", 40.0}};
    file["run"]["bits_per_voxel"] = {{"scene", 40.0}, {"structure", 8.0}, {"total", 48.0}};
    file["summary"]["mrays_per_second"] = 2073.6;
    file["summary"]["ray_work"]["mean_per_ray_with_hit"] = {{"primitive_tests", 1.8}, {"cells", 4.3}};
    writeJson(folder / "costs.json", file);
    writeResult(folder, "tracer_b", "encoding_a", 16, 1.0); // no costs: a file of an older version

    const std::vector<BenchmarkResult> results = readResultsFolder(folder).results;
    REQUIRE(results.size() == 2);
    const BenchmarkResult& costs = results[0];
    CHECK(costs.number(ResultNumber::TraceMs) == 1.0);
    CHECK(costs.number(ResultNumber::StructureMiB) == 2.0);
    CHECK(costs.number(ResultNumber::SceneMiB) == 10.0);
    CHECK(costs.number(ResultNumber::MemoryMiB) == 12.0);
    CHECK(costs.number(ResultNumber::BuildMs) == 2.0);
    CHECK(costs.number(ResultNumber::PrimitiveTestsPerHit) == 1.8);
    CHECK(costs.number(ResultNumber::CellsPerHit) == 4.3);
    CHECK(costs.number(ResultNumber::MraysPerSecond) == 2073.6);
    CHECK(costs.number(ResultNumber::BitsPerVoxel) == 40.0);
    CHECK(costs.number(ResultNumber::StructureBitsPerVoxel) == 8.0);
    CHECK(costs.number(ResultNumber::TotalBitsPerVoxel) == 48.0);

    // A file of an older version: the numbers it has, and none of those it never wrote.
    CHECK_FALSE(results[1].number(ResultNumber::MemoryMiB));
    CHECK_FALSE(results[1].number(ResultNumber::StructureBitsPerVoxel));
    CHECK_FALSE(results[1].number(ResultNumber::TotalBitsPerVoxel));
    CHECK(results[1].number(ResultNumber::TraceMs) == 1.0);

    // Every number has a key for plan files and a label for an axis.
    for (const auto& info : thesis::metrics::resultNumbers())
        CHECK(thesis::metrics::resultNumberOf(info.key) == info.number);

    // The same model and encoding everywhere, two brick sizes: the brick size is no condition.
    const auto fixed = fixedSettings(results);
    const auto has = [&](const char* name) {
        return std::ranges::any_of(fixed, [&](const auto& setting) { return setting.name == name; });
    };
    CHECK(has("model"));
    CHECK(has("encoding"));
    CHECK_FALSE(has("brick size"));
}

TEST_CASE("Extended metrics, categorical sweeps, and Pareto frontiers", "[metrics]")
{
    const std::filesystem::path folder = emptyFolder("results_pareto");
    const auto writeRich = [&](const std::string& name, const std::string& tracer, const std::string& encoding,
                               int brick, double traceMs, double structMiB, double sceneMiB, double bpv,
                               double warpCells) {
        nlohmann::json file = benchmarkFile(tracer, encoding, brick, {traceMs}, traceMs);
        file["run"]["prepare"] = {{"memory_bytes", structMiB * 1048576.0}, {"cpu_ms", 1.0}, {"gpu_ms", 2.0}};
        file["run"]["scene"]["memory"] = {{"total_bytes", sceneMiB * 1048576.0}, {"bits_per_voxel", bpv}};
        file["summary"]["mrays_per_second"] = 2073.6 / traceMs;
        file["summary"]["trace_ms"]["spread_between_repeats_percent"] = 0.8;
        file["summary"]["ray_work"] = {
            {"mean_per_ray_with_hit",
             {{"primitive_tests", 2.0},
              {"cells", 5.0},
              {"structure_steps", 12.0},
              {"runs", 0.5},
              {"mipmap_skips", 1.5}}},
            {"percentiles_of_rays_with_work", {{"cells", {{"p99", 24.0}}}}},
            {"warp_use", {{"cells", warpCells}, {"primitive_tests", 0.4}}},
        };
        writeJson(folder / (name + ".json"), file);
    };

    // Frontier points in (MemoryMiB, TraceMs):
    //   fast_big:   100 MiB, 1.0 ms (frontier: fastest)
    //   mid_ok:      60 MiB, 1.5 ms (frontier: balanced)
    //   dominated:   80 MiB, 2.0 ms (dominated by mid_ok on both axes)
    //   tiny_slow:   30 MiB, 3.0 ms (frontier: smallest)
    writeRich("fast_big", "tracer_a", "enc_a", 8, 1.0, 20.0, 80.0, 62.0, 0.35);
    writeRich("mid_ok", "tracer_a", "enc_b", 16, 1.5, 10.0, 50.0, 48.0, 0.45);
    writeRich("dominated", "tracer_b", "enc_a", 16, 2.0, 20.0, 60.0, 55.0, 0.20);
    writeRich("tiny_slow", "tracer_b", "enc_b", 32, 3.0, 5.0, 25.0, 32.0, 0.55);

    const std::vector<BenchmarkResult> results = readResultsFolder(folder).results;
    REQUIRE(results.size() == 4);

    // Verify all newly extracted numbers on one file.
    const auto fastIt = std::ranges::find_if(results, [](const auto& r) { return r.traceMs == Catch::Approx(1.0); });
    REQUIRE(fastIt != results.end());
    CHECK(fastIt->number(ResultNumber::MraysPerSecond) == Catch::Approx(2073.6));
    CHECK(fastIt->number(ResultNumber::BitsPerVoxel) == Catch::Approx(62.0));
    CHECK(fastIt->number(ResultNumber::StructureStepsPerHit) == Catch::Approx(12.0));
    CHECK(fastIt->number(ResultNumber::RunsPerHit) == Catch::Approx(0.5));
    CHECK(fastIt->number(ResultNumber::MipmapSkipsPerHit) == Catch::Approx(1.5));
    CHECK(fastIt->number(ResultNumber::CellsP99) == Catch::Approx(24.0));
    CHECK(fastIt->number(ResultNumber::WarpUseCellsPercent) == Catch::Approx(35.0));
    CHECK(fastIt->number(ResultNumber::WarpUsePrimitivesPercent) == Catch::Approx(40.0));
    CHECK(fastIt->number(ResultNumber::SpreadPercent) == Catch::Approx(0.8));

    // Lower-is-better on both axes: MemoryMiB vs TraceMs.
    const auto pareto = computePareto(results, ResultNumber::MemoryMiB, ResultNumber::TraceMs);
    REQUIRE(pareto.size() == 4);
    // Ordered by ascending X (30, 60, 80, 100).
    CHECK(pareto[0].x == Catch::Approx(30.0));
    CHECK(pareto[0].onFrontier);
    CHECK(pareto[1].x == Catch::Approx(60.0));
    CHECK(pareto[1].onFrontier);
    CHECK(pareto[2].x == Catch::Approx(80.0));
    CHECK_FALSE(pareto[2].onFrontier); // dominated by (60, 1.5)
    CHECK(pareto[3].x == Catch::Approx(100.0));
    CHECK(pareto[3].onFrontier);

    // Mixed direction: lower MemoryMiB vs higher MraysPerSecond (same non-dominated set!).
    const auto mixed = computePareto(results, ResultNumber::MemoryMiB, ResultNumber::MraysPerSecond);
    REQUIRE(mixed.size() == 4);
    CHECK(mixed[0].onFrontier);
    CHECK(mixed[1].onFrontier);
    CHECK_FALSE(mixed[2].onFrontier);
    CHECK(mixed[3].onFrontier);

    // Categorical sweep over non-numeric "encoding" setting.
    const auto cat = makeCategorySweep(results, {"encoding", {{"brick size", "16"}}, {}, ""});
    CHECK(cat.categories == std::vector<std::string>{"enc_a", "enc_b"});
    CHECK(cat.series.size() == 2);

    // Workload settings vs design choices.
    CHECK(thesis::metrics::isWorkloadSetting("model"));
    CHECK(thesis::metrics::isWorkloadSetting("camera distance"));
    CHECK(thesis::metrics::isWorkloadSetting("image"));
    CHECK(thesis::metrics::isWorkloadSetting("GPU"));
    CHECK_FALSE(thesis::metrics::isWorkloadSetting("encoding"));
    CHECK_FALSE(thesis::metrics::isWorkloadSetting("brick size"));
    CHECK_FALSE(thesis::metrics::isWorkloadSetting("leaf size"));
    CHECK_FALSE(thesis::metrics::isWorkloadSetting("ray order"));
}

TEST_CASE("Pareto frontier keeps points whose repeat-median intervals overlap", "[metrics]")
{
    const std::filesystem::path folder = emptyFolder("results_pareto_spread");
    const auto writePoint = [&](const std::string& name, const std::string& tracer, double memMiB,
                                std::vector<double> repeats, double medianMs) {
        nlohmann::json file = benchmarkFile(tracer, "enc_a", 16, std::move(repeats), medianMs);
        file["run"]["prepare"] = {{"memory_bytes", 0.0}, {"cpu_ms", 0.0}, {"gpu_ms", 0.0}};
        file["run"]["scene"]["memory"] = {{"total_bytes", memMiB * 1048576.0}};
        writeJson(folder / (name + ".json"), file);
    };

    // At identical 50 MiB: A [0.98, 1.04] and B [1.00, 1.06] overlap -> neither provably dominates.
    // C [1.10, 1.15] is strictly slower than both -> dominated.
    writePoint("a", "tracer_a", 50.0, {0.98, 1.01, 1.04}, 1.01);
    writePoint("b", "tracer_b", 50.0, {1.00, 1.03, 1.06}, 1.03);
    writePoint("c", "tracer_c", 50.0, {1.10, 1.12, 1.15}, 1.12);

    const std::vector<BenchmarkResult> results = readResultsFolder(folder).results;
    const auto pareto = computePareto(results, ResultNumber::MemoryMiB, ResultNumber::TraceMs);
    REQUIRE(pareto.size() == 3);
    for (const auto& p : pareto) {
        const std::string& tracer = results[p.resultIndex].tracer;
        if (tracer == "tracer_a" || tracer == "tracer_b")
            CHECK(p.onFrontier);
        else
            CHECK_FALSE(p.onFrontier);
    }
}
