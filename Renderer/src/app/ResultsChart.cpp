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

constexpr ImVec4 kGoodColor{0.44f, 0.84f, 0.56f, 1.0f};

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
        std::error_code ignored;
        return std::filesystem::last_write_time(a, ignored) > std::filesystem::last_write_time(b, ignored);
    });
    if (holdsJson(kResultsDirectory))
        folders.push_back(kResultsDirectory);
    return folders;
}

constexpr const char* kPointHelp =
    "Point: one results file. Trace time: median over repeats of the median trace time of one repeat (the thesis "
    "table number); error bars span fastest to slowest repeat median. Memory and build: GPU scene + search structure. "
    "Work counters and warp efficiency: counting variant (not timed).";

constexpr const char* kAll = "all (separate series)";

// Marker shapes in turn, as in printed papers: series stay distinguishable in grayscale.
constexpr ImPlotMarker kMarkers[] = {ImPlotMarker_Circle, ImPlotMarker_Square, ImPlotMarker_Up,    ImPlotMarker_Diamond,
                                     ImPlotMarker_Down,   ImPlotMarker_Left,   ImPlotMarker_Right, ImPlotMarker_Cross};

const metrics::ResultNumberInfo& infoOf(metrics::ResultNumber number)
{
    return metrics::resultNumbers()[static_cast<std::size_t>(number)];
}

std::string formatMetric(metrics::ResultNumber number, double value, bool normalized)
{
    if (normalized)
        return std::format("{:.2f}x", value);
    return std::format("{:.{}f}", value, infoOf(number).decimals);
}

std::string conditionsText(std::span<const metrics::BenchmarkResult> results)
{
    std::string text;
    for (const metrics::CaseSetting& setting : metrics::fixedSettings(results))
        text += std::format("{}{} {}", text.empty() ? "" : " · ", setting.name, setting.value);
    return text;
}

// Compact description of the settings that differentiate a single run inside a folder.
std::string runSummary(const metrics::BenchmarkResult& r, std::span<const metrics::VaryingSetting> varying)
{
    std::string out = r.tracer;
    for (const metrics::VaryingSetting& v : varying)
        out += std::format(", {} {}", v.name, r.setting(v.name).value);
    return out;
}

std::string csvEscape(const std::string& cell)
{
    if (cell.find_first_of(",\"\n") == std::string::npos)
        return cell;
    std::string quoted = "\"";
    for (char c : cell)
        quoted += (c == '"') ? "\"\"" : std::string(1, c);
    quoted += '"';
    return quoted;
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
    barXSetting_.clear();
    held_.clear();
    split_.clear();
    tracer_.clear();
    normalize_ = false;
    baselineSeries_.clear();
    hasNumericVarying_ = false;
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

    const auto numericAxis = std::ranges::find_if(varying_, &metrics::VaryingSetting::numeric);
    if (numericAxis != varying_.end()) {
        hasNumericVarying_ = true;
        xSetting_ = numericAxis->name;
    }
    barXSetting_ = !varying_.empty() ? varying_.front().name : std::string("tracer");

    // Pick the most appropriate default view for the folder's contents.
    if (hasNumericVarying_) {
        mode_ = PlotMode::Sweep;
        holdFirstValues(xSetting_);
    } else {
        mode_ = PlotMode::Bars;
        holdFirstValues(barXSetting_);
    }

    // Pick a sensible Pareto X metric present in this folder (prefer total Memory, else Bits/voxel, else Cells/hit).
    const auto hasMetric = [&](metrics::ResultNumber n) {
        return std::ranges::any_of(contents_.results, [&](const auto& r) { return r.number(n).has_value(); });
    };
    if (hasMetric(metrics::ResultNumber::MemoryMiB))
        paretoX_ = metrics::ResultNumber::MemoryMiB;
    else if (hasMetric(metrics::ResultNumber::BitsPerVoxel))
        paretoX_ = metrics::ResultNumber::BitsPerVoxel;
    else if (hasMetric(metrics::ResultNumber::CellsPerHit))
        paretoX_ = metrics::ResultNumber::CellsPerHit;
    else
        paretoX_ = metrics::ResultNumber::TraceMs;
}

void ResultsChart::holdFirstValues(const std::string& excludeSetting)
{
    held_.clear();
    split_.clear();
    for (const metrics::VaryingSetting& setting : varying_)
        if (setting.name != excludeSetting)
            held_[setting.name] = setting.values.front();
}

void ResultsChart::copyText(const std::string& text, const char* label)
{
    ImGui::SetClipboardText(text.c_str());
    copyNotice_ = label;
    copyNoticeTime_ = std::chrono::steady_clock::now();
}

void ResultsChart::draw()
{
    // Top bar: folder selector, mode switch, and file summary.
    rowLabel("Run");
    ImGui::SetNextItemWidth(280.0f);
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
    if (ImGui::Button("Other...")) {
        try {
            if (auto folder = pickFolder(folder_.empty() ? kResultsDirectory : folder_))
                open(*folder);
        } catch (const std::exception& error) {
            problem_ = error.what();
        }
    }
    wrappedTooltip("Open any folder of benchmark results files (.json) from --benchmark or run_benchmarks.py.");

    if (!folder_.empty() && problem_.empty() && !contents_.results.empty()) {
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::BeginDisabled(!hasNumericVarying_);
        if (ImGui::RadioButton("Sweep curve", mode_ == PlotMode::Sweep)) {
            mode_ = PlotMode::Sweep;
            holdFirstValues(xSetting_);
        }
        ImGui::EndDisabled();
        wrappedTooltipWhenDisabled(
            hasNumericVarying_ ? "Line chart over a numeric setting (e.g. brick size, leaf size, camera distance)."
                               : "Needs at least one numeric setting varying across files (use Bar chart or Trade-off "
                                 "instead).",
            "Sweep curve");

        ImGui::SameLine();
        if (ImGui::RadioButton("Trade-off (Pareto)", mode_ == PlotMode::Pareto)) {
            mode_ = PlotMode::Pareto;
            // Hold workload settings (model, camera, image, GPU) to one value so the frontier
            // compares only design choices on the same workload.
            held_.clear();
            split_.clear();
            for (const metrics::VaryingSetting& setting : varying_)
                if (metrics::isWorkloadSetting(setting.name))
                    held_[setting.name] = setting.values.front();
        }
        wrappedTooltip("2D scatter plot (default: GPU Memory vs Trace time) showing the non-dominated Pareto "
                       "frontier. Overlapping repeat-spread intervals are kept on the frontier.",
                       "Speed vs Memory trade-off");

        ImGui::SameLine();
        if (ImGui::RadioButton("Bar chart", mode_ == PlotMode::Bars)) {
            mode_ = PlotMode::Bars;
            holdFirstValues(barXSetting_);
        }
        wrappedTooltip("Grouped bar chart over any varying setting (including categorical ones like ray order, "
                       "encoding, model, or tracer).",
                       "Grouped bar chart");

        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextDisabled("%zu runs", contents_.results.size());
        wrappedTooltip(std::format("{}\n{} benchmark results, {} other JSON files", utf8(folder_),
                                   contents_.results.size(), contents_.otherFiles.size())
                           .c_str());
    }

    if (!problem_.empty())
        ImGui::TextColored(kProblemColor, "%s", problem_.c_str());
    if (folder_.empty() || !problem_.empty())
        return;
    if (contents_.results.empty()) {
        ImGui::TextDisabled("This folder contains no benchmark results files.");
        return;
    }

    switch (mode_) {
    case PlotMode::Sweep:
        drawSweepMode();
        break;
    case PlotMode::Pareto:
        drawParetoMode();
        break;
    case PlotMode::Bars:
        drawBarsMode();
        break;
    }
}

void ResultsChart::drawChoices()
{
    const auto metricCombo = [&](const char* label, const char* id, metrics::ResultNumber& current) {
        rowLabel(label);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo(id, infoOf(current).label)) {
            for (const metrics::ResultNumberInfo& info : metrics::resultNumbers()) {
                const bool present = std::ranges::any_of(contents_.results, [&](const metrics::BenchmarkResult& r) {
                    return r.number(info.number).has_value();
                });
                if (present && ImGui::Selectable(info.label, info.number == current))
                    current = info.number;
            }
            ImGui::EndCombo();
        }
    };

    metricCombo("y axis", "##y_axis", y_);

    if (mode_ == PlotMode::Pareto) {
        metricCombo("x axis", "##pareto_x", paretoX_);
    } else if (mode_ == PlotMode::Sweep) {
        rowLabel("x axis");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##x_axis", xSetting_.c_str())) {
            for (const metrics::VaryingSetting& setting : varying_) {
                if (!setting.numeric)
                    continue;
                if (ImGui::Selectable(setting.name.c_str(), setting.name == xSetting_)) {
                    xSetting_ = setting.name;
                    holdFirstValues(xSetting_);
                }
            }
            ImGui::EndCombo();
        }
    } else {
        // Bars mode: any varying setting OR "tracer" itself.
        rowLabel("group by");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##bar_x", barXSetting_.c_str())) {
            if (ImGui::Selectable("tracer", barXSetting_ == "tracer")) {
                barXSetting_ = "tracer";
                holdFirstValues(barXSetting_);
            }
            for (const metrics::VaryingSetting& setting : varying_) {
                if (ImGui::Selectable(setting.name.c_str(), setting.name == barXSetting_)) {
                    barXSetting_ = setting.name;
                    holdFirstValues(barXSetting_);
                }
            }
            ImGui::EndCombo();
        }
    }

    // Tracer filter (not applicable when Bars groups by tracer directly).
    if (!(mode_ == PlotMode::Bars && barXSetting_ == "tracer")) {
        rowLabel("tracer");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##tracer", tracer_.empty() ? "all" : tracer_.c_str())) {
            if (ImGui::Selectable("all", tracer_.empty()))
                tracer_.clear();
            for (const std::string& t : tracers_)
                if (ImGui::Selectable(t.c_str(), t == tracer_))
                    tracer_ = t;
            ImGui::EndCombo();
        }
    }

    // Other varying settings: hold to one value or show all.
    const std::string activeX = mode_ == PlotMode::Sweep ? xSetting_ : (mode_ == PlotMode::Bars ? barXSetting_ : "");
    for (const metrics::VaryingSetting& setting : varying_) {
        if (setting.name == activeX)
            continue;
        const bool isHeld = held_.contains(setting.name);
        const bool isSplit = std::ranges::find(split_, setting.name) != split_.end();
        const std::string current = isHeld ? held_.at(setting.name) : std::string(kAll);
        rowLabel(setting.name.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::PushID(setting.name.c_str());
        if (ImGui::BeginCombo("##filter", current.c_str())) {
            if (ImGui::Selectable(kAll, !isHeld)) {
                held_.erase(setting.name);
                if (mode_ != PlotMode::Pareto && !isSplit)
                    split_.push_back(setting.name);
            }
            for (const std::string& option : setting.values) {
                if (ImGui::Selectable(option.c_str(), isHeld && option == current)) {
                    held_[setting.name] = option;
                    std::erase(split_, setting.name);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }

    if (mode_ != PlotMode::Pareto) {
        ImGui::Spacing();
        ImGui::Checkbox("Normalize to baseline", &normalize_);
        wrappedTooltip("Divides every curve/bar by the chosen baseline series so you see relative ratios (e.g. 2.4x "
                       "slower or 0.6x memory) directly.");
    }
}

void ResultsChart::drawSweepMode()
{
    if (!hasNumericVarying_ || xSetting_.empty()) {
        ImGui::TextDisabled("No numeric setting varies in this folder. Switch to Bar chart or Trade-off (Pareto).");
        return;
    }
    if (!ImGui::BeginTable("results_sweep_layout", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable))
        return;
    ImGui::TableSetupColumn("choices", ImGuiTableColumnFlags_WidthFixed, 250.0f);
    ImGui::TableSetupColumn("chart", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("numbers", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableNextColumn();
    drawChoices();
    const metrics::Sweep sweep = metrics::makeSweep(contents_.results, {xSetting_, held_, split_, tracer_});
    if (normalize_ && !sweep.lines.empty()) {
        if (std::ranges::none_of(sweep.lines, [&](const auto& l) { return l.label == baselineSeries_; }))
            baselineSeries_ = sweep.lines.front().label;
        rowLabel("baseline");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##baseline", baselineSeries_.c_str())) {
            for (const auto& l : sweep.lines)
                if (ImGui::Selectable(l.label.c_str(), l.label == baselineSeries_))
                    baselineSeries_ = l.label;
            ImGui::EndCombo();
        }
    }
    ImGui::TableNextColumn();
    drawSweepChart(sweep);
    ImGui::TableNextColumn();
    drawSweepTable(sweep);
    for (const metrics::Sweep::Conflict& conflict : sweep.conflicts) {
        ImGui::TextColored(kProblemColor, "%s at %s = %g: %zu files, skipped", conflict.line.c_str(), xSetting_.c_str(),
                           conflict.x, conflict.files.size());
        std::string files;
        for (const std::filesystem::path& file : conflict.files)
            files += utf8(file.filename()) + "\n";
        wrappedTooltip(files.c_str());
    }
    ImGui::EndTable();
}

void ResultsChart::drawSweepChart(const metrics::Sweep& sweep)
{
    const float height = std::max(180.0f, ImGui::GetContentRegionAvail().y - 2.0f * ImGui::GetFrameHeightWithSpacing());
    const metrics::ResultNumberInfo& y = infoOf(y_);
    const bool traceTime = !normalize_ && y_ == metrics::ResultNumber::TraceMs;
    const double missing = std::numeric_limits<double>::quiet_NaN();

    // Baseline values per X index when normalizing.
    std::vector<double> base(sweep.x.size(), 1.0);
    if (normalize_) {
        const auto it = std::ranges::find(sweep.lines, baselineSeries_, &metrics::Sweep::Line::label);
        if (it != sweep.lines.end()) {
            for (std::size_t i = 0; i < sweep.x.size(); ++i) {
                const auto pt = it->points[i];
                const auto val = pt ? contents_.results[*pt].number(y_) : std::nullopt;
                base[i] = (val && *val > 0.0) ? *val : missing;
            }
        }
    }

    const auto valueAt = [&](const std::optional<std::size_t>& point, std::size_t xi) {
        if (!point)
            return missing;
        const auto raw = contents_.results[*point].number(y_);
        if (!raw)
            return missing;
        if (!normalize_)
            return *raw;
        return std::isnan(base[xi]) || base[xi] == 0.0 ? missing : (*raw / base[xi]);
    };

    const std::string yTitle = normalize_ ? std::format("{} (vs {})", y.label, baselineSeries_) : std::string(y.label);
    if (!ImPlot::BeginPlot(yTitle.c_str(), ImVec2(-1.0f, height)))
        return;

    std::vector<std::string> tickText;
    for (double x : sweep.x)
        tickText.push_back(std::format("{:g}", x));
    std::vector<const char*> tickLabels;
    for (const std::string& text : tickText)
        tickLabels.push_back(text.c_str());

    double highest = 0.0;
    for (const metrics::Sweep::Line& line : sweep.lines)
        for (std::size_t i = 0; i < line.points.size(); ++i) {
            const double v = valueAt(line.points[i], i);
            if (!std::isnan(v))
                highest = std::max(highest, traceTime ? contents_.results[*line.points[i]].slowestRepeatMs : v);
        }

    ImPlot::SetupAxes(xSetting_.c_str(), normalize_ ? "ratio (x baseline)" : y.label);
    ImPlot::SetupAxisTicks(ImAxis_X1, sweep.x.data(), static_cast<int>(sweep.x.size()), tickLabels.data());
    if (!sweep.x.empty()) {
        const double margin = sweep.x.size() > 1 ? 0.08 * (sweep.x.back() - sweep.x.front()) : 1.0;
        ImPlot::SetupAxisLimits(ImAxis_X1, sweep.x.front() - margin, sweep.x.back() + margin, ImPlotCond_Always);
    }
    ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, highest > 0.0 ? 1.15 * highest : 1.0, ImPlotCond_Always);
    ImPlot::SetupLegend(ImPlotLocation_NorthEast, ImPlotLegendFlags_Outside);

    for (std::size_t index = 0; index < sweep.lines.size(); ++index) {
        const metrics::Sweep::Line& line = sweep.lines[index];
        std::vector<double> values(sweep.x.size());
        std::vector<double> barX, barY, below, above;
        for (std::size_t i = 0; i < sweep.x.size(); ++i) {
            values[i] = valueAt(line.points[i], i);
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
        if (!barX.empty())
            ImPlot::PlotErrorBars(line.label.c_str(), barX.data(), barY.data(), below.data(), above.data(),
                                  static_cast<int>(barX.size()));
    }
    ImPlot::EndPlot();

    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", conditionsText(contents_.results).c_str());
    ImGui::PopTextWrapPos();
    ImGui::SameLine();
    helpMarker(kPointHelp);
}

void ResultsChart::drawSweepTable(const metrics::Sweep& sweep)
{
    std::vector<double> base(sweep.x.size(), 1.0);
    if (normalize_) {
        const auto it = std::ranges::find(sweep.lines, baselineSeries_, &metrics::Sweep::Line::label);
        if (it != sweep.lines.end()) {
            for (std::size_t i = 0; i < sweep.x.size(); ++i) {
                const auto pt = it->points[i];
                const auto val = pt ? contents_.results[*pt].number(y_) : std::nullopt;
                base[i] = (val && *val > 0.0) ? *val : 0.0;
            }
        }
    }

    const auto cellVal = [&](const std::optional<std::size_t>& pt, std::size_t xi) -> std::optional<double> {
        if (!pt)
            return std::nullopt;
        const auto raw = contents_.results[*pt].number(y_);
        if (!raw)
            return std::nullopt;
        if (!normalize_)
            return *raw;
        return base[xi] > 0.0 ? std::optional(*raw / base[xi]) : std::nullopt;
    };

    if (ImGui::SmallButton("Copy Markdown")) {
        std::string md = std::format("| {} |", infoOf(y_).label);
        std::string sep = "|---|";
        for (double x : sweep.x) {
            md += std::format(" {:g} |", x);
            sep += "---:|";
        }
        md += "\n" + sep + "\n";
        for (const metrics::Sweep::Line& line : sweep.lines) {
            md += std::format("| {} |", line.label);
            for (std::size_t i = 0; i < line.points.size(); ++i) {
                const auto v = cellVal(line.points[i], i);
                md += std::format(" {} |", v ? formatMetric(y_, *v, normalize_) : std::string("-"));
            }
            md += "\n";
        }
        copyText(md, "Copied Markdown");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy CSV")) {
        std::string csv = csvEscape(infoOf(y_).label);
        for (double x : sweep.x)
            csv += std::format(",{:g}", x);
        csv += "\n";
        for (const metrics::Sweep::Line& line : sweep.lines) {
            csv += csvEscape(line.label);
            for (std::size_t i = 0; i < line.points.size(); ++i) {
                const auto v = cellVal(line.points[i], i);
                csv += ",";
                if (v)
                    csv += formatMetric(y_, *v, normalize_);
            }
            csv += "\n";
        }
        copyText(csv, "Copied CSV");
    }
    if (!copyNotice_.empty() && std::chrono::steady_clock::now() - copyNoticeTime_ < std::chrono::seconds(3)) {
        ImGui::SameLine();
        ImGui::TextColored(kGoodColor, "%s", copyNotice_.c_str());
    }

    const int columns = 1 + static_cast<int>(sweep.x.size());
    if (!ImGui::BeginTable("results_numbers", columns, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit))
        return;
    ImGui::TableSetupColumn(normalize_ ? "ratio" : infoOf(y_).label);
    std::vector<std::string> headings;
    for (double x : sweep.x)
        headings.push_back(std::format("{:g}", x));
    for (const std::string& heading : headings)
        ImGui::TableSetupColumn(heading.c_str());
    ImGui::TableHeadersRow();
    for (const metrics::Sweep::Line& line : sweep.lines) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(line.label.c_str());
        for (std::size_t i = 0; i < line.points.size(); ++i) {
            ImGui::TableNextColumn();
            const std::optional<double> value = cellVal(line.points[i], i);
            if (!value) {
                rightAligned("-", true);
                continue;
            }
            const metrics::BenchmarkResult& result = contents_.results[*line.points[i]];
            rightAligned(formatMetric(y_, *value, normalize_));
            const std::string details = std::format("{}\ntrace time {:.3f} ms, repeat medians {:.3f} to {:.3f} ms",
                                                    utf8(result.file.filename()), result.traceMs,
                                                    result.fastestRepeatMs, result.slowestRepeatMs);
            wrappedTooltip(details.c_str());
        }
    }
    ImGui::EndTable();
}

void ResultsChart::drawParetoMode()
{
    if (!ImGui::BeginTable("results_pareto_layout", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable))
        return;
    ImGui::TableSetupColumn("choices", ImGuiTableColumnFlags_WidthFixed, 250.0f);
    ImGui::TableSetupColumn("chart", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("table", ImGuiTableColumnFlags_WidthStretch, 2.2f);

    ImGui::TableNextColumn();
    drawChoices();
    const std::vector<metrics::ParetoPoint> points =
        metrics::computePareto(contents_.results, paretoX_, y_, held_, tracer_);

    // Plot column
    ImGui::TableNextColumn();
    const metrics::ResultNumberInfo& xInfo = infoOf(paretoX_);
    const metrics::ResultNumberInfo& yInfo = infoOf(y_);
    const std::string cornerHint =
        std::format("Better = {} + {}", xInfo.higherIsBetter ? "right" : "left", yInfo.higherIsBetter ? "up" : "down");

    std::vector<const metrics::ParetoPoint*> frontier;
    for (const metrics::ParetoPoint& p : points)
        if (p.onFrontier)
            frontier.push_back(&p);

    // Warn if any workload setting (model, camera, image, GPU) is left unheld: comparing points
    // across different workloads makes a Pareto frontier meaningless.
    std::string unheldWorkloads;
    for (const metrics::VaryingSetting& setting : varying_) {
        if (metrics::isWorkloadSetting(setting.name) && !held_.contains(setting.name)) {
            if (!unheldWorkloads.empty())
                unheldWorkloads += ", ";
            unheldWorkloads += setting.name;
        }
    }
    if (!unheldWorkloads.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kProblemColor,
                           "Mixing different %s values: pick one value on the left for a valid frontier.",
                           unheldWorkloads.c_str());
        ImGui::PopTextWrapPos();
    } else if (!frontier.empty()) {
        ImGui::TextDisabled("Frontier: %zu of %zu runs (%s; overlapping repeat ranges kept on frontier)",
                            frontier.size(), points.size(), cornerHint.c_str());
    }

    const float height = std::max(180.0f, ImGui::GetContentRegionAvail().y - 2.0f * ImGui::GetFrameHeightWithSpacing());
    const bool yIsTrace = y_ == metrics::ResultNumber::TraceMs;
    if (ImPlot::BeginPlot(std::format("{} vs {}", yInfo.label, xInfo.label).c_str(), ImVec2(-1.0f, height))) {
        double minX = std::numeric_limits<double>::infinity(), maxX = 0.0;
        double minY = std::numeric_limits<double>::infinity(), maxY = 0.0;
        for (const metrics::ParetoPoint& p : points) {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            const metrics::BenchmarkResult& r = contents_.results[p.resultIndex];
            minY = std::min(minY, yIsTrace ? r.fastestRepeatMs : p.y);
            maxY = std::max(maxY, yIsTrace ? r.slowestRepeatMs : p.y);
        }
        ImPlot::SetupAxes(xInfo.label, yInfo.label);
        if (!points.empty()) {
            const double spanX = std::max(maxX - minX, std::max(1.0, maxX * 0.1));
            const double spanY = std::max(maxY - minY, std::max(0.1, maxY * 0.1));
            ImPlot::SetupAxisLimits(ImAxis_X1, std::max(0.0, minX - 0.1 * spanX), maxX + 0.12 * spanX,
                                    ImPlotCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y1, std::max(0.0, minY - 0.1 * spanY), maxY + 0.12 * spanY,
                                    ImPlotCond_Always);
        }
        ImPlot::SetupLegend(ImPlotLocation_NorthEast, ImPlotLegendFlags_Outside);

        // Plot Pareto frontier line only when all workload settings are held constant.
        if (unheldWorkloads.empty() && frontier.size() >= 2) {
            std::vector<double> fx, fy;
            fx.reserve(frontier.size());
            fy.reserve(frontier.size());
            for (const metrics::ParetoPoint* p : frontier) {
                fx.push_back(p->x);
                fy.push_back(p->y);
            }
            ImPlot::SetNextLineStyle(ImVec4(0.44f, 0.84f, 0.56f, 0.85f), 2.0f);
            ImPlot::PlotLine("Pareto frontier", fx.data(), fy.data(), static_cast<int>(fx.size()));
        }

        // Scatter points grouped by tracer, with repeat-spread bars when Y is TraceMs.
        for (std::size_t ti = 0; ti < tracers_.size(); ++ti) {
            const std::string& t = tracers_[ti];
            std::vector<double> sx, sy, below, above;
            for (const metrics::ParetoPoint& p : points) {
                const metrics::BenchmarkResult& r = contents_.results[p.resultIndex];
                if (r.tracer == t) {
                    sx.push_back(p.x);
                    sy.push_back(p.y);
                    if (yIsTrace) {
                        below.push_back(std::max(0.0, p.y - r.fastestRepeatMs));
                        above.push_back(std::max(0.0, r.slowestRepeatMs - p.y));
                    }
                }
            }
            if (sx.empty())
                continue;
            ImPlot::SetNextMarkerStyle(kMarkers[ti % std::size(kMarkers)], 6.0f);
            ImPlot::PlotScatter(t.c_str(), sx.data(), sy.data(), static_cast<int>(sx.size()));
            if (yIsTrace)
                ImPlot::PlotErrorBars(t.c_str(), sx.data(), sy.data(), below.data(), above.data(),
                                      static_cast<int>(sx.size()));
        }

        // Highlight frontier points when comparing a single workload.
        if (unheldWorkloads.empty() && !frontier.empty()) {
            std::vector<double> fx, fy;
            for (const metrics::ParetoPoint* p : frontier) {
                fx.push_back(p->x);
                fy.push_back(p->y);
            }
            ImPlot::SetNextMarkerStyle(ImPlotMarker_Diamond, 8.0f, ImVec4(0.44f, 0.84f, 0.56f, 1.0f), 1.5f);
            ImPlot::PlotScatter("Frontier", fx.data(), fy.data(), static_cast<int>(fx.size()));
        }
        ImPlot::EndPlot();
    }
    ImGui::TextDisabled("%s (%s)", conditionsText(contents_.results).c_str(), cornerHint.c_str());

    // Table column (frontier first, then dominated points, with Markdown/CSV export).
    ImGui::TableNextColumn();
    std::vector<const metrics::ParetoPoint*> ordered;
    for (const metrics::ParetoPoint& p : points)
        if (p.onFrontier)
            ordered.push_back(&p);
    for (const metrics::ParetoPoint& p : points)
        if (!p.onFrontier)
            ordered.push_back(&p);

    if (ImGui::SmallButton("Copy Markdown")) {
        std::string md = std::format("| Run | {} | {} | Frontier |\n|---|---:|---:|---|\n", xInfo.label, yInfo.label);
        for (const metrics::ParetoPoint* p : ordered) {
            md += std::format("| {} | {} | {} | {} |\n", runSummary(contents_.results[p->resultIndex], varying_),
                              formatMetric(paretoX_, p->x, false), formatMetric(y_, p->y, false),
                              (unheldWorkloads.empty() && p->onFrontier) ? "frontier" : "");
        }
        copyText(md, "Copied Markdown");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy CSV")) {
        std::string csv = std::format("run,{},{},frontier\n", csvEscape(xInfo.label), csvEscape(yInfo.label));
        for (const metrics::ParetoPoint* p : ordered) {
            csv += std::format("{},{},{},{}\n", csvEscape(runSummary(contents_.results[p->resultIndex], varying_)),
                               formatMetric(paretoX_, p->x, false), formatMetric(y_, p->y, false),
                               (unheldWorkloads.empty() && p->onFrontier) ? "1" : "0");
        }
        copyText(csv, "Copied CSV");
    }
    if (!copyNotice_.empty() && std::chrono::steady_clock::now() - copyNoticeTime_ < std::chrono::seconds(3)) {
        ImGui::SameLine();
        ImGui::TextColored(kGoodColor, "%s", copyNotice_.c_str());
    }

    if (ImGui::BeginTable("pareto_table", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Configuration", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(xInfo.key, ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn(yInfo.key, ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (const metrics::ParetoPoint* p : ordered) {
            const metrics::BenchmarkResult& r = contents_.results[p->resultIndex];
            const bool isFrontier = unheldWorkloads.empty() && p->onFrontier;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string name = runSummary(r, varying_);
            if (isFrontier)
                ImGui::TextColored(kGoodColor, "%s", name.c_str());
            else
                ImGui::TextUnformatted(name.c_str());
            wrappedTooltip(std::format("{}\ntrace time {:.3f} ms (repeats {:.3f} to {:.3f} ms)",
                                       utf8(r.file.filename()), r.traceMs, r.fastestRepeatMs, r.slowestRepeatMs)
                               .c_str());
            ImGui::TableNextColumn();
            rightAligned(formatMetric(paretoX_, p->x, false));
            ImGui::TableNextColumn();
            rightAligned(formatMetric(y_, p->y, false));
            ImGui::TableNextColumn();
            if (isFrontier)
                ImGui::TextColored(kGoodColor, "frontier");
            else
                ImGui::TextDisabled("-");
        }
        ImGui::EndTable();
    }
    ImGui::EndTable();
}

void ResultsChart::drawBarsMode()
{
    if (!ImGui::BeginTable("results_bars_layout", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable))
        return;
    ImGui::TableSetupColumn("choices", ImGuiTableColumnFlags_WidthFixed, 250.0f);
    ImGui::TableSetupColumn("chart", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("numbers", ImGuiTableColumnFlags_WidthStretch, 2.0f);

    ImGui::TableNextColumn();
    drawChoices();
    const metrics::CategorySweep sweep =
        metrics::makeCategorySweep(contents_.results, {barXSetting_, held_, split_, tracer_});
    if (normalize_ && !sweep.series.empty()) {
        if (std::ranges::none_of(sweep.series, [&](const auto& s) { return s.label == baselineSeries_; }))
            baselineSeries_ = sweep.series.front().label;
        rowLabel("baseline");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##bar_baseline", baselineSeries_.c_str())) {
            for (const auto& s : sweep.series)
                if (ImGui::Selectable(s.label.c_str(), s.label == baselineSeries_))
                    baselineSeries_ = s.label;
            ImGui::EndCombo();
        }
    }

    ImGui::TableNextColumn();
    drawBarChart(sweep);
    ImGui::TableNextColumn();
    drawBarTable(sweep);
    for (const metrics::CategorySweep::Conflict& c : sweep.conflicts) {
        ImGui::TextColored(kProblemColor, "%s at %s = %s: %zu files, skipped", c.series.c_str(), barXSetting_.c_str(),
                           c.category.c_str(), c.files.size());
    }
    ImGui::EndTable();
}

void ResultsChart::drawBarChart(const metrics::CategorySweep& sweep)
{
    const float height = std::max(180.0f, ImGui::GetContentRegionAvail().y - 2.0f * ImGui::GetFrameHeightWithSpacing());
    const metrics::ResultNumberInfo& y = infoOf(y_);
    const std::size_t nCats = sweep.categories.size();
    const std::size_t nSeries = sweep.series.size();

    std::vector<double> base(nCats, 1.0);
    if (normalize_) {
        const auto it = std::ranges::find(sweep.series, baselineSeries_, &metrics::CategorySweep::Series::label);
        if (it != sweep.series.end()) {
            for (std::size_t i = 0; i < nCats; ++i) {
                const auto pt = it->points[i];
                const auto val = pt ? contents_.results[*pt].number(y_) : std::nullopt;
                base[i] = (val && *val > 0.0) ? *val : 0.0;
            }
        }
    }

    const std::string title = normalize_ ? std::format("{} (vs {})", y.label, baselineSeries_) : std::string(y.label);
    if (!ImPlot::BeginPlot(title.c_str(), ImVec2(-1.0f, height)))
        return;

    std::vector<double> ticks(nCats);
    std::vector<const char*> tickLabels;
    tickLabels.reserve(nCats);
    for (std::size_t i = 0; i < nCats; ++i) {
        ticks[i] = static_cast<double>(i);
        tickLabels.push_back(sweep.categories[i].c_str());
    }

    double highest = 0.0;
    for (const auto& s : sweep.series) {
        for (std::size_t i = 0; i < nCats; ++i) {
            if (!s.points[i])
                continue;
            const auto raw = contents_.results[*s.points[i]].number(y_);
            if (!raw)
                continue;
            const double v = normalize_ ? (base[i] > 0.0 ? *raw / base[i] : 0.0) : *raw;
            highest = std::max(highest, v);
        }
    }

    ImPlot::SetupAxes(barXSetting_.c_str(), normalize_ ? "ratio (x baseline)" : y.label);
    if (!ticks.empty()) {
        ImPlot::SetupAxisTicks(ImAxis_X1, ticks.data(), static_cast<int>(ticks.size()), tickLabels.data());
        ImPlot::SetupAxisLimits(ImAxis_X1, -0.6, static_cast<double>(nCats) - 0.4, ImPlotCond_Always);
    }
    ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, highest > 0.0 ? 1.15 * highest : 1.0, ImPlotCond_Always);
    ImPlot::SetupLegend(ImPlotLocation_NorthEast, ImPlotLegendFlags_Outside);

    const double groupWidth = 0.72;
    const double barWidth = nSeries > 0 ? groupWidth / static_cast<double>(nSeries) : 0.5;
    for (std::size_t si = 0; si < nSeries; ++si) {
        const auto& s = sweep.series[si];
        std::vector<double> xs, ys;
        const double offset = -0.5 * groupWidth + (static_cast<double>(si) + 0.5) * barWidth;
        for (std::size_t ci = 0; ci < nCats; ++ci) {
            if (!s.points[ci])
                continue;
            const auto raw = contents_.results[*s.points[ci]].number(y_);
            if (!raw)
                continue;
            const double v = normalize_ ? (base[ci] > 0.0 ? *raw / base[ci] : 0.0) : *raw;
            xs.push_back(static_cast<double>(ci) + offset);
            ys.push_back(v);
        }
        if (!xs.empty())
            ImPlot::PlotBars(s.label.c_str(), xs.data(), ys.data(), static_cast<int>(xs.size()), barWidth * 0.92);
    }
    ImPlot::EndPlot();

    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", conditionsText(contents_.results).c_str());
    ImGui::PopTextWrapPos();
    ImGui::SameLine();
    helpMarker(kPointHelp);
}

void ResultsChart::drawBarTable(const metrics::CategorySweep& sweep)
{
    const std::size_t nCats = sweep.categories.size();
    std::vector<double> base(nCats, 1.0);
    if (normalize_) {
        const auto it = std::ranges::find(sweep.series, baselineSeries_, &metrics::CategorySweep::Series::label);
        if (it != sweep.series.end()) {
            for (std::size_t i = 0; i < nCats; ++i) {
                const auto pt = it->points[i];
                const auto val = pt ? contents_.results[*pt].number(y_) : std::nullopt;
                base[i] = (val && *val > 0.0) ? *val : 0.0;
            }
        }
    }
    const auto cellVal = [&](const std::optional<std::size_t>& pt, std::size_t ci) -> std::optional<double> {
        if (!pt)
            return std::nullopt;
        const auto raw = contents_.results[*pt].number(y_);
        if (!raw)
            return std::nullopt;
        if (!normalize_)
            return *raw;
        return base[ci] > 0.0 ? std::optional(*raw / base[ci]) : std::nullopt;
    };

    if (ImGui::SmallButton("Copy Markdown")) {
        std::string md = std::format("| {} |", infoOf(y_).label);
        std::string sep = "|---|";
        for (const std::string& cat : sweep.categories) {
            md += std::format(" {} |", cat);
            sep += "---:|";
        }
        md += "\n" + sep + "\n";
        for (const auto& s : sweep.series) {
            md += std::format("| {} |", s.label);
            for (std::size_t i = 0; i < nCats; ++i) {
                const auto v = cellVal(s.points[i], i);
                md += std::format(" {} |", v ? formatMetric(y_, *v, normalize_) : std::string("-"));
            }
            md += "\n";
        }
        copyText(md, "Copied Markdown");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy CSV")) {
        std::string csv = csvEscape(infoOf(y_).label);
        for (const std::string& cat : sweep.categories)
            csv += "," + csvEscape(cat);
        csv += "\n";
        for (const auto& s : sweep.series) {
            csv += csvEscape(s.label);
            for (std::size_t i = 0; i < nCats; ++i) {
                const auto v = cellVal(s.points[i], i);
                csv += ",";
                if (v)
                    csv += formatMetric(y_, *v, normalize_);
            }
            csv += "\n";
        }
        copyText(csv, "Copied CSV");
    }
    if (!copyNotice_.empty() && std::chrono::steady_clock::now() - copyNoticeTime_ < std::chrono::seconds(3)) {
        ImGui::SameLine();
        ImGui::TextColored(kGoodColor, "%s", copyNotice_.c_str());
    }

    const int columns = 1 + static_cast<int>(nCats);
    if (!ImGui::BeginTable("bar_numbers", columns, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit))
        return;
    ImGui::TableSetupColumn(normalize_ ? "ratio" : infoOf(y_).label);
    for (const std::string& cat : sweep.categories)
        ImGui::TableSetupColumn(cat.c_str());
    ImGui::TableHeadersRow();
    for (const auto& s : sweep.series) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.label.c_str());
        for (std::size_t i = 0; i < nCats; ++i) {
            ImGui::TableNextColumn();
            const auto v = cellVal(s.points[i], i);
            if (!v) {
                rightAligned("-", true);
                continue;
            }
            const metrics::BenchmarkResult& r = contents_.results[*s.points[i]];
            rightAligned(formatMetric(y_, *v, normalize_));
            const std::string details =
                std::format("{}\ntrace time {:.3f} ms, repeat medians {:.3f} to {:.3f} ms", utf8(r.file.filename()),
                            r.traceMs, r.fastestRepeatMs, r.slowestRepeatMs);
            wrappedTooltip(details.c_str());
        }
    }
    ImGui::EndTable();
}

} // namespace thesis::app
