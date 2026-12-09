#include "thesis/metrics/ResultsFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <utility>

namespace thesis::metrics {
namespace {

std::string fileText(const std::filesystem::path& file)
{
    return file.generic_string();
}

CaseSetting textSetting(std::string name, std::string value)
{
    return {std::move(name), std::move(value), std::nullopt};
}

// A number of the case, rounded to `decimals` for its text, so that two runs at the same camera
// (whose distance factor differs in the last bits) have the same value.
CaseSetting numberSetting(std::string name, double value, int decimals)
{
    const double scale = std::pow(10.0, decimals);
    const double rounded = std::round(value * scale) / scale;
    return {std::move(name), std::format("{:.{}f}", rounded, decimals), rounded};
}

// --leaf-size as the run was given it. Without it each brick is one primitive: "whole brick", as
// the window names it, which is no number, so a sweep of brick sizes does not count as a sweep of
// leaf sizes too. The field is written since leaves exist; an older file has none and one
// primitive per brick.
CaseSetting leafSetting(const nlohmann::json& scene)
{
    const auto leafSize = scene.value("leaf_size", 0u);
    return leafSize == 0 ? textSetting("leaf size", "whole brick") : numberSetting("leaf size", leafSize, 0);
}

std::vector<CaseSetting> settingsOf(const nlohmann::json& run)
{
    const nlohmann::json& scene = run.at("scene");
    const nlohmann::json& config = run.at("config");
    const nlohmann::json& camera = config.at("camera_start");
    const nlohmann::json& build = run.at("build");
    std::string commit = build.at("git_commit").get<std::string>().substr(0, 7);
    if (build.at("git_dirty").get<bool>())
        commit += " dirty";
    return {
        textSetting("model", scene.at("name").get<std::string>()),
        textSetting("encoding", scene.at("encoding").get<std::string>()),
        numberSetting("brick size", scene.at("brick_size").get<double>(), 0),
        leafSetting(scene),
        // Written since the ray orders exist; an older file traced in rows (as Benchmark.cpp reads it).
        textSetting("ray order", config.value("ray_order", std::string("rows"))),
        textSetting("camera path", config.at("camera_path").get<std::string>()),
        numberSetting("camera distance", camera.at("distance_factor").get<double>(), 2),
        numberSetting("camera yaw", camera.at("yaw_degrees").get<double>(), 1),
        numberSetting("camera pitch", camera.at("pitch_degrees").get<double>(), 1),
        textSetting("image", std::format("{} x {}", config.at("width").get<int>(), config.at("height").get<int>())),
        textSetting("GPU", run.at("device").at("name").get<std::string>()),
        textSetting("commit", std::move(commit)),
    };
}

bool numericLess(const std::string& a, const std::string& b)
{
    return std::stod(a) < std::stod(b);
}

constexpr double kMiB = 1024.0 * 1024.0;

// The number at `path` in `json`, or none if the file has no such field.
std::optional<double> numberAt(const nlohmann::json& json, std::initializer_list<const char*> path)
{
    const nlohmann::json* at = &json;
    for (const char* key : path) {
        if (!at->is_object() || !at->contains(key))
            return std::nullopt;
        at = &(*at)[key];
    }
    return at->is_number() ? std::optional<double>(at->get<double>()) : std::nullopt;
}

void readNumbers(const nlohmann::json& report, BenchmarkResult& result)
{
    const auto set = [&](ResultNumber which, std::optional<double> value) {
        result.numbers[static_cast<std::size_t>(which)] = value;
    };
    const nlohmann::json& run = report.at("run");
    const auto structure = numberAt(run, {"prepare", "memory_bytes"});
    const auto scene = numberAt(run, {"scene", "memory", "total_bytes"});
    const auto bitsPerVoxel = numberAt(run, {"scene", "memory", "bits_per_voxel"});
    const auto cpu = numberAt(run, {"prepare", "cpu_ms"});
    const auto gpu = numberAt(run, {"prepare", "gpu_ms"});
    const auto warpCells = numberAt(report, {"summary", "ray_work", "warp_use", "cells"});
    const auto warpPrims = numberAt(report, {"summary", "ray_work", "warp_use", "primitive_tests"});
    set(ResultNumber::TraceMs, result.traceMs);
    set(ResultNumber::MraysPerSecond, numberAt(report, {"summary", "mrays_per_second"}));
    set(ResultNumber::StructureMiB, structure ? std::optional(*structure / kMiB) : std::nullopt);
    set(ResultNumber::SceneMiB, scene ? std::optional(*scene / kMiB) : std::nullopt);
    set(ResultNumber::MemoryMiB, structure && scene ? std::optional((*structure + *scene) / kMiB) : std::nullopt);
    set(ResultNumber::BitsPerVoxel, bitsPerVoxel);
    // Written since the three kinds of bits per voxel were named; an older file has none of them.
    set(ResultNumber::StructureBitsPerVoxel, numberAt(run, {"bits_per_voxel", "structure"}));
    set(ResultNumber::TotalBitsPerVoxel, numberAt(run, {"bits_per_voxel", "total"}));
    set(ResultNumber::BuildMs, cpu && gpu ? std::optional(*cpu + *gpu) : std::nullopt);
    set(ResultNumber::PrimitiveTestsPerHit,
        numberAt(report, {"summary", "ray_work", "mean_per_ray_with_hit", "primitive_tests"}));
    set(ResultNumber::CellsPerHit, numberAt(report, {"summary", "ray_work", "mean_per_ray_with_hit", "cells"}));
    set(ResultNumber::StructureStepsPerHit,
        numberAt(report, {"summary", "ray_work", "mean_per_ray_with_hit", "structure_steps"}));
    set(ResultNumber::RunsPerHit, numberAt(report, {"summary", "ray_work", "mean_per_ray_with_hit", "runs"}));
    set(ResultNumber::MipmapSkipsPerHit,
        numberAt(report, {"summary", "ray_work", "mean_per_ray_with_hit", "mipmap_skips"}));
    set(ResultNumber::CellsP99,
        numberAt(report, {"summary", "ray_work", "percentiles_of_rays_with_work", "cells", "p99"}));
    set(ResultNumber::WarpUseCellsPercent, warpCells ? std::optional(*warpCells * 100.0) : std::nullopt);
    set(ResultNumber::WarpUsePrimitivesPercent, warpPrims ? std::optional(*warpPrims * 100.0) : std::nullopt);
    set(ResultNumber::SpreadPercent, numberAt(report, {"summary", "trace_ms", "spread_between_repeats_percent"}));
}

constexpr std::array<ResultNumberInfo, kResultNumbers> kNumbers{{
    {ResultNumber::TraceMs, "trace_ms", "trace time (ms)", false, 3},
    {ResultNumber::MraysPerSecond, "mrays_per_second", "throughput (Mrays/s)", true, 1},
    {ResultNumber::MemoryMiB, "memory_mib", "GPU memory, scene + search structure (MiB)", false, 1},
    {ResultNumber::StructureMiB, "structure_mib", "search structure (MiB)", false, 2},
    {ResultNumber::SceneMiB, "scene_mib", "scene (MiB)", false, 1},
    {ResultNumber::BitsPerVoxel, "bits_per_voxel", "scene (bits/voxel)", false, 2},
    {ResultNumber::StructureBitsPerVoxel, "structure_bits_per_voxel", "search structure (bits/voxel)", false, 2},
    {ResultNumber::TotalBitsPerVoxel, "total_bits_per_voxel", "scene + search structure (bits/voxel)", false, 2},
    {ResultNumber::BuildMs, "build_ms", "build of the search structure (ms)", false, 1},
    {ResultNumber::PrimitiveTestsPerHit, "primitive_tests_per_hit", "primitive tests per hit", false, 2},
    {ResultNumber::CellsPerHit, "cells_per_hit", "cells walked per hit", false, 2},
    {ResultNumber::StructureStepsPerHit, "structure_steps_per_hit", "structure steps per hit", false, 2},
    {ResultNumber::RunsPerHit, "runs_per_hit", "runs tested per hit", false, 2},
    {ResultNumber::MipmapSkipsPerHit, "mipmap_skips_per_hit", "mipmap squares skipped per hit", true, 2},
    {ResultNumber::CellsP99, "cells_p99", "cells visited p99", false, 1},
    {ResultNumber::WarpUseCellsPercent, "warp_use_cells_percent", "warp use, cells (%)", true, 1},
    {ResultNumber::WarpUsePrimitivesPercent, "warp_use_primitives_percent", "warp use, primitive tests (%)", true, 1},
    {ResultNumber::SpreadPercent, "spread_percent", "repeat spread (%)", false, 2},
}};

} // namespace

std::span<const ResultNumberInfo> resultNumbers()
{
    return kNumbers;
}

std::optional<ResultNumber> resultNumberOf(std::string_view key)
{
    for (const ResultNumberInfo& info : kNumbers)
        if (key == info.key)
            return info.number;
    return std::nullopt;
}

const CaseSetting& BenchmarkResult::setting(std::string_view name) const
{
    for (const CaseSetting& entry : settings)
        if (entry.name == name)
            return entry;
    throw std::logic_error(std::format("Results file {} has no setting '{}'", fileText(file), name));
}

std::optional<BenchmarkResult> readBenchmarkResult(const std::filesystem::path& file)
{
    std::ifstream input(file);
    if (!input)
        throw std::runtime_error("Cannot open results file " + fileText(file));
    nlohmann::json report;
    try {
        report = nlohmann::json::parse(input);
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(std::format("{} is no JSON: {}", fileText(file), error.what()));
    }
    const auto run = report.is_object() ? report.find("run") : report.end();
    if (run == report.end() || !run->is_object() || run->value("schema", std::string()) != kBenchmarkSchema)
        return std::nullopt;

    try {
        BenchmarkResult result;
        result.file = file;
        result.tracer = run->at("tracer").get<std::string>();
        result.settings = settingsOf(*run);
        const nlohmann::json& trace = report.at("summary").at("trace_ms");
        result.traceMs = trace.at("median_of_repeat_medians").get<double>();
        const auto repeats = trace.at("repeat_medians").get<std::vector<double>>();
        if (repeats.empty())
            throw std::runtime_error("no repeat medians");
        const auto [fastest, slowest] = std::minmax_element(repeats.begin(), repeats.end());
        result.fastestRepeatMs = *fastest;
        result.slowestRepeatMs = *slowest;
        readNumbers(report, result);
        return result;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::format("Results file {}: {}", fileText(file), error.what()));
    }
}

ResultsFolder readResultsFolder(const std::filesystem::path& folder)
{
    if (!std::filesystem::is_directory(folder))
        throw std::runtime_error("No results folder: " + fileText(folder));
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(folder))
        if (entry.is_regular_file() && entry.path().extension() == ".json")
            files.push_back(entry.path());
    std::ranges::sort(files);

    ResultsFolder contents;
    for (const std::filesystem::path& file : files) {
        if (auto result = readBenchmarkResult(file))
            contents.results.push_back(std::move(*result));
        else
            contents.otherFiles.push_back(file);
    }
    return contents;
}

std::vector<VaryingSetting> varyingSettings(std::span<const BenchmarkResult> results)
{
    std::vector<VaryingSetting> varying;
    if (results.empty())
        return varying;
    for (std::size_t index = 0; index < results.front().settings.size(); ++index) {
        VaryingSetting setting{results.front().settings[index].name, {}, true};
        for (const BenchmarkResult& result : results) {
            const CaseSetting& value = result.setting(setting.name);
            if (std::ranges::find(setting.values, value.value) == setting.values.end())
                setting.values.push_back(value.value);
            setting.numeric = setting.numeric && value.number.has_value();
        }
        if (setting.values.size() < 2)
            continue;
        if (setting.numeric)
            std::ranges::sort(setting.values, numericLess);
        else
            std::ranges::sort(setting.values);
        varying.push_back(std::move(setting));
    }
    return varying;
}

std::vector<CaseSetting> fixedSettings(std::span<const BenchmarkResult> results)
{
    std::vector<CaseSetting> fixed;
    if (results.empty())
        return fixed;
    for (const CaseSetting& first : results.front().settings) {
        const bool same = std::ranges::all_of(
            results, [&](const BenchmarkResult& result) { return result.setting(first.name).value == first.value; });
        if (same)
            fixed.push_back(first);
    }
    return fixed;
}

Sweep makeSweep(std::span<const BenchmarkResult> results, const SweepChoice& choice)
{
    bool xFound = false;
    for (const VaryingSetting& setting : varyingSettings(results)) {
        if (setting.name == choice.x) {
            if (!setting.numeric)
                throw std::logic_error(std::format("The chart axis '{}' has values that are no numbers", choice.x));
            xFound = true;
        } else if (!choice.held.contains(setting.name) &&
                   std::ranges::find(choice.split, setting.name) == choice.split.end()) {
            throw std::logic_error(
                std::format("The chart neither holds nor splits the varying setting '{}'", setting.name));
        }
    }
    if (!xFound)
        throw std::logic_error(std::format("'{}' is no setting that varies in these results", choice.x));

    // The results of the chart: the tracer, if one is chosen, and every held setting at its value.
    std::vector<std::size_t> chosen;
    for (std::size_t index = 0; index < results.size(); ++index) {
        const BenchmarkResult& result = results[index];
        const bool matches = (choice.tracer.empty() || result.tracer == choice.tracer) &&
                             std::ranges::all_of(choice.held, [&](const auto& entry) {
                                 return entry.first == choice.x || result.setting(entry.first).value == entry.second;
                             });
        if (matches)
            chosen.push_back(index);
    }

    Sweep sweep;
    for (std::size_t index : chosen) {
        const double x = *results[index].setting(choice.x).number;
        if (std::ranges::find(sweep.x, x) == sweep.x.end())
            sweep.x.push_back(x);
    }
    std::ranges::sort(sweep.x);
    const auto xIndex = [&](double x) {
        return static_cast<std::size_t>(std::ranges::find(sweep.x, x) - sweep.x.begin());
    };

    for (std::size_t index : chosen) {
        const BenchmarkResult& result = results[index];
        std::string label = result.tracer;
        for (const std::string& name : choice.split)
            label += std::format(", {} {}", name, result.setting(name).value);
        auto line = std::ranges::find(sweep.lines, label, &Sweep::Line::label);
        if (line == sweep.lines.end()) {
            sweep.lines.push_back({label, result.tracer, std::vector<std::optional<std::size_t>>(sweep.x.size())});
            line = sweep.lines.end() - 1;
        }
        const double x = *result.setting(choice.x).number;
        std::optional<std::size_t>& point = line->points[xIndex(x)];
        if (!point) {
            point = index;
            continue;
        }
        // A second file for the same point: the point becomes a conflict, with all its files.
        auto conflict = std::ranges::find_if(sweep.conflicts,
                                             [&](const Sweep::Conflict& c) { return c.line == label && c.x == x; });
        if (conflict == sweep.conflicts.end()) {
            sweep.conflicts.push_back({label, x, {results[*point].file}});
            conflict = sweep.conflicts.end() - 1;
        }
        conflict->files.push_back(result.file);
    }
    for (const Sweep::Conflict& conflict : sweep.conflicts)
        std::ranges::find(sweep.lines, conflict.line, &Sweep::Line::label)->points[xIndex(conflict.x)].reset();
    return sweep;
}

CategorySweep makeCategorySweep(std::span<const BenchmarkResult> results, const SweepChoice& choice)
{
    const bool xIsTracer = choice.x == "tracer";
    const std::vector<VaryingSetting> varying = varyingSettings(results);
    const VaryingSetting* xSetting = nullptr;
    for (const VaryingSetting& setting : varying) {
        if (setting.name == choice.x) {
            xSetting = &setting;
        } else if (!choice.held.contains(setting.name) &&
                   std::ranges::find(choice.split, setting.name) == choice.split.end()) {
            throw std::logic_error(
                std::format("The chart neither holds nor splits the varying setting '{}'", setting.name));
        }
    }
    if (!xIsTracer && xSetting == nullptr)
        throw std::logic_error(std::format("'{}' is no setting that varies in these results", choice.x));

    std::vector<std::size_t> chosen;
    for (std::size_t index = 0; index < results.size(); ++index) {
        const BenchmarkResult& result = results[index];
        const bool matches = (xIsTracer || choice.tracer.empty() || result.tracer == choice.tracer) &&
                             std::ranges::all_of(choice.held, [&](const auto& entry) {
                                 return entry.first == choice.x || result.setting(entry.first).value == entry.second;
                             });
        if (matches)
            chosen.push_back(index);
    }

    CategorySweep sweep;
    if (xIsTracer) {
        for (std::size_t index : chosen) {
            const std::string& t = results[index].tracer;
            if (std::ranges::find(sweep.categories, t) == sweep.categories.end())
                sweep.categories.push_back(t);
        }
    } else {
        // Keep the sorted order of `xSetting->values`, restricted to categories present in `chosen`.
        for (const std::string& val : xSetting->values) {
            const bool present = std::ranges::any_of(
                chosen, [&](std::size_t idx) { return results[idx].setting(choice.x).value == val; });
            if (present)
                sweep.categories.push_back(val);
        }
    }
    const auto catIndex = [&](const std::string& category) {
        return static_cast<std::size_t>(std::ranges::find(sweep.categories, category) - sweep.categories.begin());
    };

    for (std::size_t index : chosen) {
        const BenchmarkResult& result = results[index];
        std::string label = xIsTracer ? std::string() : result.tracer;
        for (const std::string& name : choice.split) {
            if (!label.empty())
                label += ", ";
            label += std::format("{} {}", name, result.setting(name).value);
        }
        if (label.empty())
            label = "measured";
        auto series = std::ranges::find(sweep.series, label, &CategorySweep::Series::label);
        if (series == sweep.series.end()) {
            sweep.series.push_back({label, xIsTracer ? std::string() : result.tracer,
                                    std::vector<std::optional<std::size_t>>(sweep.categories.size())});
            series = sweep.series.end() - 1;
        }
        const std::string& cat = xIsTracer ? result.tracer : result.setting(choice.x).value;
        std::optional<std::size_t>& point = series->points[catIndex(cat)];
        if (!point) {
            point = index;
            continue;
        }
        auto conflict = std::ranges::find_if(
            sweep.conflicts, [&](const CategorySweep::Conflict& c) { return c.series == label && c.category == cat; });
        if (conflict == sweep.conflicts.end()) {
            sweep.conflicts.push_back({label, cat, {results[*point].file}});
            conflict = sweep.conflicts.end() - 1;
        }
        conflict->files.push_back(result.file);
    }
    for (const CategorySweep::Conflict& conflict : sweep.conflicts)
        std::ranges::find(sweep.series, conflict.series, &CategorySweep::Series::label)
            ->points[catIndex(conflict.category)]
            .reset();
    return sweep;
}

bool isWorkloadSetting(std::string_view name)
{
    return name == "model" || name == "camera path" || name == "camera distance" || name == "camera yaw" ||
           name == "camera pitch" || name == "image" || name == "GPU";
}

std::vector<ParetoPoint> computePareto(std::span<const BenchmarkResult> results, ResultNumber xMetric,
                                       ResultNumber yMetric, const std::map<std::string, std::string>& held,
                                       std::string_view tracerFilter)
{
    struct Interval {
        double lo = 0.0;
        double hi = 0.0;
    };
    const auto intervalOf = [](const BenchmarkResult& r, ResultNumber metric, double value) -> Interval {
        if (metric == ResultNumber::TraceMs)
            return {std::min(value, r.fastestRepeatMs), std::max(value, r.slowestRepeatMs)};
        return {value, value};
    };

    std::vector<ParetoPoint> points;
    std::vector<Interval> xIntervals;
    std::vector<Interval> yIntervals;
    for (std::size_t index = 0; index < results.size(); ++index) {
        const BenchmarkResult& result = results[index];
        if (!tracerFilter.empty() && result.tracer != tracerFilter)
            continue;
        const bool matches = std::ranges::all_of(
            held, [&](const auto& entry) { return result.setting(entry.first).value == entry.second; });
        if (!matches)
            continue;
        const std::optional<double> x = result.number(xMetric);
        const std::optional<double> y = result.number(yMetric);
        if (!x || !y || std::isnan(*x) || std::isnan(*y))
            continue;
        points.push_back({index, *x, *y, true});
        xIntervals.push_back(intervalOf(result, xMetric, *x));
        yIntervals.push_back(intervalOf(result, yMetric, *y));
    }

    const bool xHigher = kNumbers[static_cast<std::size_t>(xMetric)].higherIsBetter;
    const bool yHigher = kNumbers[static_cast<std::size_t>(yMetric)].higherIsBetter;
    // Interval dominance: A is provably better or equal to B only when its entire repeat range is
    // on the better side of B's repeat range. Overlapping TraceMs repeat ranges stay non-dominated.
    const auto provablyBetterOrEqual = [](Interval a, Interval b, bool higher) {
        return higher ? a.lo >= b.hi : a.hi <= b.lo;
    };
    const auto provablyStrictlyBetter = [](Interval a, Interval b, bool higher) {
        return higher ? a.lo > b.hi : a.hi < b.lo;
    };

    for (std::size_t i = 0; i < points.size(); ++i) {
        for (std::size_t j = 0; j < points.size(); ++j) {
            if (i == j)
                continue;
            const bool xGE = provablyBetterOrEqual(xIntervals[j], xIntervals[i], xHigher);
            const bool yGE = provablyBetterOrEqual(yIntervals[j], yIntervals[i], yHigher);
            const bool strict = provablyStrictlyBetter(xIntervals[j], xIntervals[i], xHigher) ||
                                provablyStrictlyBetter(yIntervals[j], yIntervals[i], yHigher);
            if (xGE && yGE && strict) {
                points[i].onFrontier = false;
                break;
            }
        }
    }
    std::ranges::sort(points,
                      [](const ParetoPoint& a, const ParetoPoint& b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
    return points;
}

} // namespace thesis::metrics
