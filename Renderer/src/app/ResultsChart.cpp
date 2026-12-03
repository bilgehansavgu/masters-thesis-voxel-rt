#include "ResultsChart.h"

#include "FileDialog.h"
#include "PanelWidgets.h"
#include "PathText.h"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace thesis::app {
namespace {

// Where run_benchmarks.py and --benchmark write: one folder for each run of a plan.
const std::filesystem::path kResultsDirectory = THESIS_RESULTS_DIR;

bool holdsJson(const std::filesystem::path& folder)
{
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error))
        if (entry.is_regular_file() && entry.path().extension() == ".json")
            return true;
    return false;
}

// The folders of kResultsDirectory with JSON files in them, the newest first, then the results
// folder itself if it holds files of its own (single runs of --benchmark). Empty if there is no
// results folder yet.
std::vector<std::filesystem::path> resultsFolders()
{
    std::vector<std::filesystem::path> folders;
    std::error_code error;
    if (!std::filesystem::is_directory(kResultsDirectory, error))
        return folders;
    for (const auto& entry : std::filesystem::directory_iterator(kResultsDirectory, error))
        if (entry.is_directory() && holdsJson(entry.path()))
            folders.push_back(entry.path());
    std::ranges::sort(folders, [](const std::filesystem::path& a, const std::filesystem::path& b) {
        std::error_code ignored; // a folder removed meanwhile sorts as the oldest
        return std::filesystem::last_write_time(a, ignored) > std::filesystem::last_write_time(b, ignored);
    });
    if (holdsJson(kResultsDirectory))
        folders.push_back(kResultsDirectory);
    return folders;
}

constexpr const char* kPointHelp = "Point: one results file. Trace time: median over the repeats of the median "
                                   "trace time of one repeat (the number of the thesis table); bar: fastest to "
                                   "slowest repeat median. Memory and build: the GPU scene and the search structure "
                                   "of the tracer. Work per hit: counting variant, not timed. No point: no results "
                                   "file for that case, or the file has no such number.";

constexpr const char* kAll = "all (one line each)";

// Marker shapes in turn, as in printed papers: lines stay apart in grey too.
constexpr ImPlotMarker kMarkers[] = {ImPlotMarker_Circle, ImPlotMarker_Square, ImPlotMarker_Up,    ImPlotMarker_Diamond,
                                     ImPlotMarker_Down,   ImPlotMarker_Left,   ImPlotMarker_Right, ImPlotMarker_Cross};

const metrics::ResultNumberInfo& infoOf(metrics::ResultNumber number)
{
    return metrics::resultNumbers()[static_cast<std::size_t>(number)];
}

// "model lucy-8192 · camera distance 1.00 · ...": what every result of the folder shares.
std::string conditionsText(std::span<const metrics::BenchmarkResult> results)
{
    std::string text;
    for (const metrics::CaseSetting& setting : metrics::fixedSettings(results))
        text += std::format("{}{} {}", text.empty() ? "" : " · ", setting.name, setting.value);
    return text;
}

} // namespace

void ResultsChart::open(const std::filesystem::path& folder)
{
    folder_ = folder;
    problem_.clear();
    contents_ = {};
    varying_.clear();
    tracers_.clear();
    xSetting_.clear();
    held_.clear();
    split_.clear();
    tracer_.clear();
    try {
        contents_ = metrics::readResultsFolder(folder);
    } catch (const std::runtime_error& error) {
        problem_ = error.what();
        return;
    }
    varying_ = metrics::varyingSettings(contents_.results);
    for (const metrics::BenchmarkResult& result : contents_.results)
        if (std::ranges::find(tracers_, result.tracer) == tracers_.end())
            tracers_.push_back(result.tracer);
    const auto axis = std::ranges::find_if(varying_, &metrics::VaryingSetting::numeric);
    if (axis != varying_.end())
        xSetting_ = axis->name;
    holdFirstValues();
}

void ResultsChart::holdFirstValues()
{
    held_.clear();
    split_.clear();
    for (const metrics::VaryingSetting& setting : varying_)
        if (setting.name != xSetting_)
            held_[setting.name] = setting.values.front();
}

void ResultsChart::draw()
{
    // The runs in the results folder, read again each time the list opens.
    rowLabel("Run");
    ImGui::SetNextItemWidth(360.0f);
    const std::string preview = folder_.empty() ? std::string("choose a results folder") : utf8(folder_.filename());
    if (ImGui::BeginCombo("##run", preview.c_str())) {
        if (ImGui::IsWindowAppearing())
            runs_ = resultsFolders();
        if (runs_.empty())
            ImGui::TextDisabled("No results in %s", utf8(kResultsDirectory).c_str());
        for (const std::filesystem::path& run : runs_)
            if (ImGui::Selectable(utf8(run.filename()).c_str(), run == folder_))
                open(run);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Other folder...")) {
        try {
            if (auto folder = pickFolder(folder_.empty() ? kResultsDirectory : folder_))
                open(*folder);
        } catch (const std::runtime_error& error) {
            problem_ = error.what();
        }
    }
    wrappedTooltip("A folder of results files (.json) from --benchmark or run_benchmarks.py. The dialog "
                   "shows folders only.");
    if (!folder_.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%zu results files, %zu other JSON files", contents_.results.size(),
                            contents_.otherFiles.size());
        wrappedTooltip(utf8(folder_).c_str());
    }
    if (!problem_.empty())
        ImGui::TextColored(kProblemColor, "%s", problem_.c_str());
    if (folder_.empty() || !problem_.empty())
        return;
    if (xSetting_.empty()) {
        ImGui::TextDisabled("No setting with numeric values varies between these results files.");
        return;
    }

    // Side by side, so the chart keeps its height in the low Measurements window: the choices,
    // the chart, the numbers.
    if (!ImGui::BeginTable("results layout", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable))
        return;
    ImGui::TableSetupColumn("choices", ImGuiTableColumnFlags_WidthFixed, 280.0f);
    ImGui::TableSetupColumn("chart", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("numbers", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableNextColumn();
    drawChoices();
    const metrics::Sweep sweep = metrics::makeSweep(contents_.results, {xSetting_, held_, split_, tracer_});
    ImGui::TableNextColumn();
    drawChart(sweep);
    ImGui::TableNextColumn();
    drawTable(sweep);
    for (const metrics::Sweep::Conflict& conflict : sweep.conflicts) {
        ImGui::TextColored(kProblemColor, "%s at %s = %g: %zu results files, point not drawn", conflict.line.c_str(),
                           xSetting_.c_str(), conflict.x, conflict.files.size());
        std::string files;
        for (const std::filesystem::path& file : conflict.files)
            files += utf8(file.filename()) + "\n";
        wrappedTooltip(files.c_str());
    }
    ImGui::EndTable();
}

void ResultsChart::drawChoices()
{
    // The y axis: any number that at least one results file has.
    rowLabel("y axis");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##y axis", infoOf(y_).label)) {
        for (const metrics::ResultNumberInfo& info : metrics::resultNumbers()) {
            const bool present = std::ranges::any_of(contents_.results, [&](const metrics::BenchmarkResult& result) {
                return result.number(info.number).has_value();
            });
            if (present && ImGui::Selectable(info.label, info.number == y_))
                y_ = info.number;
        }
        ImGui::EndCombo();
    }
    // The tracer: every tracer, or one.
    rowLabel("tracer");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##tracer", tracer_.empty() ? "all" : tracer_.c_str())) {
        if (ImGui::Selectable("all", tracer_.empty()))
            tracer_.clear();
        for (const std::string& tracer : tracers_)
            if (ImGui::Selectable(tracer.c_str(), tracer == tracer_))
                tracer_ = tracer;
        ImGui::EndCombo();
    }
    // The x axis: any setting whose values are numbers.
    rowLabel("x axis");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##x axis", xSetting_.c_str())) {
        for (const metrics::VaryingSetting& setting : varying_) {
            if (!setting.numeric)
                continue;
            if (ImGui::Selectable(setting.name.c_str(), setting.name == xSetting_)) {
                xSetting_ = setting.name;
                holdFirstValues();
            }
        }
        ImGui::EndCombo();
    }
    // Every other setting that varies: one value, so each line changes only along x, or all of
    // them, one line each.
    for (const metrics::VaryingSetting& setting : varying_) {
        if (setting.name == xSetting_)
            continue;
        const bool split = std::ranges::find(split_, setting.name) != split_.end();
        const std::string current = split ? std::string(kAll) : held_.at(setting.name);
        rowLabel(setting.name.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::PushID(setting.name.c_str());
        if (ImGui::BeginCombo("##held", current.c_str())) {
            if (ImGui::Selectable(kAll, split) && !split) {
                held_.erase(setting.name);
                split_.push_back(setting.name);
            }
            for (const std::string& option : setting.values) {
                if (ImGui::Selectable(option.c_str(), option == current)) {
                    held_[setting.name] = option;
                    std::erase(split_, setting.name);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
}

void ResultsChart::drawChart(const metrics::Sweep& sweep)
{
    // The rest of the window's height, less the lines under the chart; never too low to read.
    const float height = std::max(200.0f, ImGui::GetContentRegionAvail().y - 2.0f * ImGui::GetFrameHeightWithSpacing());
    const metrics::ResultNumberInfo& y = infoOf(y_);
    const bool traceTime = y_ == metrics::ResultNumber::TraceMs; // the only number with a spread
    // The y value of a point, or NaN: a gap in the line.
    const double missing = std::numeric_limits<double>::quiet_NaN();
    const auto valueAt = [&](const std::optional<std::size_t>& point) {
        return point ? contents_.results[*point].number(y_).value_or(missing) : missing;
    };
    if (!ImPlot::BeginPlot(y.label, ImVec2(-1.0f, height))) {
        return;
    }
    // Ticks at the measured values only, with the text of the results files.
    std::vector<std::string> tickText;
    for (double x : sweep.x)
        tickText.push_back(std::format("{:g}", x));
    std::vector<const char*> tickLabels;
    for (const std::string& text : tickText)
        tickLabels.push_back(text.c_str());
    double highest = 0.0;
    for (const metrics::Sweep::Line& line : sweep.lines)
        for (const auto& point : line.points)
            if (point && !std::isnan(valueAt(point)))
                highest = std::max(highest, traceTime ? contents_.results[*point].slowestRepeatMs : valueAt(point));

    ImPlot::SetupAxes(xSetting_.c_str(), y.label);
    ImPlot::SetupAxisTicks(ImAxis_X1, sweep.x.data(), static_cast<int>(sweep.x.size()), tickLabels.data());
    if (!sweep.x.empty()) {
        const double margin = sweep.x.size() > 1 ? 0.08 * (sweep.x.back() - sweep.x.front()) : 1.0;
        ImPlot::SetupAxisLimits(ImAxis_X1, sweep.x.front() - margin, sweep.x.back() + margin, ImPlotCond_Always);
    }
    // From zero, so the gaps between lines are not made larger than they are.
    ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, highest > 0.0 ? 1.15 * highest : 1.0, ImPlotCond_Always);
    ImPlot::SetupLegend(ImPlotLocation_NorthEast, ImPlotLegendFlags_Outside); // never over a line

    for (std::size_t index = 0; index < sweep.lines.size(); ++index) {
        const metrics::Sweep::Line& line = sweep.lines[index];
        std::vector<double> values(sweep.x.size());
        std::vector<double> barX, barY, below, above;
        for (std::size_t i = 0; i < sweep.x.size(); ++i) {
            values[i] = valueAt(line.points[i]);
            if (!traceTime || std::isnan(values[i]))
                continue;
            const metrics::BenchmarkResult& result = contents_.results[*line.points[i]];
            barX.push_back(sweep.x[i]);
            barY.push_back(result.traceMs);
            below.push_back(result.traceMs - result.fastestRepeatMs);
            above.push_back(result.slowestRepeatMs - result.traceMs);
        }
        ImPlot::SetNextMarkerStyle(kMarkers[index % std::size(kMarkers)], 5.0f);
        ImPlot::PlotLine(line.label.c_str(), sweep.x.data(), values.data(), static_cast<int>(values.size()));
        // The same label puts the bars in the colour and legend entry of the line.
        if (!barX.empty())
            ImPlot::PlotErrorBars(line.label.c_str(), barX.data(), barY.data(), below.data(), above.data(),
                                  static_cast<int>(barX.size()));
    }
    ImPlot::EndPlot();
    // The conditions every point shares, as a paper writes them under a figure.
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", conditionsText(contents_.results).c_str());
    ImGui::PopTextWrapPos();
    ImGui::SameLine();
    helpMarker(kPointHelp);
}

void ResultsChart::drawTable(const metrics::Sweep& sweep)
{
    const int columns = 1 + static_cast<int>(sweep.x.size());
    if (!ImGui::BeginTable("results numbers", columns, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit))
        return;
    ImGui::TableSetupColumn(infoOf(y_).label);
    std::vector<std::string> headings;
    for (double x : sweep.x)
        headings.push_back(std::format("{:g}", x)); // the x axis names the setting
    for (const std::string& heading : headings)
        ImGui::TableSetupColumn(heading.c_str());
    ImGui::TableHeadersRow();
    for (const metrics::Sweep::Line& line : sweep.lines) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(line.label.c_str());
        for (const auto& point : line.points) {
            ImGui::TableNextColumn();
            const std::optional<double> value = point ? contents_.results[*point].number(y_) : std::nullopt;
            if (!value) {
                rightAligned("-", true);
                continue;
            }
            const metrics::BenchmarkResult& result = contents_.results[*point];
            rightAligned(std::format("{:.3f}", *value));
            const std::string details = std::format("{}\ntrace time {:.3f} ms, repeat medians {:.3f} to {:.3f} ms",
                                                    utf8(result.file.filename()), result.traceMs,
                                                    result.fastestRepeatMs, result.slowestRepeatMs);
            wrappedTooltip(details.c_str());
        }
    }
    ImGui::EndTable();
}

} // namespace thesis::app
