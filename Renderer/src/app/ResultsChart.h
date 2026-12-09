#pragma once

// Side: View

#include "thesis/metrics/ResultsFile.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace thesis::app {

// Measurements, Results: visual analysis of the benchmark JSON files in one folder (as
// run_benchmarks.py or --benchmark writes them). Supports three plot modes:
//   - Sweep curve: numeric setting on X (e.g. brick size, leaf size), one line per tracer/split,
//                  with repeat-spread error bars and optional normalization to a baseline line.
//   - Trade-off (Pareto): 2D scatter of two metrics (default Memory vs Trace time) highlighting
//                         the non-dominated Pareto frontier.
//   - Bar chart: grouped bars for categorical sweeps (e.g. ray order, encoding, model, or tracer).
//
// Keeps only what it shows: the folder, the results read from it, and the chart controls.
class ResultsChart {
public:
    enum class PlotMode { Sweep, Pareto, Bars };

    // Reads the results files of `folder`. A folder that cannot be read shows as a problem.
    void open(const std::filesystem::path& folder);
    // Draws the tab content. Call between ImGui::BeginTabItem() and ImGui::EndTabItem().
    void draw();

private:
    void holdFirstValues(const std::string& excludeSetting);
    void drawChoices();
    void drawSweepMode();
    void drawParetoMode();
    void drawBarsMode();
    void drawSweepChart(const metrics::Sweep& sweep);
    void drawSweepTable(const metrics::Sweep& sweep);
    void drawBarChart(const metrics::CategorySweep& sweep);
    void drawBarTable(const metrics::CategorySweep& sweep);
    void copyText(const std::string& text, const char* label);

    std::vector<std::filesystem::path> runs_; // the folders the Run list offers
    std::filesystem::path folder_;
    metrics::ResultsFolder contents_;
    std::vector<metrics::VaryingSetting> varying_;
    std::vector<std::string> tracers_; // every tracer of the folder
    PlotMode mode_ = PlotMode::Sweep;
    bool hasNumericVarying_ = false;
    std::string xSetting_;                    // numeric x setting for Sweep mode
    std::string barXSetting_;                 // any varying setting or "tracer" for Bars mode
    std::map<std::string, std::string> held_; // varying settings held to one value
    std::vector<std::string> split_;          // varying settings split into separate series
    std::string tracer_;                      // empty: all tracers
    metrics::ResultNumber y_ = metrics::ResultNumber::TraceMs;
    metrics::ResultNumber paretoX_ = metrics::ResultNumber::MemoryMiB;
    bool normalize_ = false;
    std::string baselineSeries_; // series label used as 1.00x when normalize_ is on
    std::string copyNotice_;
    std::chrono::steady_clock::time_point copyNoticeTime_{};
    std::string problem_;
};

} // namespace thesis::app
