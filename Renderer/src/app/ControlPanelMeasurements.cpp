// The Measurements window, under the image:
//   1. Tracers       live speed ranking with inline bars (and memory-baseline tick), speedup,
//                    search structure VRAM, build time, live GPU telemetry, optional raw shader
//                    statistics, and a one-line frame breakdown.
//   2. Ray work      per-ray traversal and warp-use statistics, hit/miss share, stacked hit-cell
//                    and mipmap-skip bars, and a ray-count / work-share histogram with p50/p90/p99
//                    markers. Works in shaded views via one-click sampling.
//   3. Data & memory unified bits-per-voxel budget (scene buffers + active search structure),
//                    clickable encoding comparison, and compact stacked bars for generic encoding
//                    statistics (no plugin-specific keys).
//   4. Compare view  verified benchmark protocol on identical frozen camera rays with tolerance
//                    agreement check and side-by-side deltas.
//   5. Results       offline sweep curves, spread-aware Pareto trade-off scatter, and bar charts.
//
// A single "Pin baseline" button on the tab bar snapshots speed, ray work, memory, and encoding
// statistics for apples-to-apples before -> after comparison. Live times here are window numbers;
// thesis numbers come from --benchmark.

#include "ControlPanel.h"

#include "PanelWidgets.h"
#include "PathText.h"

#include "thesis/core/GpuTypes.h"
#include "thesis/core/Statistics.h"
#include "thesis/shared/Hit.h"

#include <imgui.h>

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

constexpr ImVec4 kGoodColor{0.44f, 0.84f, 0.56f, 1.0f};
constexpr ImVec4 kWarnColor{0.96f, 0.72f, 0.30f, 1.0f};
constexpr ImVec4 kAccentTextColor{0.78f, 0.89f, 0.99f, 1.0f};

// Soft, readable segment colors for compact stacked bars on a dark theme.
constexpr std::array<ImU32, 6> kBarPalette{{
    IM_COL32(84, 134, 196, 255),  // slate blue
    IM_COL32(78, 172, 126, 255),  // emerald
    IM_COL32(224, 168, 66, 255),  // warm amber
    IM_COL32(214, 108, 92, 255),  // coral
    IM_COL32(154, 118, 196, 255), // violet
    IM_COL32(94, 174, 186, 255),  // teal
}};

// Byte sizes from GpuTypes.h (written once, never magic literals).
constexpr std::size_t kRayBytes = sizeof(core::Ray);
constexpr std::size_t kHitBytes = sizeof(core::Hit);
constexpr std::size_t kRayAndHitBytesPerPixel = kRayBytes + kHitBytes;

// Threshold above which a driver-reported per-thread shader size (e.g. Local Memory Size) is
// clearly not a literal byte allocation and is shown raw with an honest note.
constexpr double kUnexplainedShaderByteThreshold = static_cast<double>(1ull << 30);

// How a number of the Data & memory tab reads.
enum class FigureKind { Text, Count, Bytes, Milliseconds, Percent, Decimal };

struct Figure {
    std::string label;
    FigureKind kind = FigureKind::Count;
    double value = 0.0;
    std::string text;
    bool total = false;
    std::string tip;
};

struct FigureSection {
    std::string key;
    std::string title;
    std::string tip;
    std::vector<Figure> rows;
    bool partsOfWhole = false;
    double whole = 0.0;
};

struct BarSegment {
    std::string label;
    double value = 0.0;
    ImU32 color = 0;
    std::string tooltip;
};

std::string statisticText(double value)
{
    if (value >= 0.0 && value < 1e18 && value == std::floor(value))
        return groupedDigits(static_cast<std::uint64_t>(value));
    return std::format("{:.3g}", value);
}

std::string formatBytesExact(std::uint64_t bytes)
{
    if (bytes < 1024)
        return std::format("{} B", bytes);
    return formatBytes(bytes);
}

bool isByteShaderStat(std::string_view name)
{
    return name == "Binary Size" || name == "Local Memory Size" || name == "Shared Memory Size" || name == "Stack Size";
}

// Formats a driver-reported shader statistic honestly without altering raw numbers. If a byte
// statistic exceeds 1 GiB (unexplained driver encoding), prints the raw value untouched.
std::string formatShaderStatValue(const PanelFacts::ShaderFigure& stat)
{
    if (isByteShaderStat(stat.name)) {
        if (stat.value >= kUnexplainedShaderByteThreshold)
            return statisticText(stat.value) + " (raw)";
        if (stat.value >= 0.0)
            return formatBytesExact(static_cast<std::uint64_t>(stat.value));
    }
    return statisticText(stat.value);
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

std::string sceneFile(const PanelFacts& facts)
{
    if (facts.model < facts.models.size() && !facts.models[facts.model].empty())
        return utf8(facts.models[facts.model].filename());
    return facts.sceneName;
}

std::string referenceKey(const FigureSection& section, const Figure& figure)
{
    return section.title + "/" + figure.label;
}

std::string shareText(std::uint64_t part, std::uint64_t whole)
{
    return whole == 0 ? std::string("-")
                      : std::format("{:.1f}%", 100.0 * static_cast<double>(part) / static_cast<double>(whole));
}

void rightAlignedColored(const std::string& text, const ImVec4& color)
{
    const float width = ImGui::CalcTextSize(text.c_str()).x;
    const float room = ImGui::GetContentRegionAvail().x;
    if (room > width)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - width);
    ImGui::TextColored(color, "%s", text.c_str());
}

// Draws a single-line colored stacked horizontal bar with hover tooltips per segment and an
// optional compact legend directly below it.
void drawStackedBar(const char* id, std::span<const BarSegment> segments, float barHeight = 12.0f,
                    bool showLegend = true)
{
    double total = 0.0;
    for (const BarSegment& seg : segments)
        if (seg.value > 0.0)
            total += seg.value;
    if (total <= 0.0)
        return;

    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float width = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    ImGui::InvisibleButton(id, {width, barHeight});
    const bool hovered = ImGui::IsItemHovered();
    const float mouseX = ImGui::GetIO().MousePos.x;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(corner, {corner.x + width, corner.y + barHeight}, IM_COL32(30, 30, 34, 255), 2.0f);

    float x = corner.x;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const BarSegment& seg = segments[i];
        if (seg.value <= 0.0)
            continue;
        const float share = static_cast<float>(seg.value / total);
        const float segWidth = (i + 1 == segments.size()) ? (corner.x + width - x) : std::max(1.5f, share * width);
        const float right = std::min(corner.x + width, x + segWidth);
        draw->AddRectFilled({x, corner.y}, {right, corner.y + barHeight}, seg.color);
        if (right < corner.x + width - 0.5f)
            draw->AddLine({right, corner.y}, {right, corner.y + barHeight}, IM_COL32(20, 20, 22, 220), 1.0f);
        if (hovered && mouseX >= x && mouseX <= right) {
            const std::string tip =
                seg.tooltip.empty() ? std::format("{}: {:.1f}%", seg.label, 100.0 * seg.value / total) : seg.tooltip;
            wrappedTooltip(tip.c_str(), seg.label.c_str());
        }
        x = right;
    }
    draw->AddRect(corner, {corner.x + width, corner.y + barHeight}, IM_COL32(68, 68, 76, 180), 2.0f);

    if (!showLegend)
        return;
    const float maxRight = corner.x + width;
    const float swatch = ImGui::GetFontSize() * 0.55f;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    bool firstOnLine = true;
    for (const BarSegment& seg : segments) {
        if (seg.value <= 0.0)
            continue;
        const std::string entry = std::format("{} {:.1f}%", seg.label, 100.0 * seg.value / total);
        const float needed = swatch + 4.0f + ImGui::CalcTextSize(entry.c_str()).x + gap;
        if (!firstOnLine && ImGui::GetItemRectMax().x + gap + needed <= maxRight)
            ImGui::SameLine(0.0f, gap);
        firstOnLine = false;
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float lineH = ImGui::GetTextLineHeight();
        draw->AddRectFilled({pos.x, pos.y + 0.5f * (lineH - swatch)}, {pos.x + swatch, pos.y + 0.5f * (lineH + swatch)},
                            seg.color, 1.5f);
        ImGui::Dummy({swatch + 2.0f, lineH});
        ImGui::SameLine(0.0f, 2.0f);
        ImGui::TextDisabled("%s", entry.c_str());
        if (!seg.tooltip.empty())
            wrappedTooltip(seg.tooltip.c_str(), seg.label.c_str());
    }
}

std::pair<std::string, ImVec4> deltaText(double before, double now, bool lowerIsBetter)
{
    if (before == now)
        return {"0%", ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)};
    if (before <= 0.0)
        return {"new", ImGui::GetStyleColorVec4(ImGuiCol_Text)};
    const double pct = 100.0 * (now / before - 1.0);
    const bool better = lowerIsBetter ? (pct < -0.5) : (pct > 0.5);
    const bool worse = lowerIsBetter ? (pct > 0.5) : (pct < -0.5);
    const ImVec4 color = better ? kGoodColor : worse ? kProblemColor : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    return {std::format("{:+.1f}%", pct), color};
}

std::pair<std::string, ImVec4> ppDeltaText(double beforePct, double nowPct, bool higherIsBetter)
{
    const double diff = nowPct - beforePct;
    if (std::abs(diff) < 0.5)
        return {"0 pp", ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)};
    const bool better = higherIsBetter ? (diff > 0.0) : (diff < 0.0);
    return {std::format("{:+.0f} pp", diff), better ? kGoodColor : kProblemColor};
}

// Generic deduplicated sections for Data & memory (no encoding-specific key names).
std::vector<FigureSection> sceneSections(const PanelFacts& facts)
{
    std::vector<FigureSection> sections;

    FigureSection encoded{"encoded",
                          "Encoded scene",
                          "Primitives, fill rate, and scalar encoding statistics (matching thesis_model report).",
                          {},
                          false,
                          0.0};
    if (!facts.encodings.empty())
        encoded.rows.push_back(textFigure("Encoding", facts.encodingChoices.describe(facts.encoding),
                                          facts.encodings.at(facts.encoding).description));
    if (facts.brickSize > 0) {
        encoded.rows.push_back(
            numberFigure("Brick size", FigureKind::Count, facts.brickSize, "Voxels along one side."));
        encoded.rows.push_back(
            textFigure("Leaf size", facts.leafSize == 0 ? std::string("whole brick") : std::to_string(facts.leafSize),
                       "Voxels along one side of each primitive box. Whole brick: one primitive per brick."));
        encoded.rows.push_back(
            numberFigure("Bricks", FigureKind::Count, static_cast<double>(facts.brickCount), "Non-empty bricks."));
    }
    encoded.rows.push_back(numberFigure(facts.brickSize > 0 ? "Primitives" : "Boxes", FigureKind::Count,
                                        facts.primitiveCount,
                                        "Boxes seen by the search structures (one per brick or per non-empty leaf)."));
    if (facts.voxelCount > 0 && facts.brickCount > 0 && facts.brickSize > 0) {
        const double brickVoxels = std::pow(static_cast<double>(facts.brickSize), 3.0);
        encoded.rows.push_back(numberFigure("Filled", FigureKind::Percent,
                                            100.0 * static_cast<double>(facts.voxelCount) /
                                                (static_cast<double>(facts.brickCount) * brickVoxels),
                                            "Voxels / (bricks x brick size^3)."));
    }
    encoded.rows.push_back(numberFigure("Scene memory", FigureKind::Bytes, static_cast<double>(facts.sceneBytes),
                                        "Sum of all encoded scene GPU buffers."));
    if (facts.voxelCount > 0)
        encoded.rows.push_back(numberFigure("Scene bits/voxel", FigureKind::Decimal,
                                            core::bitsPerVoxel(facts.sceneBytes, facts.voxelCount),
                                            "Scene memory x 8 / voxels."));
    if (facts.encodeMilliseconds > 0.0)
        encoded.rows.push_back(numberFigure("Encode", FigureKind::Milliseconds, facts.encodeMilliseconds,
                                            "CPU time to encode the model."));

    // Suppress fields already displayed above (avoids duplicate leaf_size / leaves rows).
    static constexpr std::array<std::string_view, 5> kShownAbove = {"bricks", "voxels", "brick_size", "leaf_size",
                                                                    "leaves"};
    for (const encoding::StatisticsTable& table : facts.encodingStatistics)
        if (table.title.empty())
            addStatisticRows(encoded, table, kShownAbove);
    sections.push_back(std::move(encoded));

    static constexpr std::string_view kStatsTip =
        "Encoding statistics: same numbers as thesis_model report and scene.statistics in results files.";
    for (const encoding::StatisticsTable& table : facts.encodingStatistics) {
        if (table.title.empty())
            continue;
        FigureSection section{table.key, table.title, std::string(kStatsTip), {}, table.partsOfWhole, table.whole()};
        addStatisticRows(section, table);
        sections.push_back(std::move(section));
    }

    for (const encoding::StatisticsTable& table : facts.encodingAnalysis) {
        FigureSection section{table.key,
                              table.title.empty() ? std::string("Analysis") : table.title,
                              "Encoding analysis: same numbers as \"analysis\" in thesis_model report.",
                              {},
                              table.partsOfWhole,
                              table.whole()};
        addStatisticRows(section, table);
        sections.push_back(std::move(section));
    }
    return sections;
}

float octavePosition(double value, std::size_t bars)
{
    if (bars == 0 || value <= 0.0)
        return 0.5f;
    const double pos = 1.0 + std::log2(value);
    return static_cast<float>(std::clamp(pos, 0.0, static_cast<double>(bars)));
}

double meanForCounter(const RayWorkSummary::Means& m, WorkCounter c)
{
    switch (c) {
    case WorkCounter::StructureSteps:
        return m.structureSteps;
    case WorkCounter::PrimitiveTests:
        return m.primitiveTests;
    case WorkCounter::MipmapCells:
        return m.mipmapCells;
    case WorkCounter::MipmapSkips:
        return m.mipmapSkips;
    case WorkCounter::Cells:
        return m.cells;
    case WorkCounter::Runs:
        return m.runs;
    case WorkCounter::Cycles:
        return m.cycles;
    }
    return 0.0;
}

} // namespace

void ControlPanel::drawMeasurements()
{
    if (!ImGui::BeginTabBar("measurements"))
        return;
    // Quick timing brings the Tracers tab to the front while it runs.
    if (measuring())
        wantedTab_ = MeasurementsTab::Tracers;

    // Single Pin baseline control on the right side of the tab bar (never duplicated per tab).
    if (!pinned_) {
        if (ImGui::TabItemButton("Pin baseline", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip))
            pinBaseline();
        wrappedTooltip("Snapshot current speed, ray work, memory, and encoding statistics so changing one setting "
                       "shows exact before -> after deltas.");
    } else {
        if (ImGui::TabItemButton("x##clear_pin", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip)) {
            pinned_.reset();
            showPinnedTable_ = false;
        }
        wrappedTooltip("Clear pinned baseline.");
        if (ImGui::TabItemButton("Re-pin", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip))
            pinBaseline();
        wrappedTooltip("Replace pinned baseline with the current state.");
        const char* diffLabel = showPinnedTable_ ? "Hide diff" : "Pinned diff";
        if (ImGui::TabItemButton(diffLabel, ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip))
            showPinnedTable_ = !showPinnedTable_;
        wrappedTooltip(std::format("Pinned: {}\nClick to {} the Before | Now | Change comparison table.",
                                   pinned_->label, showPinnedTable_ ? "hide" : "show")
                           .c_str(),
                       "Pinned baseline");
    }

    struct Tab {
        MeasurementsTab tab;
        const char* name;
        void (ControlPanel::*draw)();
        bool showPinDiff;
    };
    static constexpr std::array<Tab, kMeasurementsTabs> kTabs = {{
        {MeasurementsTab::Tracers, "Tracers", &ControlPanel::drawTracersTab, true},
        {MeasurementsTab::RayWork, "Ray work", &ControlPanel::drawWorkSummary, true},
        {MeasurementsTab::DataMemory, "Data & memory", &ControlPanel::drawDataMemoryTab, true},
        {MeasurementsTab::CompareView, "Compare view", &ControlPanel::drawComparison, false},
        {MeasurementsTab::Results, "Results", &ControlPanel::drawResults, false},
    }};
    for (const Tab& tab : kTabs) {
        if (ImGui::BeginTabItem(tab.name, nullptr, wantedTab_ == tab.tab ? ImGuiTabItemFlags_SetSelected : 0)) {
            if (tab.showPinDiff && pinned_ && showPinnedTable_)
                drawPinnedComparison();
            (this->*tab.draw)();
            ImGui::EndTabItem();
        }
    }
    wantedTab_.reset();
    ImGui::EndTabBar();
}

void ControlPanel::pinBaseline()
{
    PinnedBaseline pin;
    const PanelFacts::Tracer& active = facts_.tracers.at(activeTracer_);
    pin.sceneLabel = sceneFile(facts_);
    if (!facts_.encodings.empty())
        pin.sceneLabel += std::format(", {}, {}", facts_.encodingChoices.describe(facts_.encoding), bricksText());
    pin.tracerName = active.name;
    pin.tracerLabel = tracerLabel(active.name);
    pin.label = std::format("{} · {}", pin.sceneLabel, pin.tracerLabel);

    pin.sceneBytes = facts_.sceneBytes;
    pin.structureBytes = active.memoryBytes;
    pin.voxelCount = facts_.voxelCount;
    pin.primitiveCount = facts_.primitiveCount;
    pin.sceneBitsPerVoxel = core::bitsPerVoxel(facts_.sceneBytes, facts_.voxelCount);
    pin.totalBitsPerVoxel = core::bitsPerVoxel(facts_.sceneBytes + active.memoryBytes, facts_.voxelCount);
    pin.rayCount = facts_.rayCount;

    for (const FigureSection& section : sceneSections(facts_))
        for (const Figure& figure : section.rows)
            pin.sceneValues[referenceKey(section, figure)] = {
                figure.kind == FigureKind::Text ? std::nullopt : std::optional<double>(figure.value),
                figureText(figure)};

    if (workSummary_ && workSummary_->rays() > 0) {
        PinnedBaseline::WorkSnapshot snap;
        snap.hitRatePercent =
            100.0 * static_cast<double>(workSummary_->raysWithHit()) / static_cast<double>(workSummary_->rays());
        const RayWorkSummary::Means all = workSummary_->meanPerRay();
        const RayWorkSummary::Means hit = workSummary_->meanPerRayWithHit();
        for (std::size_t i = 0; i < metrics::kWorkCounters; ++i) {
            const auto c = static_cast<WorkCounter>(i);
            snap.meanAll[i] = meanForCounter(all, c);
            snap.meanHit[i] = meanForCounter(hit, c);
            snap.p50[i] = workSummary_->percentile(c, 0.5);
            snap.p99[i] = workSummary_->percentile(c, 0.99);
            snap.warpUse[i] = workSummary_->warpUse(c);
            snap.missShare[i] = workSummary_->missWorkShare(c);
        }
        pin.work = snap;
    }

    const TraceTime& measured = traceTimes_.at(activeTracer_);
    if (measured.cameraVersion == cameraVersion_ && measured.cameraVersion != 0 && !measured.fromNewShader) {
        pin.traceMs = measured.milliseconds;
        pin.traceFromQuickTiming = true;
    } else if (!lastFrameCounted_ && traceMs_.value > 0.0) {
        pin.traceMs = traceMs_.value;
        pin.traceFromQuickTiming = false;
    }

    pinned_ = std::move(pin);
    showPinnedTable_ = true;
    tellUser("Pinned baseline: " + pinned_->label);
}

void ControlPanel::drawPinnedComparison()
{
    if (!pinned_)
        return;
    const PinnedBaseline& pin = *pinned_;
    const PanelFacts::Tracer& active = facts_.tracers.at(activeTracer_);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.14f, 0.16f, 0.20f, 0.72f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 4.0f));
    if (ImGui::BeginChild("##pinned_diff", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders)) {
        ImGui::TextColored(kAccentTextColor, "Pinned:");
        ImGui::SameLine();
        ImGui::TextDisabled("%s", pin.label.c_str());

        if (ImGui::BeginTable("pin_table", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Metric", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Pinned", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn("Change", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableHeadersRow();

            const auto addRow = [](const char* metric, const std::string& before, const std::string& now,
                                   const std::string& change, const ImVec4& changeColor) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(metric);
                ImGui::TableNextColumn();
                rightAligned(before, true);
                ImGui::TableNextColumn();
                rightAligned(now);
                ImGui::TableNextColumn();
                rightAlignedColored(change, changeColor);
            };

            if (facts_.voxelCount > 0 && pin.voxelCount > 0) {
                const double nowBpv = core::bitsPerVoxel(facts_.sceneBytes + active.memoryBytes, facts_.voxelCount);
                const auto [dTxt, dCol] = deltaText(pin.totalBitsPerVoxel, nowBpv, true);
                addRow("Total bits/voxel", std::format("{:.2f}", pin.totalBitsPerVoxel), std::format("{:.2f}", nowBpv),
                       dTxt, dCol);
            }
            if (pin.structureBytes > 0 || active.memoryBytes > 0) {
                const auto [dTxt, dCol] =
                    deltaText(static_cast<double>(pin.structureBytes), static_cast<double>(active.memoryBytes), true);
                addRow("Search structure", formatBytes(pin.structureBytes), formatBytes(active.memoryBytes), dTxt,
                       dCol);
            }

            if (pin.work && workSummary_ && workSummary_->rays() > 0) {
                const RayWorkSummary::Means hit = workSummary_->meanPerRayWithHit();
                const std::size_t primIdx = static_cast<std::size_t>(WorkCounter::PrimitiveTests);
                const std::size_t cellIdx = static_cast<std::size_t>(WorkCounter::Cells);
                if (pin.work->meanHit[primIdx] > 0.0 || hit.primitiveTests > 0.0) {
                    const auto [dTxt, dCol] = deltaText(pin.work->meanHit[primIdx], hit.primitiveTests, true);
                    addRow("Primitives tested / hit", std::format("{:.2f}", pin.work->meanHit[primIdx]),
                           std::format("{:.2f}", hit.primitiveTests), dTxt, dCol);
                }
                if (pin.work->meanHit[cellIdx] > 0.0 || hit.cells > 0.0) {
                    const auto [dTxt, dCol] = deltaText(pin.work->meanHit[cellIdx], hit.cells, true);
                    addRow("Cells visited / hit", std::format("{:.2f}", pin.work->meanHit[cellIdx]),
                           std::format("{:.2f}", hit.cells), dTxt, dCol);
                }
                const std::optional<double> nowWarp = workSummary_->warpUse(WorkCounter::Cells);
                if (pin.work->warpUse[cellIdx] && nowWarp) {
                    const double bPct = 100.0 * *pin.work->warpUse[cellIdx];
                    const double nPct = 100.0 * *nowWarp;
                    const auto [dTxt, dCol] = ppDeltaText(bPct, nPct, true);
                    addRow("Warp use, cells", std::format("{:.0f}%", bPct), std::format("{:.0f}%", nPct), dTxt, dCol);
                }
            }

            // Only compare trace times when both come from the exact same measurement source
            // (Quick timing vs Quick timing, or live timed frame vs live timed frame).
            if (pin.traceMs && *pin.traceMs > 0.0) {
                std::optional<double> nowMs;
                const TraceTime& measured = traceTimes_.at(activeTracer_);
                if (pin.traceFromQuickTiming) {
                    if (measured.cameraVersion == cameraVersion_ && measured.cameraVersion != 0 &&
                        !measured.fromNewShader)
                        nowMs = measured.milliseconds;
                } else if (!lastFrameCounted_ && traceMs_.value > 0.0) {
                    nowMs = traceMs_.value;
                }
                const char* label = pin.traceFromQuickTiming ? "Trace ms (Quick timing)" : "Trace ms (live frame)";
                if (nowMs) {
                    const auto [dTxt, dCol] = deltaText(*pin.traceMs, *nowMs, true);
                    addRow(label, std::format("{:.3f}", *pin.traceMs), std::format("{:.3f}", *nowMs), dTxt, dCol);
                    const double pinnedRate = core::megaRaysPerSecond(pin.rayCount, *pin.traceMs);
                    const double nowRate = core::megaRaysPerSecond(facts_.rayCount, *nowMs);
                    const auto [rTxt, rCol] = deltaText(pinnedRate, nowRate, false);
                    addRow("Mrays/s", std::format("{:.0f}", pinnedRate), std::format("{:.0f}", nowRate), rTxt, rCol);
                } else if (pin.traceFromQuickTiming) {
                    addRow(label, std::format("{:.3f}", *pin.traceMs), "-", "press M",
                           ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                }
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void ControlPanel::drawTracersTab()
{
    // Compact top strip: Quick timing, optional shader stats columns, live GPU telemetry.
    if (measuring()) {
        const std::size_t tracer = measurement_->tracer;
        ImGui::Text("Measuring %s (%zu of %zu)", tracerLabel(facts_.tracers.at(tracer).name), tracer + 1,
                    facts_.tracers.size());
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop")) {
            stopMeasuring();
        } else if (shaderIsNew(tracer)) {
            ImGui::SameLine();
            ImGui::TextDisabled("warm-up: %.0f s left", kNewShaderSeconds - shaderSeconds(tracer));
        }
    } else if (!windowFocused_) {
        ImGui::TextDisabled("Window in background: timing paused");
    } else if (ImGui::Button("Quick timing (M)")) {
        measureAll();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Shader stats", &showShaderStats_);
    wrappedTooltip("Show raw driver-reported shader statistics (registers, local/shared memory, binary size) as "
                   "columns. Always available in each row's hover tooltip.");

    if (gpuTelemetry_.available) {
        ImGui::SameLine(0.0f, 12.0f);
        std::string gpuLine = "GPU";
        if (gpuTelemetry_.graphicsClockMhz)
            gpuLine += std::format(" {} MHz", *gpuTelemetry_.graphicsClockMhz);
        if (gpuTelemetry_.temperatureC)
            gpuLine += std::format(" · {} C", *gpuTelemetry_.temperatureC);
        if (gpuTelemetry_.powerDrawW) {
            gpuLine += gpuTelemetry_.powerLimitW
                           ? std::format(" · {:.0f}/{:.0f} W", *gpuTelemetry_.powerDrawW, *gpuTelemetry_.powerLimitW)
                           : std::format(" · {:.0f} W", *gpuTelemetry_.powerDrawW);
        }
        if (!gpuTelemetry_.performanceState.empty())
            gpuLine += std::format(" · {}", gpuTelemetry_.performanceState);
        if (vsyncWaits_)
            ImGui::TextColored(kWarnColor, "%s (vsync on)", gpuLine.c_str());
        else
            ImGui::TextDisabled("%s", gpuLine.c_str());
        wrappedTooltip(vsyncWaits_
                           ? "Vsync is on: the GPU idles between frames and lowers its clock, making live rankings "
                             "unreliable. Turn Vsync off in Settings -> Output before Quick timing."
                           : "Live GPU clock, temperature, power draw, and performance state (via NVML).",
                       "Live GPU state");
    } else if (vsyncWaits_) {
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextColored(kWarnColor, "vsync on: low GPU clock");
    }
    ImGui::SameLine();
    helpMarker("Quick timing runs each tracer for 60 frames at this camera (after warm-up) and shows the median. "
               "Window numbers only; thesis numbers come from --benchmark. Click any row to activate it and compare "
               "other tracers against it.");

    // Gather optional driver shader statistic column names in order when Shader stats is enabled.
    std::vector<const PanelFacts::ShaderFigure*> statCols;
    if (showShaderStats_) {
        for (const PanelFacts::Tracer& tracer : facts_.tracers)
            for (const PanelFacts::ShaderFigure& stat : tracer.shaderStatistics)
                if (std::none_of(statCols.begin(), statCols.end(),
                                 [&](const PanelFacts::ShaderFigure* known) { return known->name == stat.name; }))
                    statCols.push_back(&stat);
    }

    const std::optional<double> floor = floorMilliseconds();
    std::optional<std::size_t> fastestIdx;
    double maxBarMs = 0.0;
    for (std::size_t i = 0; i < facts_.tracers.size(); ++i) {
        const TraceTime& t = traceTimes_[i];
        if (t.cameraVersion != 0 && t.milliseconds > maxBarMs)
            maxBarMs = t.milliseconds;
        const bool trusted = t.cameraVersion != 0 && t.cameraVersion == cameraVersion_ && !t.fromNewShader;
        if (trusted && facts_.tracers[i].findsHits && t.milliseconds > 0.0 &&
            (!fastestIdx || t.milliseconds < traceTimes_[*fastestIdx].milliseconds))
            fastestIdx = i;
    }

    const TraceTime& activeTime = traceTimes_.at(activeTracer_);
    const bool activeTimeValid = activeTime.cameraVersion != 0 && activeTime.milliseconds > 0.0;
    bool anyFromNewShader = false;

    const int numCols = 6 + (showShaderStats_ ? static_cast<int>(statCols.size()) : 0);
    if (ImGui::BeginTable("tracers_table", numCols, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        const float em = ImGui::GetFontSize();
        ImGui::TableSetupColumn("Tracer", ImGuiTableColumnFlags_WidthStretch, 1.8f);
        ImGui::TableSetupColumn("Mrays/s", ImGuiTableColumnFlags_WidthFixed, em * 4.4f);
        ImGui::TableSetupColumn("Trace ms", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("vs Active", ImGuiTableColumnFlags_WidthFixed, em * 5.4f);
        ImGui::TableSetupColumn("Structure", ImGuiTableColumnFlags_WidthFixed, em * 5.2f);
        ImGui::TableSetupColumn("Build", ImGuiTableColumnFlags_WidthFixed, em * 6.0f);
        std::vector<std::string> statTips;
        if (showShaderStats_) {
            for (const PanelFacts::ShaderFigure* s : statCols) {
                ImGui::TableSetupColumn(s->name.c_str(), ImGuiTableColumnFlags_WidthFixed);
                statTips.push_back(s->description + "\nRaw value reported by the driver for the timed shader.");
            }
        }
        std::vector<const char*> headers = {
            "Search structure and tracing backend. Click a row to switch active tracer; hover for full details.",
            "Million rays traced per second: rays of one frame / trace time. On the memory baseline row: the "
            "ceiling of this GPU here (only reading rays and writing hits).",
            "Median GPU trace time over 60 frames. Bar shows raw trace time; vertical tick marks the memory-only "
            "baseline. * = shader ran < 7 s (warm-up incomplete).",
            "Raw trace time relative to the active tracer (never divides subtracted baseline times).",
            "GPU VRAM of this tracer's search structure.",
            "One-time search structure build time for this scene (CPU or GPU).",
        };
        if (showShaderStats_) {
            for (const std::string& tip : statTips)
                headers.push_back(tip.c_str());
        }
        tableHeadersWithTooltips(headers);

        for (std::size_t i = 0; i < facts_.tracers.size(); ++i) {
            const PanelFacts::Tracer& tracer = facts_.tracers[i];
            const TraceTime& time = traceTimes_[i];
            const bool current = time.cameraVersion == cameraVersion_;
            const bool valid = time.cameraVersion != 0;
            const bool trusted = valid && current && !time.fromNewShader;
            anyFromNewShader = anyFromNewShader || (valid && time.fromNewShader);

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(tracerLabel(tracer.name), i == activeTracer_, ImGuiSelectableFlags_SpanAllColumns) &&
                !measuring())
                selectTracer(i);

            if (ImGui::IsItemHovered()) {
                const std::string title = std::format("{} (--tracer {})", tracerLabel(tracer.name), tracer.name);
                std::string body = tracer.method.empty() ? tracer.description : tracer.method;
                if (valid && time.milliseconds > 0.0) {
                    body += std::format("\nThroughput: {:.0f} Mrays/s",
                                        core::megaRaysPerSecond(facts_.rayCount, time.milliseconds));
                    if (!tracer.findsHits)
                        body += " (ceiling: only reading rays and writing hits)";
                }
                if (tracer.scratchBytes > 0)
                    body += std::format("\nBuild scratch (temporary): {}", formatBytes(tracer.scratchBytes));
                if (facts_.voxelCount > 0) {
                    body += std::format("\nBits/voxel: scene {:.2f}, structure {:.2f}, total {:.2f}",
                                        core::bitsPerVoxel(facts_.sceneBytes, facts_.voxelCount),
                                        core::bitsPerVoxel(tracer.memoryBytes, facts_.voxelCount),
                                        core::bitsPerVoxel(facts_.sceneBytes + tracer.memoryBytes, facts_.voxelCount));
                }
                for (const PanelFacts::ShaderFigure& stat : tracer.shaderStatistics) {
                    body += std::format("\n{}: {}", stat.name, formatShaderStatValue(stat));
                    if (isByteShaderStat(stat.name) && stat.value >= kUnexplainedShaderByteThreshold)
                        body += " [unexplained raw driver value]";
                }
                std::string footer = "Click row to make active.";
                if (tracer.findsHits &&
                    (!tracer.countsStructureSteps || !tracer.countsCycles || !tracer.warpsFollowRays)) {
                    footer += "\nCannot report: ";
                    bool firstMiss = true;
                    const auto add = [&](const char* what) {
                        if (!firstMiss)
                            footer += ", ";
                        firstMiss = false;
                        footer += what;
                    };
                    if (!tracer.countsStructureSteps)
                        add("search structure steps");
                    if (!tracer.countsCycles)
                        add("SM clock cycles");
                    if (!tracer.warpsFollowRays)
                        add("per-warp grouping");
                    footer += ".";
                }
                wrappedTooltip(body.c_str(), title.c_str(), footer.c_str());
            }

            // Mrays/s: the same measurement as Trace ms, per ray.
            ImGui::TableNextColumn();
            if (valid && time.milliseconds > 0.0)
                rightAligned(std::format("{:.0f}", core::megaRaysPerSecond(facts_.rayCount, time.milliseconds)),
                             !trusted);
            else
                rightAligned("-", true);

            // Trace ms + inline bar with baseline tick.
            ImGui::TableNextColumn();
            if (!valid) {
                ImGui::TextDisabled("-");
            } else {
                const ImVec2 cellPos = ImGui::GetCursorScreenPos();
                const float cellW = ImGui::GetContentRegionAvail().x;
                const float lineH = ImGui::GetTextLineHeight();
                if (maxBarMs > 0.0 && cellW > em * 4.5f) {
                    const float barX = cellPos.x + em * 4.2f;
                    const float barW = std::max(12.0f, cellW - em * 4.4f);
                    const float frac = static_cast<float>(std::clamp(time.milliseconds / maxBarMs, 0.0, 1.0));
                    ImDrawList* draw = ImGui::GetWindowDrawList();
                    const ImU32 fill = !tracer.findsHits                  ? IM_COL32(115, 125, 140, 130)
                                       : (fastestIdx && i == *fastestIdx) ? IM_COL32(78, 172, 126, 175)
                                       : i == activeTracer_               ? IM_COL32(94, 152, 224, 175)
                                                                          : IM_COL32(140, 150, 170, 120);
                    draw->AddRectFilled({barX, cellPos.y + 2.0f}, {barX + barW, cellPos.y + lineH - 2.0f},
                                        IM_COL32(34, 34, 38, 180), 2.0f);
                    draw->AddRectFilled({barX, cellPos.y + 2.0f},
                                        {barX + std::max(2.0f, frac * barW), cellPos.y + lineH - 2.0f}, fill, 2.0f);
                    if (floor && *floor > 0.0 && *floor <= maxBarMs) {
                        const float floorX = barX + static_cast<float>(*floor / maxBarMs) * barW;
                        draw->AddLine({floorX, cellPos.y + 1.0f}, {floorX, cellPos.y + lineH - 1.0f},
                                      IM_COL32(235, 235, 240, 190), 1.5f);
                    }
                }
                if (trusted)
                    ImGui::Text("%.3f", time.milliseconds);
                else
                    ImGui::TextDisabled("%.3f%s", time.milliseconds, time.fromNewShader ? "*" : "");
            }

            // vs Active (raw trace time ratio).
            ImGui::TableNextColumn();
            if (!valid || !activeTimeValid || !tracer.findsHits || !facts_.tracers[activeTracer_].findsHits) {
                rightAligned("-", true);
            } else if (i == activeTracer_) {
                rightAligned("1.00x", true);
            } else {
                const double ratio = time.milliseconds / activeTime.milliseconds;
                if (ratio < 0.985) {
                    rightAlignedColored(std::format("{:.2f}x fast", 1.0 / ratio),
                                        trusted ? kGoodColor : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                } else if (ratio > 1.015) {
                    rightAlignedColored(std::format("{:.2f}x slow", ratio),
                                        trusted ? kWarnColor : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                } else {
                    rightAligned("~1.00x", true);
                }
            }

            // Search structure memory
            ImGui::TableNextColumn();
            rightAligned(tracer.memoryBytes > 0 ? formatBytes(tracer.memoryBytes) : "-", tracer.memoryBytes == 0);

            // Build time
            ImGui::TableNextColumn();
            rightAligned(tracer.buildMilliseconds > 0.0
                             ? std::format("{:.1f} ms {}", tracer.buildMilliseconds, tracer.buildOnCpu ? "CPU" : "GPU")
                             : "-",
                         tracer.buildMilliseconds <= 0.0);

            if (showShaderStats_) {
                for (const PanelFacts::ShaderFigure* s : statCols) {
                    ImGui::TableNextColumn();
                    const auto own =
                        std::find_if(tracer.shaderStatistics.begin(), tracer.shaderStatistics.end(),
                                     [&](const PanelFacts::ShaderFigure& fig) { return fig.name == s->name; });
                    if (own == tracer.shaderStatistics.end())
                        rightAligned("-", true);
                    else
                        rightAligned(formatShaderStatValue(*own));
                }
            }
        }
        ImGui::EndTable();
    }

    if (anyFromNewShader)
        ImGui::TextDisabled("* new shader (< 7 s of use): warm-up incomplete");
    for (const std::string& skipped : facts_.skippedTracers) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kProblemColor, "Not available: %s", skipped.c_str());
        ImGui::PopTextWrapPos();
    }

    // Compact 1-line frame breakdown bar.
    ImGui::Spacing();
    const double totalFrameMs = rayGenerationMs_.value + traceMs_.value + shadingMs_.value;
    ImGui::TextDisabled("Frame: Gen %.3f · Trace %.3f · Shade %.3f = %.3f ms (%s)", rayGenerationMs_.value,
                        traceMs_.value, shadingMs_.value, totalFrameMs,
                        lastFrameCounted_ ? "counting shader" : "timed shader");
    if (totalFrameMs > 0.0) {
        const std::array<BarSegment, 3> stageBars{{
            {"Ray generation", rayGenerationMs_.value, kBarPalette[0],
             std::format("Ray generation: {:.3f} ms ({:.1f}%)\nWrites {} B/ray.", rayGenerationMs_.value,
                         100.0 * rayGenerationMs_.value / totalFrameMs, kRayBytes)},
            {"Trace", traceMs_.value, kBarPalette[1],
             std::format("Active tracer: {:.3f} ms ({:.1f}%)\nReads rays ({} B) and writes hits ({} B).",
                         traceMs_.value, 100.0 * traceMs_.value / totalFrameMs, kRayBytes, kHitBytes)},
            {"Shading", shadingMs_.value, kBarPalette[2],
             std::format("Shading / resolve: {:.3f} ms ({:.1f}%)", shadingMs_.value,
                         100.0 * shadingMs_.value / totalFrameMs)},
        }};
        drawStackedBar("##frame_stages", stageBars, 8.0f, false);
    }
}

void ControlPanel::drawWorkSummary()
{
    const bool liveView = resolve::showsWork(shading_.mode);
    const PanelFacts::Tracer& active = facts_.tracers.at(activeTracer_);
    if (!active.countsWork) {
        ImGui::TextDisabled("This tracer does not count per-ray work.");
        return;
    }

    // Compact top control line.
    if (liveView) {
        ImGui::TextDisabled("Live work view (updates ~1/s)");
    } else {
        ImGui::BeginDisabled(measuring() || sampleWorkOnce_);
        if (ImGui::Button(workSummary_ ? "Resample" : "Sample this frame"))
            requestWorkSample();
        ImGui::EndDisabled();
        wrappedTooltip("Runs a single counting frame (without leaving your current view or affecting timed trace "
                       "measurements) to populate this table.");
    }
    if (workSummary_ && workSummary_->rays() > 0) {
        const double hitRate =
            100.0 * static_cast<double>(workSummary_->raysWithHit()) / static_cast<double>(workSummary_->rays());
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::Text("Hits: %.1f%%", hitRate);
        ImGui::SameLine();
        ImGui::TextDisabled("(%s / %s rays)", groupedDigits(workSummary_->raysWithHit()).c_str(),
                            groupedDigits(workSummary_->rays()).c_str());
        if (!costliestIsCurrent()) {
            ImGui::SameLine();
            ImGui::TextColored(kWarnColor, "earlier view");
        }
    }

    if (!workSummary_ || workSummary_->rays() == 0) {
        ImGui::Spacing();
        if (sampleWorkOnce_ || liveView)
            ImGui::TextDisabled("Sampling next frame on the GPU ...");
        else
            ImGui::TextDisabled("Click \"Sample this frame\" to measure per-ray work here, or choose a work view (6 to "
                                "=, C).");
        return;
    }

    const RayWorkSummary& summary = *workSummary_;
    const RayWorkSummary::Means all = summary.meanPerRay();
    const RayWorkSummary::Means hit = summary.meanPerRayWithHit();
    const core::RayWork& most = summary.most();
    const bool warps = summary.warpSize() > 0;

    if (!ImGui::BeginTable("work_layout", 2, ImGuiTableFlags_SizingStretchProp))
        return;
    ImGui::TableSetupColumn("table", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("histogram", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();

    const WorkCounter shown = activeTracerCounts(histogramCounter_) ? histogramCounter_ : WorkCounter::PrimitiveTests;
    const bool showPinCol = pinned_ && pinned_->work.has_value();
    const int cols = 7 + (warps ? 1 : 0) + (showPinCol ? 1 : 0);
    if (ImGui::BeginTable("work_table", cols, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Counter", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Per hit", ImGuiTableColumnFlags_WidthFixed);
        if (showPinCol)
            ImGui::TableSetupColumn("vs Pin", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("All", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("p99", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Max", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Miss %", ImGuiTableColumnFlags_WidthFixed);
        if (warps)
            ImGui::TableSetupColumn("Warp use", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);

        const std::string warpTip =
            std::format("sum(ray count) / sum({0} x warp_max) across all warps.\n"
                        "100% means every ray in each {0}-lane warp recorded the same count of this counter.",
                        facts_.warpSize);
        std::vector<const char*> headers = {
            "Work counter from the counting shader. Click a row to plot its histogram on the right; hover for p50 and "
            "p90.",
            "Mean over rays with a hit.",
        };
        if (showPinCol)
            headers.push_back("Change in Per-hit mean vs pinned baseline.");
        headers.push_back("Mean over all rays (hits and misses).");
        headers.push_back("99th percentile among rays with count > 0. Hover row for p50 and p90.");
        headers.push_back("Highest count of any single ray in the frame.");
        headers.push_back("Share of total count spent on rays that missed.");
        if (warps)
            headers.push_back(warpTip.c_str());
        headers.push_back("Open the Ray Inspector on the ray with the highest count.");
        tableHeadersWithTooltips(headers);

        const auto row = [&](const char* name, WorkCounter counter, double perRay, double perHit, std::uint32_t largest,
                             const char* tip) {
            const std::size_t idx = static_cast<std::size_t>(counter);
            const double p50 = summary.percentile(counter, 0.5);
            const double p90 = summary.percentile(counter, 0.9);
            const double p99 = summary.percentile(counter, 0.99);
            const std::optional<double> missShare = summary.missWorkShare(counter);
            ImGui::PushID(static_cast<int>(counter));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(name, shown == counter,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
                histogramCounter_ = counter;
            const std::string rowDetail =
                std::format("{}\np50 = {} · p90 = {} · p99 = {}", tip, resolve::formatCount(p50),
                            resolve::formatCount(p90), resolve::formatCount(p99));
            wrappedTooltip(rowDetail.c_str(), name, "Click row to plot its histogram.");

            ImGui::TableNextColumn();
            rightAligned(std::format("{:.2f}", perHit));
            if (showPinCol) {
                ImGui::TableNextColumn();
                const auto [dTxt, dCol] = deltaText(pinned_->work->meanHit[idx], perHit, true);
                rightAlignedColored(dTxt, dCol);
            }
            ImGui::TableNextColumn();
            rightAligned(std::format("{:.2f}", perRay), true);
            ImGui::TableNextColumn();
            rightAligned(resolve::formatCount(p99));
            ImGui::TableNextColumn();
            rightAligned(std::to_string(largest));
            ImGui::TableNextColumn();
            if (missShare)
                rightAligned(std::format("{:.0f}%", 100.0 * *missShare), true);
            else
                rightAligned("-", true);
            if (warps) {
                ImGui::TableNextColumn();
                if (const std::optional<double> use = summary.warpUse(counter))
                    rightAligned(std::format("{:.0f}%", 100.0 * *use));
                else
                    rightAligned("-", true);
            }
            ImGui::TableNextColumn();
            const bool current = costliestIsCurrent();
            ImGui::BeginDisabled(largest == 0 || !current);
            if (ImGui::ArrowButton("costliest", ImGuiDir_Right))
                inspectCostliest(counter);
            ImGui::EndDisabled();
            if (!current) {
                wrappedTooltipWhenDisabled("Camera moved since this sample. Click Resample first.");
            } else if (largest == 0) {
                wrappedTooltipWhenDisabled("Zero count for every ray in this frame.");
            } else {
                const std::string tipText = std::format("Inspect the ray with the highest count ({}).", largest);
                wrappedTooltipWhenDisabled(tipText.c_str());
            }
            ImGui::PopID();
        };

        const std::string structureTip =
            active.structureStep.empty()
                ? std::string("Steps through the tracer's search structure.")
                : std::format("Steps through the tracer's search structure ({}).", active.structureStep);
        if (activeTracerCounts(WorkCounter::StructureSteps))
            row("Search structure steps", WorkCounter::StructureSteps, all.structureSteps, hit.structureSteps,
                most.structureSteps, structureTip.c_str());
        row("Primitives tested", WorkCounter::PrimitiveTests, all.primitiveTests, hit.primitiveTests,
            most.primitiveTests, "Primitive boxes handed by the search structure to the primitive test.");
        if (most.mipmapCells > 0 || most.mipmapSkips > 0 ||
            (!facts_.encodings.empty() && facts_.encodings.at(facts_.encoding).skipsEmptySpace)) {
            row("Mipmap cells read", WorkCounter::MipmapCells, all.mipmapCells, hit.mipmapCells, most.mipmapCells,
                "16-bit [min, max] mipmap cells read inside bricks.");
            row("  skipped squares", WorkCounter::MipmapSkips, all.mipmapSkips, hit.mipmapSkips, most.mipmapSkips,
                "2^L x 2^L cell squares skipped in one step.");
        }
        row("Cells visited", WorkCounter::Cells, all.cells, hit.cells, most.cells, "2D cells walked inside bricks.");
        row("Runs tested", WorkCounter::Runs, all.runs, hit.runs, most.runs, "RLE runs tested in multi-voxel cells.");
        if (activeTracerCounts(WorkCounter::Cycles))
            row("GPU clock cycles", WorkCounter::Cycles, all.cycles, hit.cycles, most.cycles,
                "SM clock cycles from ray start to warp completion (counting shader; not a thesis timing).");
        ImGui::EndTable();
    }

    // Compact stacked bars for Hit Cell Kind and Largest Skipped Square.
    const auto& cells = summary.hitsByCellKind();
    const std::uint64_t hitsInCells =
        cells[THESIS_HIT_CELL_HEIGHT] + cells[THESIS_HIT_CELL_ONE_RUN] + cells[THESIS_HIT_CELL_SEVERAL_RUNS];
    if (hitsInCells > 0) {
        ImGui::Spacing();
        ImGui::TextDisabled("Cell kind at the hit (view 9)");
        const std::array<BarSegment, 3> hitBars{{
            {"Height", static_cast<double>(cells[THESIS_HIT_CELL_HEIGHT]), kBarPalette[1],
             std::format("Height cell: {} hits ({})", groupedDigits(cells[THESIS_HIT_CELL_HEIGHT]),
                         shareText(cells[THESIS_HIT_CELL_HEIGHT], hitsInCells))},
            {"1 run", static_cast<double>(cells[THESIS_HIT_CELL_ONE_RUN]), kBarPalette[0],
             std::format("One run: {} hits ({})", groupedDigits(cells[THESIS_HIT_CELL_ONE_RUN]),
                         shareText(cells[THESIS_HIT_CELL_ONE_RUN], hitsInCells))},
            {"2+ runs", static_cast<double>(cells[THESIS_HIT_CELL_SEVERAL_RUNS]), kBarPalette[3],
             std::format("Several runs: {} hits ({})", groupedDigits(cells[THESIS_HIT_CELL_SEVERAL_RUNS]),
                         shareText(cells[THESIS_HIT_CELL_SEVERAL_RUNS], hitsInCells))},
        }};
        drawStackedBar("##hit_cell_bar", hitBars, 10.0f, true);
    }
    if (most.skippedLevels != 0) {
        ImGui::TextDisabled("Largest mipmap square skipped (view =)");
        std::vector<BarSegment> skipBars;
        const auto& byLevel = summary.raysByLargestSkip();
        for (std::size_t level = 0; level < byLevel.size(); ++level) {
            if (byLevel[level] == 0)
                continue;
            const std::string lbl = level == 0 ? std::string("none") : std::format("{0}x{0}", 1u << level);
            skipBars.push_back({lbl, static_cast<double>(byLevel[level]),
                                level == 0 ? IM_COL32(82, 86, 94, 255) : kBarPalette[(level - 1) % kBarPalette.size()],
                                std::format("{}: {} rays ({})", lbl, groupedDigits(byLevel[level]),
                                            shareText(byLevel[level], summary.rays()))});
        }
        drawStackedBar("##skip_bar", skipBars, 10.0f, true);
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
    const RayWorkSummary& summary = *workSummary_;
    const auto missRays = summary.octaves(counter, false);
    const auto hitRays = summary.octaves(counter, true);
    const auto missWork = summary.octaveWork(counter, false);
    const auto hitWork = summary.octaveWork(counter, true);

    std::size_t last = 0;
    double totalWork = 0.0;
    for (std::size_t k = 0; k < missRays.size(); ++k) {
        if (missRays[k] + hitRays[k] > 0)
            last = k;
        totalWork += missWork[k] + hitWork[k];
    }

    static constexpr const char* kNames[] = {"Search structure steps", "Primitives tested", "Mipmap cells read",
                                             "Skipped squares",        "Cells visited",     "Runs tested",
                                             "GPU clock cycles"};
    ImGui::TextUnformatted(kNames[static_cast<std::size_t>(counter)]);
    ImGui::SameLine();
    if (ImGui::RadioButton("Rays##hist", !histogramWorkShare_))
        histogramWorkShare_ = false;
    wrappedTooltip("Number of rays per power-of-two bucket (log height).");
    ImGui::SameLine();
    if (ImGui::RadioButton("Work share##hist", histogramWorkShare_))
        histogramWorkShare_ = true;
    wrappedTooltip("Share of total count contributed by each bucket (linear height).");

    const ImU32 missColor = IM_COL32(102, 138, 192, 255);
    const ImU32 hitColor = ImGui::ColorConvertFloat4ToU32(kHighlightColor);
    ImGui::SameLine();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(hitColor), "hit");
    ImGui::SameLine();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(missColor), "miss");

    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float width = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    const float height = std::max(72.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing());
    ImGui::InvisibleButton("##histogram", {width, height});
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(corner, {corner.x + width, corner.y + height}, IM_COL32(24, 24, 28, 255), 2.0f);

    const std::size_t bars = last + 1;
    const float barWidth = width / static_cast<float>(bars);
    double tallest = 1e-9;
    for (std::size_t k = 0; k < bars; ++k) {
        const double v =
            histogramWorkShare_ ? (missWork[k] + hitWork[k]) : static_cast<double>(missRays[k] + hitRays[k]);
        tallest = std::max(tallest, v);
    }
    const double logTop = std::log10(1.0 + tallest);
    const auto heightOf = [&](double v) -> float {
        if (v <= 0.0)
            return 0.0f;
        const double frac = histogramWorkShare_ ? (v / tallest) : (std::log10(1.0 + v) / logTop);
        return static_cast<float>(frac) * (height - 14.0f);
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
        const double hVal = histogramWorkShare_ ? hitWork[k] : static_cast<double>(hitRays[k]);
        const double mVal = histogramWorkShare_ ? missWork[k] : static_cast<double>(missRays[k]);
        const double sum = hVal + mVal;
        const float whole = heightOf(sum);
        const float hitHeight = sum > 0.0 ? whole * static_cast<float>(hVal / sum) : 0.0f;
        draw->AddRectFilled({left, bottom - whole}, {right, bottom - hitHeight}, missColor);
        draw->AddRectFilled({left, bottom - hitHeight}, {right, bottom}, hitColor);
        if (hovered && ImGui::GetIO().MousePos.x >= left - 1.0f && ImGui::GetIO().MousePos.x < right + 1.0f) {
            const double workPct = totalWork > 0.0 ? 100.0 * (hitWork[k] + missWork[k]) / totalWork : 0.0;
            ImGui::SetTooltip("Count %s\nRays with hit: %s\nRays that missed: %s\nShare of total count: %.1f%%",
                              rangeOf(k).c_str(), groupedDigits(hitRays[k]).c_str(), groupedDigits(missRays[k]).c_str(),
                              workPct);
        }
    }

    struct Marker {
        const char* label;
        double value;
        ImU32 color;
    };
    const std::array<Marker, 3> markers{{
        {"p50", summary.percentile(counter, 0.5), IM_COL32(130, 214, 155, 210)},
        {"p90", summary.percentile(counter, 0.9), IM_COL32(238, 198, 92, 210)},
        {"p99", summary.percentile(counter, 0.99), IM_COL32(246, 118, 96, 230)},
    }};
    float lastLabelRight = corner.x - 100.0f;
    for (const Marker& m : markers) {
        if (m.value <= 0.0)
            continue;
        const float px = corner.x + octavePosition(m.value, bars) * barWidth;
        draw->AddLine({px, corner.y + 12.0f}, {px, corner.y + height}, m.color, 1.5f);
        const float textW = ImGui::CalcTextSize(m.label).x;
        const float lx = std::clamp(px - 0.5f * textW, corner.x + 1.0f, corner.x + width - textW - 1.0f);
        if (lx > lastLabelRight + 2.0f) {
            draw->AddText({lx, corner.y + 1.0f}, m.color, m.label);
            lastLabelRight = lx + textW;
        }
    }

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

void ControlPanel::drawDataMemoryTab()
{
    const PanelFacts::Tracer& active = facts_.tracers.at(activeTracer_);
    const std::vector<FigureSection> sections = sceneSections(facts_);

    // Compact top strip: Raw tables toggle + concise factual identity.
    ImGui::Checkbox("Raw tables", &showRawSceneTables_);
    wrappedTooltip("Switch between compact stacked bars (default) and expanded numeric tables.");
    ImGui::SameLine(0.0f, 12.0f);
    std::string header = sceneFile(facts_);
    if (facts_.voxelCount > 0)
        header += std::format(" · {} voxels · {} primitives", groupedDigits(facts_.voxelCount),
                              groupedDigits(facts_.primitiveCount));
    if (facts_.encodeMilliseconds > 0.0)
        header += std::format(" · encoded in {:.0f} ms", facts_.encodeMilliseconds);
    ImGui::TextDisabled("%s", header.c_str());

    if (showRawSceneTables_) {
        const PinnedBaseline* ref = pinned_ ? &*pinned_ : nullptr;
        const float colWidth = ImGui::GetFontSize() * (ref ? 25.0f : 18.0f);
        const int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / colWidth), 1,
                                       std::max(1, static_cast<int>(sections.size())));
        std::size_t rowsInAll = 0;
        for (const FigureSection& s : sections)
            rowsInAll += s.rows.size() + 2;
        const std::size_t rowsPerCol = (rowsInAll + static_cast<std::size_t>(columns) - 1) / columns;
        std::vector<int> columnOf(sections.size(), 0);
        for (std::size_t i = 0, rows = 0, col = 0; i < sections.size(); ++i) {
            const std::size_t h = sections[i].rows.size() + 2;
            if (rows > 0 && rows + h / 2 > rowsPerCol && col + 1 < static_cast<std::size_t>(columns)) {
                ++col;
                rows = 0;
            }
            columnOf[i] = static_cast<int>(col);
            rows += h;
        }
        if (ImGui::BeginTable("raw_scene_layout", columns,
                              ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX)) {
            for (int col = 0; col < columns; ++col) {
                ImGui::TableNextColumn();
                for (std::size_t i = 0; i < sections.size(); ++i) {
                    if (columnOf[i] != col)
                        continue;
                    const FigureSection& section = sections[i];
                    ImGui::SeparatorText(section.title.c_str());
                    const int tCols = 2 + (section.partsOfWhole ? 1 : 0) + (ref ? 2 : 0);
                    if (!ImGui::BeginTable(section.title.c_str(), tCols,
                                           ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV))
                        continue;
                    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthFixed);
                    if (section.partsOfWhole)
                        ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthFixed);
                    if (ref) {
                        ImGui::TableSetupColumn("Pinned", ImGuiTableColumnFlags_WidthFixed);
                        ImGui::TableSetupColumn("Change", ImGuiTableColumnFlags_WidthFixed);
                    }
                    ImGui::TableHeadersRow();
                    for (const Figure& fig : section.rows) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        if (fig.total)
                            ImGui::TextDisabled("%s", fig.label.c_str());
                        else
                            ImGui::TextUnformatted(fig.label.c_str());
                        ImGui::TableNextColumn();
                        const std::string text = figureText(fig);
                        if (fig.kind == FigureKind::Text)
                            ImGui::TextUnformatted(text.c_str());
                        else
                            rightAligned(text, fig.total);
                        if (section.partsOfWhole) {
                            ImGui::TableNextColumn();
                            if (!fig.total && section.whole > 0.0)
                                rightAligned(std::format("{:.1f}%", 100.0 * fig.value / section.whole));
                        }
                        if (ref) {
                            const auto kept = ref->sceneValues.find(referenceKey(section, fig));
                            ImGui::TableNextColumn();
                            if (kept == ref->sceneValues.end())
                                rightAligned("-", true);
                            else
                                rightAligned(kept->second.text, true);
                            ImGui::TableNextColumn();
                            if (kept != ref->sceneValues.end() && kept->second.number && fig.kind != FigureKind::Text) {
                                const auto [dTxt, dCol] = deltaText(*kept->second.number, fig.value, true);
                                rightAlignedColored(dTxt, dCol);
                            } else if (kept != ref->sceneValues.end()) {
                                rightAligned(kept->second.text == fig.text ? "same" : "other",
                                             kept->second.text == fig.text);
                            }
                        }
                    }
                    ImGui::EndTable();
                }
            }
            ImGui::EndTable();
        }
        return;
    }

    // Compact 2-column layout:
    //   Left:  GPU VRAM bar, unified Bits/voxel budget table, clickable encoding comparison.
    //   Right: Generic compact stacked bars and analysis tables (no encoding-specific keys).
    if (!ImGui::BeginTable("data_memory_layout", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX))
        return;
    ImGui::TableSetupColumn("memory_col", ImGuiTableColumnFlags_WidthStretch, 1.05f);
    ImGui::TableSetupColumn("encoding_col", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();

    const std::uint64_t totalGpuBytes = facts_.sceneBytes + active.memoryBytes + facts_.rayAndHitBytes;
    if (totalGpuBytes > 0) {
        std::string vramLabel = std::format("GPU memory: {}", formatBytes(totalGpuBytes));
        if (facts_.deviceLocalBytes > 0) {
            vramLabel +=
                std::format(" ({:.1f}% of {} VRAM)",
                            100.0 * static_cast<double>(totalGpuBytes) / static_cast<double>(facts_.deviceLocalBytes),
                            formatBytes(facts_.deviceLocalBytes));
        }
        ImGui::TextDisabled("%s", vramLabel.c_str());
        const std::array<BarSegment, 3> vramBars{{
            {"Scene", static_cast<double>(facts_.sceneBytes), kBarPalette[0],
             std::format("Encoded scene buffers: {}", formatBytes(facts_.sceneBytes))},
            {"Search structure", static_cast<double>(active.memoryBytes), kBarPalette[1],
             std::format("{} search structure: {}", tracerLabel(active.name), formatBytes(active.memoryBytes))},
            {"Rays + hits", static_cast<double>(facts_.rayAndHitBytes), IM_COL32(105, 110, 122, 255),
             std::format("Ray ({} B) + Hit ({} B) = {} B/pixel ({}x{}): {}", kRayBytes, kHitBytes,
                         kRayAndHitBytesPerPixel, facts_.width, facts_.height, formatBytes(facts_.rayAndHitBytes))},
        }};
        drawStackedBar("##vram_bar", vramBars, 10.0f, true);
    }

    const std::uint64_t scenePlusStruct = facts_.sceneBytes + active.memoryBytes;
    const bool hasVoxels = facts_.voxelCount > 0;
    if (ImGui::BeginTable("memory_budget", hasVoxels ? 4 : 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("GPU buffer", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthFixed);
        if (hasVoxels)
            ImGui::TableSetupColumn("Bits/vox", ImGuiTableColumnFlags_WidthFixed);
        std::vector<const char*> headers = {
            "Scene GPU buffers plus the active tracer's search structure. Hover any row for details.",
            "GPU VRAM allocated for this component.",
            "Share of (scene + search structure) VRAM.",
        };
        if (hasVoxels)
            headers.push_back("Bytes x 8 / filled voxels.");
        tableHeadersWithTooltips(headers);

        const auto budgetRow = [&](const std::string& name, std::uint64_t bytes, const std::string& desc,
                                   bool showShare, bool highlight, bool muted) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (highlight)
                ImGui::TextColored(kAccentTextColor, "%s", name.c_str());
            else if (muted)
                ImGui::TextDisabled("%s", name.c_str());
            else
                ImGui::TextUnformatted(name.c_str());
            if (!desc.empty()) {
                const std::string title = std::format("{} ({})", name, formatBytes(bytes));
                wrappedTooltip(desc.c_str(), title.c_str());
            }
            ImGui::TableNextColumn();
            rightAligned(formatBytes(bytes), muted);
            ImGui::TableNextColumn();
            if (showShare && scenePlusStruct > 0)
                rightAligned(
                    std::format("{:.1f}%", 100.0 * static_cast<double>(bytes) / static_cast<double>(scenePlusStruct)),
                    muted);
            else
                rightAligned("-", true);
            if (hasVoxels) {
                ImGui::TableNextColumn();
                if (showShare)
                    rightAligned(std::format("{:.2f}", core::bitsPerVoxel(bytes, facts_.voxelCount)), muted);
                else
                    rightAligned("-", true);
            }
        };

        for (const PanelFacts::SceneBuffer& buf : facts_.sceneBuffers)
            budgetRow(buf.name, buf.bytes, buf.description, true, false, false);
        budgetRow("Scene subtotal", facts_.sceneBytes, "All encoded scene buffers on the GPU (shared by all tracers).",
                  true, false, true);
        if (active.memoryBytes > 0) {
            budgetRow(std::format("Search structure ({})", tracerLabel(active.name)), active.memoryBytes,
                      "Search structure built for the active tracer.", true, false, false);
            budgetRow("Scene + structure", scenePlusStruct,
                      "Total GPU memory of the scene and active search structure.", true, true, false);
        }
        budgetRow("Rays + hits", facts_.rayAndHitBytes,
                  std::format("Per-frame ray ({} B) and hit ({} B) buffers ({}x{} = {} B/pixel).", kRayBytes, kHitBytes,
                              facts_.width, facts_.height, kRayAndHitBytesPerPixel),
                  false, false, true);
        ImGui::EndTable();
    }

    if (!facts_.encodings.empty()) {
        ImGui::Spacing();
        if (ImGui::BeginTable("encoding_compare", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn(std::format("Encoding ({})", bricksText()).c_str(),
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Scene size", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn("Bits/vox", ImGuiTableColumnFlags_WidthFixed);
            static constexpr std::array<const char*, 3> kEncHeaders = {
                "Click a row to switch to this encoding and measure its exact VRAM.",
                "Scene GPU VRAM at the active brick and leaf size ('-' = not built yet).",
                "Scene bytes x 8 / filled voxels.",
            };
            tableHeadersWithTooltips(kEncHeaders);
            const bool locked = measuring() || !loading_.empty();
            for (std::size_t i = 0; i < facts_.encodings.size(); ++i) {
                const std::optional<EncodingSize>& sz = encodingSizes_[i];
                const std::string lbl = facts_.encodingChoices.describe(i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Selectable(lbl.c_str(), i == facts_.encoding, ImGuiSelectableFlags_SpanAllColumns) &&
                    !locked && i != facts_.encoding) {
                    wantedEncoding_ = i;
                    problem_.clear();
                    keepLeafSizeValid();
                }
                if (ImGui::IsItemHovered()) {
                    const std::string title = std::format("{} (--encoding {})", lbl, facts_.encodings[i].name);
                    const std::string footer = sz ? std::format("Measured ({}): {} ({:.2f} scene bits/voxel)",
                                                                bricksText(), formatBytes(sz->bytes), sz->bitsPerVoxel)
                                                  : std::string("Click row to encode and measure VRAM.");
                    wrappedTooltip(facts_.encodings[i].description.c_str(), title.c_str(), footer.c_str());
                }
                ImGui::TableNextColumn();
                rightAligned(sz ? formatBytes(sz->bytes) : "-", !sz);
                ImGui::TableNextColumn();
                rightAligned(sz ? std::format("{:.2f}", sz->bitsPerVoxel) : "-", !sz);
            }
            ImGui::EndTable();
        }
    }

    // Right column: strictly generic encoding statistics & analysis (stacked bars + compact tables).
    ImGui::TableNextColumn();
    const PinnedBaseline* ref = pinned_ ? &*pinned_ : nullptr;
    for (const FigureSection& section : sections) {
        if (section.key == "encoded")
            continue;
        if (section.partsOfWhole && section.whole > 0.0) {
            ImGui::TextUnformatted(section.title.c_str());
            if (!section.tip.empty())
                wrappedTooltip(section.tip.c_str(), section.title.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(total %s)", statisticText(section.whole).c_str());

            std::vector<BarSegment> segs;
            std::size_t colorIdx = 0;
            for (const Figure& fig : section.rows) {
                if (fig.total)
                    continue;
                const double pct = 100.0 * fig.value / section.whole;
                std::string tip = std::format("{}: {} ({:.1f}%)", fig.label, statisticText(fig.value), pct);
                if (ref) {
                    if (const auto it = ref->sceneValues.find(referenceKey(section, fig));
                        it != ref->sceneValues.end() && it->second.number) {
                        const auto [dTxt, ignored] = deltaText(*it->second.number, fig.value, true);
                        tip += std::format("\nPinned: {} ({})", it->second.text, dTxt);
                    }
                }
                segs.push_back({fig.label, fig.value, kBarPalette[colorIdx % kBarPalette.size()], std::move(tip)});
                ++colorIdx;
            }
            drawStackedBar(("##bar_" + section.title).c_str(), segs, 11.0f, true);
            ImGui::Spacing();
        } else {
            ImGui::SeparatorText(section.title.c_str());
            if (!section.tip.empty())
                wrappedTooltip(section.tip.c_str(), section.title.c_str());
            if (ImGui::BeginTable(("##kv_" + section.title).c_str(), ref ? 3 : 2,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
                ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthFixed);
                if (ref)
                    ImGui::TableSetupColumn("vs Pin", ImGuiTableColumnFlags_WidthFixed);
                for (const Figure& fig : section.rows) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(fig.label.c_str());
                    ImGui::TableNextColumn();
                    rightAligned(figureText(fig));
                    if (ref) {
                        ImGui::TableNextColumn();
                        if (const auto it = ref->sceneValues.find(referenceKey(section, fig));
                            it != ref->sceneValues.end() && it->second.number && fig.kind != FigureKind::Text) {
                            const auto [dTxt, dCol] = deltaText(*it->second.number, fig.value, true);
                            rightAlignedColored(dTxt, dCol);
                        } else {
                            rightAligned("-", true);
                        }
                    }
                }
                ImGui::EndTable();
            }
        }
    }

    // Any extra top-level scalar statistics reported by the encoding (strictly generic).
    if (!sections.empty() && sections.front().key == "encoded") {
        std::vector<const Figure*> extras;
        static constexpr std::array<std::string_view, 10> kCoreLabels = {
            "Encoding", "Brick size", "Leaf size",    "Bricks",           "Primitives",
            "Boxes",    "Filled",     "Scene memory", "Scene bits/voxel", "Encode"};
        for (const Figure& fig : sections.front().rows) {
            if (std::find(kCoreLabels.begin(), kCoreLabels.end(), fig.label) == kCoreLabels.end())
                extras.push_back(&fig);
        }
        if (!extras.empty()) {
            ImGui::SeparatorText("Other encoding counts");
            for (const Figure* fig : extras) {
                ImGui::TextDisabled("%s:", fig->label.c_str());
                ImGui::SameLine();
                ImGui::TextUnformatted(figureText(*fig).c_str());
            }
        }
    }

    ImGui::EndTable();
}

void ControlPanel::drawComparison()
{
    std::vector<std::string> choices;
    const bool surface = facts_.tracers.at(activeTracer_).findsHits;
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
        helpMarker("Runs the benchmark protocol (warm-up, repeats, median) on both runs using the exact same frozen "
                   "camera rays, checks hit agreement within tolerance, and saves both results files. The window "
                   "pauses while it runs.");
        if (compareRequest_) {
            ImGui::SameLine();
            ImGui::TextColored(kWarnColor, "Measuring ...");
        }
    }

    if (!result_)
        return;

    const auto& result = *result_;
    const core::HitComparison& same = result.hits;

    // Compact 1-line agreement banner (within tolerance, never claiming bit-exact).
    if (same.agrees()) {
        ImGui::TextColored(kGoodColor, "Hits agree (within %.0e rel. tolerance)",
                           static_cast<double>(core::HitComparison::kRelativeTolerance));
        ImGui::SameLine();
        ImGui::TextDisabled("(%s hits · %s misses · %s touching · max rel. err %.1e)",
                            groupedDigits(same.bothHit).c_str(), groupedDigits(same.bothMiss).c_str(),
                            groupedDigits(same.primitiveMismatch + same.attributeMismatch).c_str(),
                            same.maxRelativeDistanceError);
        ImGui::SameLine();
        if (ImGui::SmallButton(showAgreementDetails_ ? "Hide details" : "Details"))
            showAgreementDetails_ = !showAgreementDetails_;
    } else {
        ImGui::TextColored(kProblemColor, "Different hits: %s of %s rays disagree",
                           groupedDigits(same.disagreements()).c_str(), groupedDigits(same.rays).c_str());
    }

    if ((!same.agrees() || showAgreementDetails_) &&
        ImGui::BeginTable("hit_agreement", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        for (const char* name :
             {"Rays", "Both hit", "Both miss", "Hit vs miss", "Distance", "Face", "Touching", "Max rel. err"})
            ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthStretch);
        static constexpr std::array<const char*, 8> kAgreementHeaders = {
            "Identical rays traced by both runs.",
            "Both runs hit within relative distance tolerance.",
            "Both runs missed.",
            "One run hit and the other missed (disagreement).",
            "Both hit, distances differ beyond tolerance (disagreement).",
            "Same primitive at same distance, different face (disagreement).",
            "Same distance on a touching voxel/primitive (both answers valid).",
            "Largest relative distance difference among rays where both hit.",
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

    if (result.rows.empty())
        return;
    const ViewMeasurement& first = result.rows.front();

    if (ImGui::BeginTable("comparison", 11, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Tracer", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Mipmap", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Mrays/s", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Trace ms", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Speedup", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Spread", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Primitives/hit", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Cells/hit", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Warp use", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Total MiB", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        static constexpr std::array<const char*, 11> kCompareHeaders = {
            "Tracer measured by the benchmark protocol on the frozen rays of this camera.",
            "Whether brick-level min/max mipmap empty-space skipping was on.",
            "Million rays traced per second: rays of one frame / median trace time.",
            "Median GPU trace time across benchmark repeats. Red '!' = warm-up did not settle.",
            "Raw trace time ratio relative to the first row.",
            "(slowest - fastest) / median across repeats. Clean runs stay <= 3%.",
            "Mean primitive tests per hitting ray.",
            "Mean cells visited per hitting ray ('-' when no cells were visited or no rays hit).",
            "Warp use for cells visited.",
            "GPU memory of scene buffers + search structure. Hover a value for the split and bits/voxel.",
            "Restore this configuration on screen or copy the JSON results path.",
        };
        tableHeadersWithTooltips(kCompareHeaders);

        for (std::size_t idx = 0; idx < result.rows.size(); ++idx) {
            const ViewMeasurement& row = result.rows[idx];
            ImGui::PushID(utf8(row.file).c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(tracerLabel(row.tracer));

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(encodingSkips(row.encoding) ? "on" : "off");

            ImGui::TableNextColumn();
            rightAligned(row.megaRaysPerSecond > 0.0 ? std::format("{:.0f}", row.megaRaysPerSecond) : "-",
                         row.megaRaysPerSecond <= 0.0);

            ImGui::TableNextColumn();
            if (row.settled)
                rightAligned(std::format("{:.3f}", row.medianMs));
            else {
                rightAlignedColored(std::format("{:.3f} !", row.medianMs), kProblemColor);
                wrappedTooltip("Warm-up ended before GPU clock and frame times settled. Re-run for a cleaner number.",
                               "Unsettled timing");
            }

            ImGui::TableNextColumn();
            if (idx == 0 || first.medianMs <= 0.0 || row.medianMs <= 0.0) {
                rightAligned("1.00x", true);
            } else {
                const double ratio = row.medianMs / first.medianMs;
                const auto [dTxt, dCol] = deltaText(first.medianMs, row.medianMs, true);
                const std::string s = ratio < 1.0 ? std::format("{:.2f}x ({})", 1.0 / ratio, dTxt)
                                                  : std::format("{:.2f}x ({})", ratio, dTxt);
                rightAlignedColored(s, dCol);
            }

            ImGui::TableNextColumn();
            rightAligned(std::format("{:.1f}%", row.spreadPercent), row.spreadPercent <= 3.0);

            ImGui::TableNextColumn();
            rightAligned(row.hitRatePercent > 0.0 && row.primitiveTestsPerHit > 0.0
                             ? std::format("{:.2f}", row.primitiveTestsPerHit)
                             : "-",
                         row.hitRatePercent <= 0.0 || row.primitiveTestsPerHit <= 0.0);

            // Never fall back to cellsPerRay under the Cells/hit header: show '-' if unavailable.
            ImGui::TableNextColumn();
            const bool hasCellsPerHit = row.hitRatePercent > 0.0 && row.cellsPerHit > 0.0;
            rightAligned(hasCellsPerHit ? std::format("{:.2f}", row.cellsPerHit) : "-", !hasCellsPerHit);

            ImGui::TableNextColumn();
            if (row.warpUseCells)
                rightAligned(std::format("{:.0f}%", 100.0 * *row.warpUseCells));
            else
                rightAligned("-", true);

            ImGui::TableNextColumn();
            const std::uint64_t totalMem = row.sceneBytes + row.structureBytes;
            rightAligned(formatBytes(totalMem));
            std::string memoryText = std::format("Scene buffers: {}\nSearch structure: {}", formatBytes(row.sceneBytes),
                                                 formatBytes(row.structureBytes));
            if (row.voxelCount > 0)
                memoryText += std::format("\nBits/voxel: scene {:.2f}, structure {:.2f}, total {:.2f}",
                                          core::bitsPerVoxel(row.sceneBytes, row.voxelCount),
                                          core::bitsPerVoxel(row.structureBytes, row.voxelCount),
                                          core::bitsPerVoxel(totalMem, row.voxelCount));
            wrappedTooltip(memoryText.c_str(), "GPU memory");

            ImGui::TableNextColumn();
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
}

void ControlPanel::drawCliPopup()
{
    ImGui::SetNextWindowSizeConstraints({ImGui::GetFontSize() * 34.0f, 0.0f}, {ImGui::GetFontSize() * 52.0f, 400.0f});
    if (!ImGui::BeginPopup("##cli popup"))
        return;
    if (ImGui::Button("Copy screenshot command")) {
        copyCommand(CommandForm::Screenshot);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy benchmark command")) {
        copyCommand(CommandForm::Benchmark);
        ImGui::CloseCurrentPopup();
    }
    helpMarker("Screenshot: writes this exact frame to frame.png pixel for pixel.\nBenchmark: measures this scene "
               "with the thesis protocol (orbit at a camera preset, else fixed view at this camera).");
    if (facts_.command) {
        const WindowState state = windowState();
        for (const auto& [name, form] :
             {std::pair{"Screenshot", CommandForm::Screenshot}, std::pair{"Benchmark", CommandForm::Benchmark}}) {
            ImGui::SeparatorText(name);
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 48.0f);
            ImGui::TextDisabled("%s", facts_.command(state, form).c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndPopup();
}

} // namespace thesis::app
