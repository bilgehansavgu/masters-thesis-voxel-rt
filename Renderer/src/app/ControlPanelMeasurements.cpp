// The Measurements window, under the image: live timing of the tracers, the work of the rays,
// the comparison at a fixed view, the memory of the scene, and the command of the frame. The
// times here are live numbers of the window; thesis numbers come from --benchmark.

#include "ControlPanel.h"

#include "PanelWidgets.h"
#include "PathText.h"

#include <imgui.h>

#include "thesis/shared/Hit.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace thesis::app {

namespace {

// How a number of the Scene tab reads.
enum class FigureKind { Text, Count, Bytes, Milliseconds, Percent, Decimal };

// One row of the Scene tab: a number, or a text such as the voxelization rule.
struct Figure {
    std::string label;
    FigureKind kind = FigureKind::Count;
    double value = 0.0;
    std::string text; // the row of a FigureKind::Text
    bool total = false;
    std::string tip;
};

// One table of the Scene tab.
struct FigureSection {
    std::string title;
    std::string tip;
    std::vector<Figure> rows;
    bool partsOfWhole = false; // the rows split `whole`: the table shows the share of each
    double whole = 0.0;
};

// A number of an encoding's statistics: every digit if it is whole, else three significant ones.
std::string statisticText(double value)
{
    if (value >= 0.0 && value < 1e18 && value == std::floor(value))
        return groupedDigits(static_cast<std::uint64_t>(value));
    return std::format("{:.3g}", value);
}

std::string figureText(FigureKind kind, double value)
{
    switch (kind) {
    case FigureKind::Text:
        return {};
    case FigureKind::Count:
        return statisticText(value);
    case FigureKind::Bytes:
        return formatBytes(static_cast<std::uint64_t>(value));
    case FigureKind::Milliseconds:
        return std::format("{:.0f} ms", value);
    case FigureKind::Percent:
        return std::format("{:.1f} %", value);
    case FigureKind::Decimal:
        return std::format("{:.2f}", value);
    }
    return {};
}

std::string figureText(const Figure& figure)
{
    return figure.kind == FigureKind::Text ? figure.text : figureText(figure.kind, figure.value);
}

Figure textFigure(std::string label, std::string text, std::string tip = {})
{
    return {std::move(label), FigureKind::Text, 0.0, std::move(text), false, std::move(tip)};
}

Figure numberFigure(std::string label, FigureKind kind, double value, std::string tip = {})
{
    return {std::move(label), kind, value, {}, false, std::move(tip)};
}

// The rows of an encoding's statistics table (StatisticsTable.h).
void addStatisticRows(FigureSection& section, const encoding::StatisticsTable& table,
                      std::span<const std::string_view> leaveOut = {})
{
    for (const encoding::StatisticsTable::Row& row : table.rows) {
        if (std::find(leaveOut.begin(), leaveOut.end(), row.key) != leaveOut.end())
            continue;
        Figure figure = numberFigure(row.label, FigureKind::Count, row.value);
        figure.total = row.total;
        section.rows.push_back(std::move(figure));
    }
}

// The voxel file of the scene on screen, or the name of the scene without a file (the box field).
// Not the model name inside the file: two voxelizations of one mesh share it.
std::string sceneFile(const PanelFacts& facts)
{
    if (facts.model < facts.models.size() && !facts.models[facts.model].empty())
        return utf8(facts.models[facts.model].filename());
    return facts.sceneName;
}

// The tables of the Scene tab: the model, the encoded scene, then the statistics and the analysis
// of the encoding. The window names no encoding: the tables come from the JSON of each.
std::vector<FigureSection> sceneSections(const PanelFacts& facts)
{
    std::vector<FigureSection> sections;

    FigureSection model{"Model", "The voxel file: the mesh it was voxelized from, and the voxel grid.", {}, false, 0.0};
    model.rows.push_back(textFigure("File", sceneFile(facts)));
    if (facts.source) {
        const PanelFacts::ModelSource& source = *facts.source;
        if (!source.mesh.empty())
            model.rows.push_back(textFigure("Mesh", source.mesh, "The triangle mesh the voxel file was made from."));
        if (source.triangles > 0)
            model.rows.push_back(numberFigure("Triangles", FigureKind::Count, static_cast<double>(source.triangles)));
        if (!source.rule.empty())
            model.rows.push_back(textFigure(
                "Voxelization rule", source.rule,
                "sampled: Reichl et al. 2012. A line through the centre of every grid column, along each axis; a "
                "voxel is filled where a line crosses a triangle.\nconservative: every voxel that a triangle "
                "touches is filled."));
        if (source.resolution > 0)
            model.rows.push_back(numberFigure("Resolution", FigureKind::Count, source.resolution,
                                              "Voxels along the longest axis of the mesh."));
        model.rows.push_back(textFigure("Grid",
                                        std::format("{} x {} x {}", source.grid.x, source.grid.y, source.grid.z),
                                        "Voxels along x, y and z."));
    }
    if (facts.voxelCount > 0)
        model.rows.push_back(numberFigure("Voxels", FigureKind::Count, static_cast<double>(facts.voxelCount),
                                          "Filled voxels of the model."));
    if (facts.loadMilliseconds > 0.0)
        model.rows.push_back(numberFigure("Load", FigureKind::Milliseconds, facts.loadMilliseconds,
                                          "Time to read the voxel file into memory."));
    sections.push_back(std::move(model));

    FigureSection scene{"Encoded scene",
                        "What the GPU gets: one primitive per brick (or per leaf), in the buffers of the encoding.",
                        {},
                        false,
                        0.0};
    if (!facts.encodings.empty())
        scene.rows.push_back(textFigure("Encoding", facts.encodingChoices.describe(facts.encoding),
                                        facts.encodings.at(facts.encoding).description));
    if (facts.brickSize > 0) {
        scene.rows.push_back(numberFigure("Brick size", FigureKind::Count, facts.brickSize, "Voxels along one side."));
        scene.rows.push_back(
            textFigure("Leaf size", facts.leafSize == 0 ? std::string("whole brick") : std::to_string(facts.leafSize),
                       "Voxels along one side of the cube that one primitive covers. Whole brick: "
                       "one primitive per brick, as in Reichl et al. 2012."));
        scene.rows.push_back(
            numberFigure("Bricks", FigureKind::Count, static_cast<double>(facts.brickCount), "Bricks with a voxel."));
    }
    scene.rows.push_back(numberFigure(facts.brickSize > 0 ? "Primitives" : "Boxes", FigureKind::Count,
                                      facts.primitiveCount,
                                      "Boxes the search structures see: one per brick with a voxel, or one per "
                                      "non-empty leaf."));
    if (facts.voxelCount > 0 && facts.brickCount > 0 && facts.brickSize > 0) {
        const double brickVoxels = std::pow(static_cast<double>(facts.brickSize), 3.0);
        scene.rows.push_back(numberFigure("Filled", FigureKind::Percent,
                                          100.0 * static_cast<double>(facts.voxelCount) /
                                              (static_cast<double>(facts.brickCount) * brickVoxels),
                                          "Voxels / (bricks x brick size^3). The rest of each brick is empty space."));
    }
    scene.rows.push_back(numberFigure("Scene memory", FigureKind::Bytes, static_cast<double>(facts.sceneBytes),
                                      "All buffers of the encoded scene on the GPU (Memory tab)."));
    if (facts.voxelCount > 0)
        scene.rows.push_back(
            numberFigure("Bits per voxel", FigureKind::Decimal,
                         8.0 * static_cast<double>(facts.sceneBytes) / static_cast<double>(facts.voxelCount),
                         "Scene memory x 8 / voxels."));
    if (facts.encodeMilliseconds > 0.0)
        scene.rows.push_back(numberFigure("Encode", FigureKind::Milliseconds, facts.encodeMilliseconds,
                                          "CPU time to encode the model."));

    static constexpr std::string_view kTip =
        "Statistics of the encoding: the same numbers as thesis_model report and scene.statistics in a benchmark "
        "results file.";
    static constexpr std::array<std::string_view, 3> kShownAbove = {"bricks", "voxels", "brick_size"};
    // The plain numbers of the encoding join the encoded scene, without the ones it shows already.
    for (const encoding::StatisticsTable& table : facts.encodingStatistics)
        if (table.title.empty())
            addStatisticRows(scene, table, kShownAbove);
    sections.push_back(std::move(scene));
    for (const encoding::StatisticsTable& table : facts.encodingStatistics) {
        if (table.title.empty())
            continue;
        FigureSection section{table.title, std::string(kTip), {}, table.partsOfWhole, table.whole()};
        addStatisticRows(section, table);
        sections.push_back(std::move(section));
    }

    for (const encoding::StatisticsTable& table : facts.encodingAnalysis) {
        FigureSection section{table.title.empty() ? std::string("Analysis") : table.title,
                              "Analysis of the encoding: numbers too slow for every encode, such as what another "
                              "design choice would cost. Same as \"analysis\" in thesis_model report.",
                              {},
                              table.partsOfWhole,
                              table.whole()};
        addStatisticRows(section, table);
        sections.push_back(std::move(section));
    }
    return sections;
}

// Where the reference keeps the number of one row: "<section>/<row>".
std::string referenceKey(const FigureSection& section, const Figure& figure)
{
    return section.title + "/" + figure.label;
}

// "2.0 %": the share of `part` in `whole`; "-" without a whole.
std::string shareText(std::uint64_t part, std::uint64_t whole)
{
    return whole == 0 ? std::string("-")
                      : std::format("{:.1f} %", 100.0 * static_cast<double>(part) / static_cast<double>(whole));
}

} // namespace

void ControlPanel::drawMeasurements()
{
    if (!ImGui::BeginTabBar("measurements"))
        return;
    // Quick timing brings its tab to the front while it runs.
    if (measuring())
        wantedTab_ = MeasurementsTab::Timing;
    struct Tab {
        MeasurementsTab tab;
        const char* name;
        void (ControlPanel::*draw)();
    };
    static constexpr std::array<Tab, kMeasurementsTabs> kTabs = {{
        {MeasurementsTab::Timing, "Timing", &ControlPanel::drawTiming},
        {MeasurementsTab::WorkPerRay, "Work per ray", &ControlPanel::drawWorkSummary},
        {MeasurementsTab::CompareView, "Compare view", &ControlPanel::drawComparison},
        {MeasurementsTab::Scene, "Scene", &ControlPanel::drawScene},
        {MeasurementsTab::Tracers, "Tracers", &ControlPanel::drawTracerFacts},
        {MeasurementsTab::Memory, "Memory", &ControlPanel::drawMemory},
        {MeasurementsTab::Command, "Command", &ControlPanel::drawCommand},
        {MeasurementsTab::Results, "Results", &ControlPanel::drawResults},
    }};
    for (const Tab& tab : kTabs) {
        if (ImGui::BeginTabItem(tab.name, nullptr, wantedTab_ == tab.tab ? ImGuiTabItemFlags_SetSelected : 0)) {
            (this->*tab.draw)();
            ImGui::EndTabItem();
        }
    }
    wantedTab_.reset();
    ImGui::EndTabBar();
}

void ControlPanel::keepSceneReference()
{
    SceneReference reference;
    reference.label = sceneFile(facts_);
    if (!facts_.encodings.empty())
        reference.label += std::format(", {}, {}", facts_.encodingChoices.describe(facts_.encoding), bricksText());
    for (const FigureSection& section : sceneSections(facts_))
        for (const Figure& figure : section.rows)
            reference.values[referenceKey(section, figure)] = {
                figure.kind == FigureKind::Text ? std::nullopt : std::optional<double>(figure.value),
                figureText(figure)};
    sceneReference_ = std::move(reference);
}

void ControlPanel::drawTiming()
{
    // The quick timing table on the left, the stages of the frame on screen on the right.
    if (!ImGui::BeginTable("timing layout", 2, ImGuiTableFlags_SizingStretchProp))
        return;
    ImGui::TableSetupColumn("tracers", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("frame", ImGuiTableColumnFlags_WidthStretch, 1.4f);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();

    const std::optional<double> floor = floorMilliseconds();
    const double rays = static_cast<double>(facts_.width) * facts_.height;
    bool anyFromNewShader = false;
    if (ImGui::BeginTable("tracers", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Tracer", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Trace ms", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Mrays/s", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Above baseline ms", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Build", ImGuiTableColumnFlags_WidthFixed);
        static constexpr std::array<const char*, 5> kTimingHeaders = {
            "Search structure and tracing backend. Click a row to switch active tracer; hover a row for details.",
            "Median GPU trace time over 60 frames at the current camera (after 10 skipped frames).\n"
            "* = shader ran < 7 s (warm-up incomplete, time may be inflated). Live window number; thesis results come "
            "from --benchmark.",
            "Throughput in millions of primary rays traced per second (width x height / trace time).",
            "Trace ms minus the memory baseline time.\n"
            "Rough hint only: never divide two differences, because GPUs overlap ray/hit memory traffic with "
            "traversal work.",
            "One-time acceleration structure build time for this scene (on CPU or GPU).",
        };
        tableHeadersWithTooltips(kTimingHeaders);
        for (std::size_t i = 0; i < facts_.tracers.size(); ++i) {
            const PanelFacts::Tracer& tracer = facts_.tracers[i];
            const TraceTime& time = traceTimes_[i];
            const bool current = time.cameraVersion == cameraVersion_;
            const bool valid = time.cameraVersion != 0;
            const bool trusted = valid && current && !time.fromNewShader;
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            if (ImGui::Selectable(tracerLabel(tracer.name), i == activeTracer_, ImGuiSelectableFlags_SpanAllColumns) &&
                !measuring())
                selectTracer(i);
            drawTracerTooltip(tracer);

            ImGui::TableNextColumn();
            if (!valid)
                ImGui::TextDisabled("-");
            else if (trusted)
                ImGui::Text("%.3f", time.milliseconds);
            else
                ImGui::TextDisabled("%.3f%s", time.milliseconds, time.fromNewShader ? " *" : " (old view)");
            anyFromNewShader = anyFromNewShader || (valid && time.fromNewShader);

            ImGui::TableNextColumn();
            if (valid && time.milliseconds > 0.0)
                (trusted ? ImGui::Text : ImGui::TextDisabled)("%.0f", rays / (time.milliseconds * 1e3));
            else
                ImGui::TextDisabled("-");

            ImGui::TableNextColumn();
            if (tracer.findsHits && floor && valid && !time.fromNewShader)
                (trusted ? ImGui::Text : ImGui::TextDisabled)("%.3f", time.milliseconds - *floor);
            else
                ImGui::TextDisabled("-");

            ImGui::TableNextColumn();
            if (tracer.buildMilliseconds > 0.0)
                ImGui::TextDisabled("%.1f ms %s", tracer.buildMilliseconds, tracer.buildOnCpu ? "CPU" : "GPU");
            else
                ImGui::TextDisabled("-");
        }
        ImGui::EndTable();
    }

    if (measuring()) {
        const std::size_t tracer = measurement_->tracer;
        ImGui::Text("Measuring %s (%zu of %zu)", tracerLabel(facts_.tracers.at(tracer).name), tracer + 1,
                    facts_.tracers.size());
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop")) {
            stopMeasuring();
        } else if (shaderIsNew(tracer)) {
            ImGui::SameLine();
            ImGui::TextDisabled("new shader: %.0f s warm-up left", kNewShaderSeconds - shaderSeconds(tracer));
        }
    } else if (!windowFocused_) {
        ImGui::TextDisabled("Window in the background: timing paused.");
    } else if (ImGui::Button("Quick timing (M)")) {
        measureAll();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("window numbers, not thesis numbers");
    helpMarker("Quick timing runs each tracer for 60 frames at this camera, after 10 frames and a warm-up of a new "
               "shader, and shows the median. * : the shader ran less than 7 s, so the time is too high. Old view: "
               "the camera moved since. Above baseline: minus the time of the baseline tracer, a hint only. Thesis "
               "numbers come from --benchmark.");
    if (anyFromNewShader)
        ImGui::TextDisabled("* new shader: time too high");
    if (vsyncWaits_) {
        ImGui::TextColored(kProblemColor, "vsync on: low GPU clock, ranking unreliable");
        helpMarker("With vsync the GPU idles between frames and lowers its clock (about 800 MHz instead of about "
                   "2500 MHz on a laptop GPU), and the clock drifts while each tracer is timed. Turn Vsync off in "
                   "Settings, Output, before Quick timing.");
    }

    ImGui::TableNextColumn();
    ImGui::TextDisabled("Frame on screen");
    if (ImGui::BeginTable("stages", 2)) {
        const auto row = [](const char* stage, double milliseconds, const char* tip) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Selectable(stage, false, ImGuiSelectableFlags_SpanAllColumns);
            wrappedTooltip(tip, stage);
            ImGui::TableNextColumn();
            ImGui::Text("%8.3f ms", milliseconds);
        };
        row("Ray generation", rayGenerationMs_.value,
            "Compute pass generating primary camera rays into the GPU ray buffer (32 B/ray).");
        row("Trace", traceMs_.value,
            "Active tracer pass reading rays and writing closest hits (16 B/hit). Runs the counting shader when a "
            "work view or ray inspector is active.");
        row("Shading", shadingMs_.value,
            "Resolve pass converting hits (or per-ray work counts) into the displayed RGBA image.");
        ImGui::EndTable();
    }
    ImGui::TextDisabled("%s", lastFrameCounted_ ? "trace: counting shader" : "trace: timed shader");
    ImGui::EndTable();
}

void ControlPanel::drawWorkSummary()
{
    if (!resolve::showsWork(shading_.mode)) {
        ImGui::TextDisabled("Choose a work view (6 to =, C) in Output.");
        return;
    }
    if (!workSummary_ || workSummary_->rays() == 0) {
        ImGui::TextDisabled("Comes with the next frames.");
        return;
    }
    const RayWorkSummary& summary = *workSummary_;
    if (!ImGui::BeginTable("work layout", 2, ImGuiTableFlags_SizingStretchProp))
        return;
    ImGui::TableSetupColumn("table", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("histogram", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Text("%.1f %% of the rays hit",
                100.0 * static_cast<double>(summary.raysWithHit()) / static_cast<double>(summary.rays()));
    helpMarker("Over the frame on screen, about once a second. Thesis numbers come from --benchmark "
               "(summary.ray_work). p99: 99 % of the rays with work stay at or below it. Warp use: the work of all "
               "rays divided by the work their warps were busy for (warp size x the largest count of each warp); "
               "100 % means no ray waited for another. Click a row for its histogram; the arrow opens the inspector "
               "on the ray with the most.");
    const RayWorkSummary::Means all = summary.meanPerRay();
    const RayWorkSummary::Means hit = summary.meanPerRayWithHit();
    const core::RayWork& most = summary.most();
    const bool warps = summary.warpSize() > 0;
    // The histogram of the chosen counter, or of the primitive tests (every tracer that counts
    // work counts them) while the active tracer does not report the chosen one. The choice stays
    // for the next tracer that reports it.
    const WorkCounter shown = activeTracerCounts(histogramCounter_) ? histogramCounter_ : WorkCounter::PrimitiveTests;
    if (ImGui::BeginTable("work", warps ? 9 : 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Per ray", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("All rays", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("With hit", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("p50", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("p90", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("p99", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Most", ImGuiTableColumnFlags_WidthFixed);
        if (warps)
            ImGui::TableSetupColumn("Warp use", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        const std::string warpUseTip = std::format(
            "sum(ray work) / sum({0} x warp_max) across all warps.\n"
            "100% means every ray in a warp finished together with zero tail wait; lower values mean warp divergence "
            "(fast rays waiting idle while one slow ray keeps the {0}-lane warp busy).",
            facts_.warpSize);
        std::vector<const char*> workHeaders = {
            "Work counter recorded by the counting shader. Click a row to plot its log2 distribution histogram on the "
            "right.",
            "Arithmetic mean across every pixel in the frame (hits and background misses).",
            "Arithmetic mean across hitting rays only, ignoring empty background pixels.",
            "Median among rays with count > 0: half of the active rays do this much work or less.",
            "90th percentile among rays with count > 0: 90% of active rays do this much work or less.",
            "99th percentile among rays with count > 0: 99% of active rays do this much work or less.",
            "Highest count of any single ray in the frame. Click the right arrow to inspect its exact walk.",
        };
        if (warps)
            workHeaders.push_back(warpUseTip.c_str());
        workHeaders.push_back("Open the Ray Inspector on the single costliest ray for each counter.");
        tableHeadersWithTooltips(workHeaders);
        const auto row = [&](const char* name, WorkCounter counter, double perRay, double perHit, std::uint32_t largest,
                             const char* tip) {
            ImGui::PushID(static_cast<int>(counter));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(name, shown == counter,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
                histogramCounter_ = counter;
            wrappedTooltip(tip, name, "Click row to plot its log2 histogram.");
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", perRay);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", perHit);
            for (const double q : {0.5, 0.9, 0.99}) {
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(resolve::formatCount(summary.percentile(counter, q)).c_str());
            }
            ImGui::TableNextColumn();
            ImGui::Text("%u", largest);
            if (warps) {
                ImGui::TableNextColumn();
                if (const std::optional<double> use = summary.warpUse(counter))
                    ImGui::Text("%.0f %%", 100.0 * *use);
                else
                    ImGui::TextDisabled("-");
            }
            ImGui::TableNextColumn();
            const bool current = costliestIsCurrent();
            ImGui::BeginDisabled(largest == 0 || !current);
            if (ImGui::ArrowButton("costliest", ImGuiDir_Right))
                inspectCostliest(counter);
            ImGui::EndDisabled();
            if (!current) {
                wrappedTooltipWhenDisabled(
                    "The camera moved since these counts were captured; the next summary arrives within a second.");
            } else if (largest == 0) {
                wrappedTooltipWhenDisabled("Zero count for every ray in this frame; no ray to inspect.");
            } else {
                const std::string tipText = std::format("Inspect the single ray with the highest count ({}).", largest);
                wrappedTooltipWhenDisabled(tipText.c_str());
            }
            ImGui::PopID();
        };
        const PanelFacts::Tracer& active = facts_.tracers.at(activeTracer_);
        const std::string structureTip =
            active.structureStep.empty()
                ? std::string("Outer search structure steps read by the ray before or between brick tests.")
                : std::format("Outer search structure steps read by the ray ({}).", active.structureStep);
        if (activeTracerCounts(WorkCounter::StructureSteps))
            row("Search structure steps", WorkCounter::StructureSteps, all.structureSteps, hit.structureSteps,
                most.structureSteps, structureTip.c_str());
        row("Primitive tests", WorkCounter::PrimitiveTests, all.primitiveTests, hit.primitiveTests, most.primitiveTests,
            "Primitive AABB candidates (bricks, or leaf boxes with leaves) handed by the outer search structure to "
            "the brick intersection test.");
        row("Mipmap cells read", WorkCounter::MipmapCells, all.mipmapCells, hit.mipmapCells, most.mipmapCells,
            "16-bit [min, max] height pyramid cells read while traversing bricks. Always 0 when mipmap skipping is "
            "off.");
        row("  skipped squares", WorkCounter::MipmapSkips, all.mipmapSkips, hit.mipmapSkips, most.mipmapSkips,
            "Number of 2^L x 2^L column squares jumped over in one step because the ray passed outside their [min, "
            "max] height range.");
        row("Cells visited", WorkCounter::Cells, all.cells, hit.cells, most.cells,
            "2D columns stepped through inside bricks during traversal.");
        row("Runs tested", WorkCounter::Runs, all.runs, hit.runs, most.runs,
            "16-bit RLE spans (start + length) tested in columns with 2+ voxels. Always 0 on single-voxel columns "
            "and encodings without runs.");
        if (activeTracerCounts(WorkCounter::Cycles))
            row("GPU clock cycles", WorkCounter::Cycles, all.cycles, hit.cycles, most.cycles,
                "SM clock cycles from ray start to warp completion (counting shader). Reflects true warp tail cost "
                "for visual diagnosis.");
        ImGui::EndTable();
    }
    // The splits of the rays: by the cell kind at the hit and by the largest square skipped.
    const auto& cells = summary.hitsByCellKind();
    const std::uint64_t hitsInCells =
        cells[THESIS_HIT_CELL_HEIGHT] + cells[THESIS_HIT_CELL_ONE_RUN] + cells[THESIS_HIT_CELL_SEVERAL_RUNS];
    const bool skips = most.skippedLevels != 0;
    if ((hitsInCells > 0 || skips) &&
        ImGui::BeginTable("ray splits", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_BordersInnerV)) {
        if (hitsInCells > 0) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("Cell kind at the hit");
            wrappedTooltip("Share of the rays with a hit, by the cell that holds the hit voxel: a height cell (one "
                           "voxel in the column), a pointer cell with one run, or with several runs. View 9 shows it "
                           "per pixel.",
                           "Cell kind at the hit");
            ImGui::TableNextColumn();
            ImGui::Text("height %s   one run %s   several runs %s",
                        shareText(cells[THESIS_HIT_CELL_HEIGHT], hitsInCells).c_str(),
                        shareText(cells[THESIS_HIT_CELL_ONE_RUN], hitsInCells).c_str(),
                        shareText(cells[THESIS_HIT_CELL_SEVERAL_RUNS], hitsInCells).c_str());
        }
        if (skips) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("Largest square skipped");
            wrappedTooltip("Share of all rays, by the largest mipmap square the ray skipped in one step. View = shows "
                           "it per pixel.",
                           "Largest square skipped");
            ImGui::TableNextColumn();
            std::string text;
            const auto& byLevel = summary.raysByLargestSkip();
            for (std::size_t level = 0; level < byLevel.size(); ++level) {
                if (byLevel[level] == 0)
                    continue;
                const std::string share = shareText(byLevel[level], summary.rays());
                text += level == 0 ? std::format("none {}", share) : std::format("   {0}x{0} {1}", 1u << level, share);
            }
            wrapped(text);
        }
        ImGui::EndTable();
    }
    ImGui::TableNextColumn();
    drawHistogram(shown);
    ImGui::EndTable();
}

bool ControlPanel::activeTracerCounts(WorkCounter counter) const
{
    const PanelFacts::Tracer& tracer = facts_.tracers.at(activeTracer_);
    if (counter == WorkCounter::StructureSteps)
        return tracer.countsStructureSteps;
    if (counter == WorkCounter::Cycles)
        return tracer.countsCycles;
    return tracer.countsWork;
}

void ControlPanel::drawHistogram(WorkCounter counter)
{
    // Rays by the count of `counter`, one bar per power of two (0, 1, 2-3, 4-7, ...), rays with a
    // hit below and rays without a hit on top. The height is log10(1 + rays): the few costly rays stay
    // visible next to the many cheap ones.
    const RayWorkSummary& summary = *workSummary_;
    const auto misses = summary.octaves(counter, false);
    const auto hits = summary.octaves(counter, true);
    std::size_t last = 0;
    std::uint64_t tallest = 1;
    for (std::size_t k = 0; k < misses.size(); ++k) {
        if (misses[k] + hits[k] > 0)
            last = k;
        tallest = std::max(tallest, misses[k] + hits[k]);
    }
    static constexpr const char* kNames[] = {"Search structure steps", "Primitive tests", "Mipmap cells read",
                                             "Skipped squares",        "Cells visited",   "Runs tested",
                                             "GPU clock cycles"};
    ImGui::TextUnformatted(kNames[static_cast<std::size_t>(counter)]);
    ImGui::SameLine();
    ImGui::TextDisabled("rays per count (log)");
    const ImU32 missColor = IM_COL32(110, 140, 190, 255);
    const ImU32 hitColor = ImGui::ColorConvertFloat4ToU32(kHighlightColor);
    ImGui::SameLine();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(hitColor), "hit");
    ImGui::SameLine();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(missColor), "miss");

    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float width = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    const float height = std::max(60.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing());
    ImGui::InvisibleButton("##histogram", {width, height});
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(corner, {corner.x + width, corner.y + height}, IM_COL32(25, 25, 25, 255));
    const std::size_t bars = last + 1;
    const float barWidth = width / static_cast<float>(bars);
    const double top = std::log10(1.0 + static_cast<double>(tallest));
    const auto heightOf = [&](std::uint64_t rays) {
        return static_cast<float>(std::log10(1.0 + static_cast<double>(rays)) / top) * (height - 2.0f);
    };
    const auto rangeOf = [](std::size_t k) {
        if (k == 0)
            return std::string("0");
        const std::uint64_t low = std::uint64_t{1} << (k - 1);
        const std::uint64_t high = (std::uint64_t{1} << k) - 1;
        return low == high ? std::to_string(low) : std::format("{}-{}", low, high);
    };
    for (std::size_t k = 0; k < bars; ++k) {
        const float left = corner.x + static_cast<float>(k) * barWidth + 1.0f;
        const float right = left + std::max(1.0f, barWidth - 2.0f);
        const float bottom = corner.y + height;
        // Stacked in log height: the whole bar is log(1 + all), the hit part its share of it.
        const float whole = heightOf(misses[k] + hits[k]);
        const double hitShare =
            misses[k] + hits[k] == 0 ? 0.0 : static_cast<double>(hits[k]) / static_cast<double>(misses[k] + hits[k]);
        const float hitHeight = whole * static_cast<float>(hitShare);
        draw->AddRectFilled({left, bottom - whole}, {right, bottom - hitHeight}, missColor);
        draw->AddRectFilled({left, bottom - hitHeight}, {right, bottom}, hitColor);
        if (hovered && ImGui::GetIO().MousePos.x >= left - 1.0f && ImGui::GetIO().MousePos.x < right + 1.0f)
            ImGui::SetTooltip("count %s\nrays with a hit: %llu\nrays without: %llu", rangeOf(k).c_str(),
                              static_cast<unsigned long long>(hits[k]), static_cast<unsigned long long>(misses[k]));
    }
    // The count at the left end, the middle and the right end of the axis.
    const auto axis = [&](std::size_t k, float x) {
        const std::string text = rangeOf(k);
        draw->AddText({x, corner.y + height + 1.0f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), text.c_str());
    };
    axis(0, corner.x);
    if (bars > 2)
        axis(bars / 2, corner.x + static_cast<float>(bars / 2) * barWidth);
    if (bars > 1) {
        const std::string text = rangeOf(last);
        axis(last, corner.x + width - ImGui::CalcTextSize(text.c_str()).x);
    }
    ImGui::Dummy({width, ImGui::GetTextLineHeight()});
}

void ControlPanel::drawComparison()
{
    std::vector<std::string> choices;
    const bool surface = facts_.tracers.at(activeTracer_).findsHits;
    // "Mipmap off / on" needs the same bricks with skipping the other way (IEncoding::skippingTwin).
    const bool hasTwin = !facts_.encodings.empty() && !facts_.encodings.at(facts_.encoding).skippingTwin.empty();
    if (facts_.voxelCount && surface && hasTwin)
        choices.emplace_back();
    for (const auto& tracer : facts_.tracers)
        if (tracer.findsHits && tracer.name != tracerName() && surface)
            choices.push_back(tracer.name);
    if (choices.empty()) {
        ImGui::TextDisabled("Choose a tracer that finds hits.");
    } else {
        compareChoice_ = std::clamp(compareChoice_, 0, static_cast<int>(choices.size()) - 1);
        const auto label = [this](const std::string& name) -> std::string {
            return name.empty() ? std::string("Mipmap off / on") : std::string(tracerLabel(name));
        };
        rowLabel("Compare");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
        if (ImGui::BeginCombo("##compare", label(choices[compareChoice_]).c_str())) {
            for (int i = 0; i < static_cast<int>(choices.size()); ++i)
                if (ImGui::Selectable(label(choices[i]).c_str(), i == compareChoice_))
                    compareChoice_ = i;
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("with %s", tracerLabel(tracerName()));
        ImGui::SameLine();
        ImGui::BeginDisabled(measuring() || compareRequest_.has_value());
        if (ImGui::Button("Run"))
            compareRequest_ = choices[compareChoice_];
        ImGui::EndDisabled();
        helpMarker("The benchmark protocol on the exact camera rays of this view: warm-up, repeats, median. Both "
                   "runs see the same rays; the hits are compared with the rule of the agreement test. Results "
                   "files are saved. The window pauses while it runs.");
        if (compareRequest_)
            ImGui::TextDisabled("Measuring ...");
    }
    if (!result_)
        return;
    const auto& result = *result_;
    const core::HitComparison& same = result.hits;
    if (same.agrees())
        ImGui::Text("Same hits: %zu of %zu rays (relative distance within %.0e)", same.rays - same.disagreements(),
                    same.rays, static_cast<double>(core::HitComparison::kRelativeTolerance));
    else
        ImGui::TextColored(kProblemColor, "Different hits: %zu of %zu rays", same.disagreements(), same.rays);
    if (ImGui::BeginTable("hit agreement", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        for (const char* name :
             {"Rays", "Both hit", "Both miss", "Hit vs miss", "Distance", "Face", "Touching", "Max rel. error"})
            ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthStretch);
        static constexpr std::array<const char*, 8> kAgreementHeaders = {
            "Rays of this view, the same for both runs.",
            "Both runs hit, within the distance tolerance.",
            "Both runs missed.",
            "One run hit, the other missed. A disagreement.",
            "Both hit, distances differ beyond the tolerance. A disagreement.",
            "Same primitive at the same distance, other side of the voxel. A disagreement.",
            "Same distance, another voxel or primitive that touches it: both answers are correct.",
            "Largest relative difference of the hit distance among rays where both hit.",
        };
        tableHeadersWithTooltips(kAgreementHeaders);
        ImGui::TableNextRow();
        const auto cell = [](std::size_t count, bool disagreement) {
            ImGui::TableNextColumn();
            const std::string text = groupedDigits(count);
            if (disagreement && count > 0)
                ImGui::TextColored(kProblemColor, "%s", text.c_str());
            else if (count == 0)
                ImGui::TextDisabled("0");
            else
                ImGui::TextUnformatted(text.c_str());
        };
        cell(same.rays, false);
        cell(same.bothHit, false);
        cell(same.bothMiss, false);
        cell(same.hitVersusMiss, true);
        cell(same.distanceMismatch, true);
        cell(same.faceMismatch, true);
        cell(same.primitiveMismatch + same.attributeMismatch, false);
        ImGui::TableNextColumn();
        ImGui::Text("%.1e", same.maxRelativeDistanceError);
        ImGui::EndTable();
    }
    const auto& first = result.rows.front();
    const auto& second = result.rows.back();
    const bool skippingPair = first.encoding != second.encoding;
    if (ImGui::BeginTable("comparison", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Tracer", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Mipmap", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Trace ms", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Spread %", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Cells/ray", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Structure", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        static constexpr std::array<const char*, 7> kCompareHeaders = {
            "Tracer measured by the benchmark protocol on the exact camera rays of this view.",
            "Whether brick-level min/max mipmap empty-space skipping was active in this run's encoding.",
            "Median GPU trace time across benchmark repeats. A red '!' means warm-up ended before GPU clocks settled.",
            "(max - min) / median across benchmark repeats. Clean runs typically stay <= 3%.",
            "Mean 2D brick columns visited per ray across this view.",
            "GPU VRAM occupied by the tracer's outer acceleration structure.",
            nullptr,
        };
        tableHeadersWithTooltips(kCompareHeaders);
        for (const auto& row : result.rows) {
            ImGui::PushID(utf8(row.file).c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(tracerLabel(row.tracer));
            if (!row.settled)
                wrappedTooltip("Warm-up ended before GPU clock and frame times were steady. Re-run for a cleaner "
                               "measurement.",
                               "Unsettled timing");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(encodingSkips(row.encoding) ? "on" : "off");
            ImGui::TableNextColumn();
            if (row.settled)
                ImGui::Text("%.3f", row.medianMs);
            else {
                ImGui::TextColored(kProblemColor, "%.3f !", row.medianMs);
                wrappedTooltip("Warm-up ended before GPU clock and frame times were steady. Re-run for a cleaner "
                               "measurement.",
                               "Unsettled timing");
            }
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", row.spreadPercent);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", row.cellsPerRay);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(formatBytes(row.structureBytes).c_str());
            ImGui::TableNextColumn();
            // Not while a measurement or a scene build runs: "Show" changes the camera and the scene.
            ImGui::BeginDisabled(measuring() || !loading_.empty());
            const bool show = ImGui::SmallButton("Show");
            ImGui::EndDisabled();
            if (show) {
                stopInspecting();
                camera_ = result.camera;
                cameraMoved();
                for (std::size_t i = 0; i < facts_.tracers.size(); ++i)
                    if (facts_.tracers[i].name == row.tracer)
                        selectTracer(i);
                for (std::size_t i = 0; i < facts_.encodings.size(); ++i)
                    if (facts_.encodings[i].name == row.encoding)
                        wantedEncoding_ = i;
                wantedBrickSize_ = resultBrickSize_;
                wantedLeafSize_ = resultLeafSize_;
                selectView(resolve::ShadingMode::Shaded);
                picking_ = true;
                pickAfterReload_ = wantedEncoding_ != facts_.encoding || wantedBrickSize_ != facts_.brickSize ||
                                   wantedLeafSize_ != facts_.leafSize;
            }
            wrappedTooltip("Restore the camera, tracer, encoding, brick size and leaf size of this row.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Path"))
                ImGui::SetClipboardText(utf8(std::filesystem::absolute(row.file)).c_str());
            wrappedTooltip("Copy the full path of the saved benchmark JSON results file.");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (skippingPair && first.medianMs > 0.0)
        ImGui::TextDisabled("Mipmap on: %+.2f cells per ray, trace time %+.1f %%",
                            second.cellsPerRay - first.cellsPerRay, 100.0 * (second.medianMs / first.medianMs - 1.0));
}

void ControlPanel::drawScene()
{
    const std::vector<FigureSection> sections = sceneSections(facts_);

    if (ImGui::Button("Keep as reference"))
        keepSceneReference();
    wrappedTooltip("Keeps the numbers of this scene as a column beside the scene on screen. Then open another model, "
                   "encoding or brick size to compare, e.g. a sampled and a conservative voxel file.");
    ImGui::SameLine();
    if (sceneReference_) {
        ImGui::TextDisabled("Reference: %s", sceneReference_->label.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear"))
            sceneReference_.reset();
    } else {
        ImGui::TextDisabled("No reference kept");
    }
    const SceneReference* reference = sceneReference_ ? &*sceneReference_ : nullptr;

    // The tables side by side, in reading order: each column takes about the same number of rows.
    const float columnWidth = ImGui::GetFontSize() * (reference ? 26.0f : 18.0f);
    const int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / columnWidth), 1,
                                   std::max(1, static_cast<int>(sections.size())));
    std::size_t rowsInAll = 0;
    for (const FigureSection& section : sections)
        rowsInAll += section.rows.size() + 2; // + title and header
    const std::size_t rowsPerColumn = (rowsInAll + static_cast<std::size_t>(columns) - 1) / columns;
    std::vector<int> columnOf(sections.size(), 0);
    for (std::size_t i = 0, rows = 0, column = 0; i < sections.size(); ++i) {
        const std::size_t height = sections[i].rows.size() + 2;
        if (rows > 0 && rows + height / 2 > rowsPerColumn && column + 1 < static_cast<std::size_t>(columns)) {
            ++column;
            rows = 0;
        }
        columnOf[i] = static_cast<int>(column);
        rows += height;
    }

    const auto drawSection = [&](const FigureSection& section) {
        ImGui::SeparatorText(section.title.c_str());
        if (!section.tip.empty())
            wrappedTooltip(section.tip.c_str(), section.title.c_str());
        const int tableColumns = 2 + (section.partsOfWhole ? 1 : 0) + (reference ? 2 : 0);
        if (!ImGui::BeginTable(section.title.c_str(), tableColumns,
                               ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV))
            return;
        const float number = ImGui::GetFontSize() * 5.0f;
        // A table with text rows (file, encoding) gives its value columns the room the text needs.
        const bool hasText = std::any_of(section.rows.begin(), section.rows.end(),
                                         [](const Figure& figure) { return figure.kind == FigureKind::Text; });
        const ImGuiTableColumnFlags value =
            hasText ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed;
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, hasText ? 0.7f : 0.0f);
        ImGui::TableSetupColumn("This scene", value, hasText ? 1.0f : number);
        std::vector<const char*> headers = {nullptr, "The scene on screen."};
        if (section.partsOfWhole) {
            ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthFixed, number);
            headers.push_back("Share of the whole of this table (its total, else the sum of its rows).");
        }
        if (reference) {
            ImGui::TableSetupColumn("Reference", value, hasText ? 1.0f : number);
            ImGui::TableSetupColumn("Change", ImGuiTableColumnFlags_WidthFixed, number * 0.8f);
            headers.push_back("The scene kept with \"Keep as reference\".");
            headers.push_back("This scene / reference - 1.");
        }
        tableHeadersWithTooltips(headers);
        for (const Figure& figure : section.rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (figure.total)
                ImGui::TextDisabled("%s", figure.label.c_str());
            else
                ImGui::TextUnformatted(figure.label.c_str());
            if (!figure.tip.empty())
                wrappedTooltip(figure.tip.c_str(), figure.label.c_str());
            ImGui::TableNextColumn();
            const std::string text = figureText(figure);
            if (figure.kind == FigureKind::Text)
                ImGui::TextUnformatted(text.c_str());
            else
                rightAligned(text, figure.total);
            if (section.partsOfWhole) {
                ImGui::TableNextColumn();
                if (!figure.total && section.whole > 0.0) {
                    const float share = static_cast<float>(figure.value / section.whole);
                    const std::string label = std::format("{:.1f} %", 100.0 * share);
                    ImGui::ProgressBar(share, {-FLT_MIN, ImGui::GetTextLineHeight()}, label.c_str());
                }
            }
            if (reference) {
                const auto kept = reference->values.find(referenceKey(section, figure));
                ImGui::TableNextColumn();
                if (kept == reference->values.end())
                    rightAligned("-", true);
                else if (figure.kind == FigureKind::Text)
                    ImGui::TextUnformatted(kept->second.text.c_str());
                else
                    rightAligned(kept->second.text);
                ImGui::TableNextColumn();
                if (kept != reference->values.end() && kept->second.number && figure.kind != FigureKind::Text) {
                    const double before = *kept->second.number;
                    if (before == figure.value)
                        rightAligned("0 %", true);
                    else if (before == 0.0)
                        rightAligned("new");
                    else
                        rightAligned(std::format("{:+.1f} %", 100.0 * (figure.value / before - 1.0)));
                } else if (kept != reference->values.end() && figure.kind == FigureKind::Text) {
                    rightAligned(kept->second.text == figure.text ? "same" : "other", kept->second.text == figure.text);
                }
            }
        }
        ImGui::EndTable();
    };

    if (!ImGui::BeginTable("scene layout", columns, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX))
        return;
    for (int column = 0; column < columns; ++column) {
        ImGui::TableNextColumn();
        for (std::size_t i = 0; i < sections.size(); ++i)
            if (columnOf[i] == column)
                drawSection(sections[i]);
    }
    ImGui::EndTable();
}

void ControlPanel::drawTracerFacts()
{
    // Every shader statistic that some tracer reports, in the order the tracers report them.
    std::vector<const PanelFacts::ShaderFigure*> statistics;
    for (const PanelFacts::Tracer& tracer : facts_.tracers)
        for (const PanelFacts::ShaderFigure& statistic : tracer.shaderStatistics)
            if (std::none_of(statistics.begin(), statistics.end(),
                             [&](const PanelFacts::ShaderFigure* known) { return known->name == statistic.name; }))
                statistics.push_back(&statistic);

    const int columns = 4 + static_cast<int>(statistics.size());
    if (ImGui::BeginTable("tracer facts", columns, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        const float number = ImGui::GetFontSize() * 6.0f;
        ImGui::TableSetupColumn("Tracer", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Structure", ImGuiTableColumnFlags_WidthFixed, number);
        ImGui::TableSetupColumn("Build scratch", ImGuiTableColumnFlags_WidthFixed, number);
        ImGui::TableSetupColumn("Build time", ImGuiTableColumnFlags_WidthFixed, number);
        std::vector<std::string> descriptions;
        for (const PanelFacts::ShaderFigure* statistic : statistics) {
            ImGui::TableSetupColumn(statistic->name.c_str(), ImGuiTableColumnFlags_WidthFixed);
            descriptions.push_back(statistic->description + "\nReported by the driver for the timed shader.");
        }
        std::vector<const char*> headers = {
            "Search structure and tracing backend. Click a row to make it the active tracer.",
            "GPU memory the tracer keeps for this scene: its search structure.",
            "Temporary GPU memory of the build, freed after it.",
            "One-time build of the search structure for this scene, on the CPU or the GPU.",
        };
        for (const std::string& description : descriptions)
            headers.push_back(description.c_str());
        tableHeadersWithTooltips(headers);

        for (std::size_t i = 0; i < facts_.tracers.size(); ++i) {
            const PanelFacts::Tracer& tracer = facts_.tracers[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(tracerLabel(tracer.name), i == activeTracer_, ImGuiSelectableFlags_SpanAllColumns) &&
                !measuring())
                selectTracer(i);
            drawTracerTooltip(tracer);
            ImGui::TableNextColumn();
            rightAligned(tracer.memoryBytes > 0 ? formatBytes(tracer.memoryBytes) : "-", tracer.memoryBytes == 0);
            ImGui::TableNextColumn();
            rightAligned(tracer.scratchBytes > 0 ? formatBytes(tracer.scratchBytes) : "-", tracer.scratchBytes == 0);
            ImGui::TableNextColumn();
            rightAligned(tracer.buildMilliseconds > 0.0
                             ? std::format("{:.1f} ms {}", tracer.buildMilliseconds, tracer.buildOnCpu ? "CPU" : "GPU")
                             : "-",
                         tracer.buildMilliseconds <= 0.0);
            for (const PanelFacts::ShaderFigure* statistic : statistics) {
                ImGui::TableNextColumn();
                const auto own = std::find_if(
                    tracer.shaderStatistics.begin(), tracer.shaderStatistics.end(),
                    [&](const PanelFacts::ShaderFigure& figure) { return figure.name == statistic->name; });
                rightAligned(own == tracer.shaderStatistics.end() ? "-" : statisticText(own->value),
                             own == tracer.shaderStatistics.end());
            }
        }
        ImGui::EndTable();
    }
    if (statistics.empty())
        ImGui::TextDisabled("The driver reports no shader statistics.");
    for (const std::string& skipped : facts_.skippedTracers) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kProblemColor, "Not available: %s", skipped.c_str());
        ImGui::PopTextWrapPos();
    }
}

void ControlPanel::drawMemory()
{
    if (!ImGui::BeginTable("memory layout", 2, ImGuiTableFlags_SizingStretchProp))
        return;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if (ImGui::BeginTable("buffers", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Buffer on the GPU", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed);
        static constexpr std::array<const char*, 2> kBufferHeaders = {
            "GPU storage buffer uploaded for the active scene encoding and brick size. Hover any row to inspect what "
            "it holds.",
            "Exact GPU VRAM allocated for this buffer on the currently loaded model.",
        };
        tableHeadersWithTooltips(kBufferHeaders);
        const auto row = [](const std::string& name, std::uint64_t bytes, const std::string& description) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns);
            if (!description.empty()) {
                const std::string title = std::format("{} ({})", name, formatBytes(bytes));
                wrappedTooltip(description.c_str(), title.c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(formatBytes(bytes).c_str());
        };
        for (const PanelFacts::SceneBuffer& buffer : facts_.sceneBuffers)
            row(buffer.name, buffer.bytes, buffer.description);
        row("scene total", facts_.sceneBytes,
            "Sum of all encoded scene buffers in GPU VRAM for this model, encoding, and brick size. Excludes the "
            "outer tracer's acceleration structure (shown in Settings -> Search) and the ray/hit buffers.");
        row("rays + hits", facts_.rayAndHitBytes,
            std::format("Per-pixel GPU buffers: Ray (32 B) + Hit (16 B) = 48 B/pixel ({} x {} pixels = {}). "
                        "Mandatory VRAM traffic paid by every tracer, including the memory baseline.",
                        facts_.width, facts_.height, formatBytes(facts_.rayAndHitBytes)));
        ImGui::EndTable();
    }

    ImGui::TableNextColumn();
    if (!facts_.encodings.empty() &&
        ImGui::BeginTable("encodings", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn(std::format("Encoding, {}", bricksText()).c_str(), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Bits/voxel", ImGuiTableColumnFlags_WidthFixed);
        static constexpr std::array<const char*, 3> kEncodingHeaders = {
            "Scene encoding at the active brick size and leaf size. Hover any row to inspect its data layout.",
            "Total GPU scene VRAM measured for this model when built with this encoding ('-' = not built yet).",
            "Total scene GPU bytes x 8 / filled voxels (lower = tighter compression; includes primitive bounds, "
            "headers, tables, and normals).",
        };
        tableHeadersWithTooltips(kEncodingHeaders);
        for (std::size_t i = 0; i < facts_.encodings.size(); ++i) {
            const std::optional<EncodingSize>& size = encodingSizes_[i];
            const std::string summaryLabel = facts_.encodingChoices.describe(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Selectable(summaryLabel.c_str(), i == facts_.encoding, ImGuiSelectableFlags_SpanAllColumns);
            if (ImGui::IsItemHovered()) {
                const std::string title = std::format("{} (--encoding {})", summaryLabel, facts_.encodings[i].name);
                std::string footer;
                if (size) {
                    footer = std::format("This model ({}): {} ({:.2f} bits/voxel)", bricksText(),
                                         formatBytes(size->bytes), size->bitsPerVoxel);
                } else {
                    footer = "Switch to this encoding in Settings -> Encoding to measure exact VRAM on this model.";
                }
                wrappedTooltip(facts_.encodings[i].description.c_str(), title.c_str(), footer.c_str());
            }
            ImGui::TableNextColumn();
            if (size)
                ImGui::TextUnformatted(formatBytes(size->bytes).c_str());
            else
                ImGui::TextDisabled("-");
            ImGui::TableNextColumn();
            if (size)
                ImGui::Text("%.2f", size->bitsPerVoxel);
            else
                ImGui::TextDisabled("-");
        }
        ImGui::EndTable();
        ImGui::TextDisabled("-: not shown yet at this brick size and leaf size");
    }
    ImGui::EndTable();
}

void ControlPanel::drawCommand()
{
    if (ImGui::Button("Copy screenshot command"))
        copyCommand(CommandForm::Screenshot);
    ImGui::SameLine();
    if (ImGui::Button("Copy benchmark command"))
        copyCommand(CommandForm::Benchmark);
    helpMarker("Screenshot: writes the frame on screen to frame.png, pixel for pixel. Benchmark: measures this scene "
               "with the protocol of the thesis, as an orbit at a camera preset, else at this fixed view.");
    if (facts_.command) {
        const WindowState state = windowState();
        for (const auto& [name, form] :
             {std::pair{"screenshot", CommandForm::Screenshot}, std::pair{"benchmark", CommandForm::Benchmark}}) {
            ImGui::TextDisabled("%s", name);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(facts_.command(state, form).c_str());
            ImGui::PopTextWrapPos();
        }
    }
}

} // namespace thesis::app
