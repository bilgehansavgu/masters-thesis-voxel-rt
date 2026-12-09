#pragma once

// Side: CPU

#include <array>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace thesis::metrics {

// The schema of the results file that --benchmark writes (app/Benchmark.cpp). A JSON file with
// another schema, or none, is no benchmark result: a plan file or a model report.
inline constexpr const char* kBenchmarkSchema = "thesis-benchmark/1";

// One setting of the case that a results file measured: its name for people, its value as text,
// and the value as a number where it is one ("brick size", "32", 32). Two results with the same
// text measured with the same value of that setting.
struct CaseSetting {
    std::string name;
    std::string value;
    std::optional<double> number;
};

// The numbers of a results file that a chart can show. `key` names the number in plan files.
enum class ResultNumber : std::size_t {
    TraceMs,                  // the median of the repeat medians: the number of the thesis
    MraysPerSecond,           // million rays traced per second (higher is faster)
    MemoryMiB,                // scene and search structure on the GPU
    StructureMiB,             // the search structure of the tracer (for the GPU's own: its BVH)
    SceneMiB,                 // the buffers of the encoded scene
    BitsPerVoxel,             // scene buffers x 8 / voxels
    StructureBitsPerVoxel,    // search structure x 8 / voxels
    TotalBitsPerVoxel,        // (scene buffers + search structure) x 8 / voxels
    BuildMs,                  // building the search structure, CPU and GPU
    PrimitiveTestsPerHit,     // counting variant: mean for a ray that hits
    CellsPerHit,              // counting variant: mean for a ray that hits
    StructureStepsPerHit,     // counting variant: mean outer structure steps for a ray that hits
    RunsPerHit,               // counting variant: mean RLE runs tested for a ray that hits
    MipmapSkipsPerHit,        // counting variant: mean mipmap squares skipped for a ray that hits
    CellsP99,                 // counting variant: 99th percentile columns visited among active rays
    WarpUseCellsPercent,      // counting variant: warp efficiency for columns visited (0 to 100 %)
    WarpUsePrimitivesPercent, // counting variant: warp efficiency for boxes tested (0 to 100 %)
    SpreadPercent,            // (slowest repeat - fastest repeat) / median (%), lower is cleaner
};
inline constexpr std::size_t kResultNumbers = 18;
struct ResultNumberInfo {
    ResultNumber number;
    const char* key;   // "trace_ms"
    const char* label; // "trace time (ms)", for an axis
    bool higherIsBetter = false;
    int decimals = 3; // decimal places for tables
};
[[nodiscard]] std::span<const ResultNumberInfo> resultNumbers();
// The number whose key is `key`, or none.
[[nodiscard]] std::optional<ResultNumber> resultNumberOf(std::string_view key);

// What a chart of a sweep reads from one results file of --benchmark.
struct BenchmarkResult {
    std::filesystem::path file;
    std::string tracer;
    // The case: model, encoding, brick size, leaf size, ray order, camera, image, GPU, commit. The same
    // names in the same order for every file.
    std::vector<CaseSetting> settings;
    double traceMs = 0.0;         // the median of the repeat medians: the number of the thesis
    double fastestRepeatMs = 0.0; // the lowest median of one repeat
    double slowestRepeatMs = 0.0; // the highest median of one repeat
    // Every ResultNumber, by its index. None: the file has no such number (a tracer without
    // counting variant has no work, a file from before a field was written has none of it).
    std::array<std::optional<double>, kResultNumbers> numbers{};

    // The setting called `name`. Throws std::logic_error if there is none of that name.
    [[nodiscard]] const CaseSetting& setting(std::string_view name) const;
    [[nodiscard]] std::optional<double> number(ResultNumber which) const
    {
        return numbers[static_cast<std::size_t>(which)];
    }
};

// Reads one results file. None: the file is JSON of another kind. Throws std::runtime_error,
// naming the file, if the file is no JSON or a benchmark result misses a number.
[[nodiscard]] std::optional<BenchmarkResult> readBenchmarkResult(const std::filesystem::path& file);

// The .json files of one folder, without its subfolders (run_benchmarks.py moves the runs it
// rejected into the subfolder `rejected`).
struct ResultsFolder {
    std::vector<BenchmarkResult> results;          // in file name order
    std::vector<std::filesystem::path> otherFiles; // JSON of another kind, e.g. the plan
};
// Throws std::runtime_error if `folder` is no folder or one of its results files cannot be read.
[[nodiscard]] ResultsFolder readResultsFolder(const std::filesystem::path& folder);

// A setting with more than one value among a set of results. The values are in ascending order:
// by number if every value is a number, else by text.
struct VaryingSetting {
    std::string name;
    std::vector<std::string> values;
    bool numeric = false; // every value is a number, so the setting can be the x axis of a chart
};
[[nodiscard]] std::vector<VaryingSetting> varyingSettings(std::span<const BenchmarkResult> results);
// The settings with one value in all of `results`: the conditions that every chart of them shares,
// as a paper writes them under a figure.
[[nodiscard]] std::vector<CaseSetting> fixedSettings(std::span<const BenchmarkResult> results);

// What a chart shows of a set of results. x is one numeric setting. Every other setting that
// varies is either held at one value or split: each of its values gets lines of its own.
struct SweepChoice {
    std::string x;
    std::map<std::string, std::string> held;
    std::vector<std::string> split;
    std::string tracer; // only the lines of this tracer; empty: every tracer
};

// The points of a chart: one line for each tracer and each combination of the split settings.
struct Sweep {
    std::vector<double> x; // the values of the x setting among the chosen results, ascending
    struct Line {
        std::string label; // "hardware" or, with split settings, "hardware, brick size 16"
        std::string tracer;
        std::vector<std::optional<std::size_t>> points; // index into the results, same index as x; none: no result
    };
    std::vector<Line> lines; // in the order the lines first appear in the results
    // A point with more than one results file. It is not drawn: which file is right is the
    // user's choice, not the chart's.
    struct Conflict {
        std::string line; // Line::label
        double x = 0.0;
        std::vector<std::filesystem::path> files;
    };
    std::vector<Conflict> conflicts;
};
// Throws std::logic_error if `choice.x` is not a numeric varying setting, or a varying setting
// is neither held nor split.
[[nodiscard]] Sweep makeSweep(std::span<const BenchmarkResult> results, const SweepChoice& choice);

// Grouped bar chart over any varying setting (categorical or numeric), or over "tracer" itself
// when no other setting varies (or when comparing tracers directly).
struct CategorySweep {
    std::vector<std::string> categories; // x-axis tick labels, in setting order
    struct Series {
        std::string label;
        std::string tracer;
        std::vector<std::optional<std::size_t>> points; // index into results, same index as categories
    };
    std::vector<Series> series;
    struct Conflict {
        std::string series;
        std::string category;
        std::vector<std::filesystem::path> files;
    };
    std::vector<Conflict> conflicts;
};
// `choice.x` may be any varying setting name, or "tracer". Every other varying setting must be
// held or split.
[[nodiscard]] CategorySweep makeCategorySweep(std::span<const BenchmarkResult> results, const SweepChoice& choice);

// One point on a 2D trade-off scatter plot (e.g. Memory vs Trace time), tagged with whether it
// lies on the non-dominated Pareto frontier.
struct ParetoPoint {
    std::size_t resultIndex = 0;
    double x = 0.0;
    double y = 0.0;
    bool onFrontier = false;
};
// True for settings that describe the workload itself (model, camera, image size, GPU) rather
// than a design choice (encoding, brick size, leaf size, ray order). A Pareto frontier is only
// meaningful when workload settings are held constant.
[[nodiscard]] bool isWorkloadSetting(std::string_view name);

// Selects all results matching `held` and `tracerFilter` (empty: all tracers) that report both
// `xMetric` and `yMetric`, and marks every non-dominated point using each metric's higherIsBetter
// direction. For TraceMs, repeat-median intervals [fastestRepeatMs, slowestRepeatMs] are used so
// two points whose repeat ranges overlap do not falsely dominate each other.
[[nodiscard]] std::vector<ParetoPoint> computePareto(std::span<const BenchmarkResult> results, ResultNumber xMetric,
                                                     ResultNumber yMetric,
                                                     const std::map<std::string, std::string>& held = {},
                                                     std::string_view tracerFilter = {});

} // namespace thesis::metrics
