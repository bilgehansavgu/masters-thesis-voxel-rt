#pragma once

// Side: View

#include "thesis/metrics/ResultsFile.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace thesis::app {

// Measurements, Results: a chart of the results files of one folder, as run_benchmarks.py writes
// them. The x axis is one setting that varies in the folder (brick size, for a brick size sweep),
// the y axis one number of the files (trace time, memory, build time, work per hit). Every other
// setting that varies is held at one value the user picks, or set to "all": then each of its
// values gets lines of its own. Each line is one tracer, or the one tracer the user picks. Each
// point is one results file; the chart measures nothing itself.
//
// Keeps only what it shows: the folder, the results read from it, and the choices of the chart.
class ResultsChart {
public:
    // Reads the results files of `folder`. A folder that cannot be read shows as a problem.
    void open(const std::filesystem::path& folder);
    // Draws the tab content. Call between ImGui::BeginTabItem() and ImGui::EndTabItem().
    void draw();

private:
    // Holds the first value of every varying setting except the x axis.
    void holdFirstValues();
    void drawChoices();
    void drawChart(const metrics::Sweep& sweep);
    void drawTable(const metrics::Sweep& sweep);

    std::vector<std::filesystem::path> runs_; // the folders the Run list offers
    std::filesystem::path folder_;
    metrics::ResultsFolder contents_;
    std::vector<metrics::VaryingSetting> varying_;
    std::vector<std::string> tracers_;        // every tracer of the folder, for the tracer choice
    std::string xSetting_;                    // empty: no setting can be the x axis
    std::map<std::string, std::string> held_; // the value of each other varying setting that is held
    std::vector<std::string> split_;          // the other varying settings with one line per value
    std::string tracer_;                      // the tracer of the lines; empty: every tracer
    metrics::ResultNumber y_ = metrics::ResultNumber::TraceMs;
    std::string problem_;
};

} // namespace thesis::app
