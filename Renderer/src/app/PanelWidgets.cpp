#include "PanelWidgets.h"

#include "thesis/resolve/LegendPainter.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace thesis::app {
namespace {

using resolve::ShadingMode;

constexpr ViewInfo kImageViews[] = {
    {ShadingMode::Shaded, ImGuiKey_1, "1", "Shaded",
     "Light on each voxel's compressed 16-bit octahedral normal (2 B/voxel). Compare with key 5 to see the discrete "
     "voxel cubes."},
    {ShadingMode::Distance, ImGuiKey_2, "2", "Distance",
     "Distance t from the camera to the hit. Near is white, far is black."},
    {ShadingMode::PrimitiveId, ImGuiKey_3, "3", "Primitive id",
     "One colour per primitive. For a voxel model: one colour per brick (or per leaf box with leaves), showing the "
     "granularity of the primitives."},
    {ShadingMode::Normal, ImGuiKey_4, "4", "Stored normal",
     "Decoded 16-bit octahedral normal mapped to RGB (x red, y green, z blue)."},
    {ShadingMode::Faces, ImGuiKey_5, "5", "Voxel faces",
     "Light on the flat geometric cube face (+-X, +-Y, +-Z) of the hit voxel. Zoom in to see the individual 1x1x1 "
     "voxel cubes."},
};

constexpr ViewInfo kWorkViews[] = {
    {ShadingMode::WorkCells, ImGuiKey_6, "6", "Cells visited",
     "2D columns stepped through inside bricks during traversal. Brightest at silhouettes and grazing angles where "
     "rays skim across many columns."},
    {ShadingMode::WorkPrimitives, ImGuiKey_7, "7", "Primitives tested",
     "Primitive boxes (bricks, or leaf boxes with leaves) handed by the outer search structure to the brick test. "
     "Bright where rays cross many box boundaries or graze empty box corners."},
    {ShadingMode::WorkRuns, ImGuiKey_8, "8", "Runs tested",
     "16-bit RLE spans (contiguous vertical voxel streaks: start + length) tested in columns with 2+ voxels (both "
     "1-run and multi-run pointer cells). Always 0 on single-voxel cells and in encodings without runs."},
    {ShadingMode::WorkHitCell, ImGuiKey_9, "9", "Cell kind at the hit",
     "Column type that produced the hit (Reichl et al. 2012, Fig. 7). Green = single voxel (height cell, no "
     "indirection); Blue = 2+ voxels in 1 RLE run; Red = 2+ separate runs. Legend on the image names the colours."},
    {ShadingMode::WorkStructure, ImGuiKey_0, "0", "Search structure steps",
     "Cells or nodes of the tracer's own search structure read by the ray. Unavailable when the GPU hides internal "
     "traversal steps."},
    {ShadingMode::WorkMipmap, ImGuiKey_Minus, "-", "Mipmap cells read",
     "16-bit [min, max] height pyramid cells read inside bricks. Always 0 when empty-space skipping is off."},
    {ShadingMode::WorkSkipLevel, ImGuiKey_Equal, "=", "Largest mipmap square skipped",
     "Largest 2^L x 2^L square of columns skipped in one jump because the ray passed above or below its [min, max] "
     "height range. Legend on the image names the colours."},
    {ShadingMode::WorkCycles, ImGuiKey_C, "C", "GPU clock cycles",
     "SM cycle count from ray start to warp completion: a fast ray waits for the slowest ray in its warp, so this "
     "reflects true warp cost. Counting shader only - for visual diagnosis, never a thesis timing. Unavailable on RT "
     "pipelines because rays can repack onto another SM mid-trace."},
};

static_assert(std::size(kImageViews) + std::size(kWorkViews) == resolve::kShadingModeNames.size());

ImU32 imguiColor(resolve::DisplayColor color)
{
    return ImGui::ColorConvertFloat4ToU32({color.r, color.g, color.b, 1.0f});
}

} // namespace

std::span<const ViewInfo> imageViews()
{
    return kImageViews;
}

std::span<const ViewInfo> workViews()
{
    return kWorkViews;
}

const ViewInfo* findView(ShadingMode mode)
{
    for (const std::span<const ViewInfo> views : {imageViews(), workViews()}) {
        for (const ViewInfo& view : views) {
            if (view.mode == mode) {
                return &view;
            }
        }
    }
    return nullptr;
}

std::string formatBytes(std::uint64_t bytes)
{
    char buffer[32];
    if (bytes >= (1ull << 20)) {
        std::snprintf(buffer, sizeof(buffer), "%.1f MiB", static_cast<double>(bytes) / (1 << 20));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%.1f KiB", static_cast<double>(bytes) / (1 << 10));
    }
    return buffer;
}

std::string groupedDigits(std::uint64_t count)
{
    std::string digits = std::to_string(count);
    for (std::ptrdiff_t at = static_cast<std::ptrdiff_t>(digits.size()) - 3; at > 0; at -= 3)
        digits.insert(static_cast<std::size_t>(at), ",");
    return digits;
}

void rightAligned(const std::string& text, bool disabled)
{
    const float width = ImGui::CalcTextSize(text.c_str()).x;
    const float room = ImGui::GetContentRegionAvail().x;
    if (room > width)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - width);
    if (disabled)
        ImGui::TextDisabled("%s", text.c_str());
    else
        ImGui::TextUnformatted(text.c_str());
}

void wrapped(const std::string& text, bool disabled)
{
    ImGui::PushTextWrapPos(0.0f);
    if (disabled) {
        ImGui::TextDisabled("%s", text.c_str());
    } else {
        ImGui::TextUnformatted(text.c_str());
    }
    ImGui::PopTextWrapPos();
}

namespace {

constexpr float kTooltipWrapEm = 32.0f;
constexpr ImVec4 kTooltipTitleColor{0.76f, 0.87f, 0.98f, 1.0f};

void drawTooltipContent(const char* text, const char* title, const char* footer)
{
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * kTooltipWrapEm);
    if (title != nullptr && title[0] != '\0')
        ImGui::TextColored(kTooltipTitleColor, "%s", title);
    if (text != nullptr && text[0] != '\0')
        ImGui::TextUnformatted(text);
    if (footer != nullptr && footer[0] != '\0') {
        if ((title != nullptr && title[0] != '\0') || (text != nullptr && text[0] != '\0'))
            ImGui::Spacing();
        ImGui::TextDisabled("%s", footer);
    }
    ImGui::PopTextWrapPos();
}

} // namespace

void helpMarker(const char* text)
{
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    wrappedTooltip(text);
}

void wrappedTooltip(const char* text, const char* title, const char* footer)
{
    if (ImGui::BeginItemTooltip()) {
        drawTooltipContent(text, title, footer);
        ImGui::EndTooltip();
    }
}

void wrappedTooltipWhenDisabled(const char* text, const char* title, const char* footer)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        drawTooltipContent(text, title, footer);
        ImGui::EndTooltip();
    }
}

void tableHeadersWithTooltips(std::span<const char* const> tooltips)
{
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    const int columns = ImGui::TableGetColumnCount();
    for (int col = 0; col < columns; ++col) {
        ImGui::TableSetColumnIndex(col);
        const char* name = ImGui::TableGetColumnName(col);
        ImGui::TableHeader(name);
        const auto index = static_cast<std::size_t>(col);
        if (index < tooltips.size() && tooltips[index] != nullptr && tooltips[index][0] != '\0')
            wrappedTooltip(tooltips[index], name);
    }
}

bool sectionHeader(const char* title, bool openByDefault)
{
    ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgActive));
    const bool open = ImGui::CollapsingHeader(title, openByDefault ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    ImGui::PopStyleColor(3);
    return open;
}

void rowLabel(const char* label)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ImGui::GetFontSize() * 6.5f);
}

namespace {

// Paints a legend into an ImGui draw list; resolve::paintLegend() gives the layout, the same as in
// screenshots. Without a draw list it only measures.
class DrawListPainter final : public resolve::ILegendPainter {
public:
    explicit DrawListPainter(ImDrawList* draw) : draw_(draw) {}

    [[nodiscard]] float fontSize() const override { return ImGui::GetFontSize(); }
    [[nodiscard]] float textWidth(const std::string& text) const override
    {
        return ImGui::CalcTextSize(text.c_str()).x;
    }
    void fillVertical(float x0, float y0, float x1, float y1, resolve::DisplayColor top,
                      resolve::DisplayColor bottom) override
    {
        if (draw_) {
            const ImU32 t = imguiColor(top), b = imguiColor(bottom);
            draw_->AddRectFilledMultiColor({x0, y0}, {x1, y1}, t, t, b, b);
        }
    }
    void fillHorizontal(float x0, float y0, float x1, float y1, resolve::DisplayColor left,
                        resolve::DisplayColor right) override
    {
        if (draw_) {
            const ImU32 l = imguiColor(left), r = imguiColor(right);
            draw_->AddRectFilledMultiColor({x0, y0}, {x1, y1}, l, r, r, l);
        }
    }
    void outline(float x0, float y0, float x1, float y1, resolve::DisplayColor color) override
    {
        if (draw_) {
            draw_->AddRect({x0 - 0.5f, y0 - 0.5f}, {x1 + 0.5f, y1 + 0.5f}, imguiColor(color));
        }
    }
    void text(float x, float y, const std::string& text, resolve::DisplayColor color) override
    {
        if (draw_) {
            draw_->AddText({x, y}, imguiColor(color), text.c_str());
        }
    }

private:
    ImDrawList* draw_;
};

} // namespace

float legendHeight(const resolve::ViewLegend& legend, float width)
{
    const DrawListPainter metrics(nullptr);
    return resolve::legendHeight(metrics, legend, width);
}

float drawLegend(ImDrawList* draw, ImVec2 origin, float width, const resolve::ViewLegend& legend)
{
    DrawListPainter painter(draw);
    const resolve::LegendLayout layout = resolve::paintLegend(painter, legend, origin.x, origin.y, width);

    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    if (layout.hasRamp && !io.WantCaptureMouse && mouse.y >= layout.rampTop && mouse.y <= layout.rampBottom &&
        mouse.x >= layout.rampLeft && mouse.x <= layout.rampRight) {
        const float t = (mouse.x - layout.rampLeft) / (layout.rampRight - layout.rampLeft);
        ImGui::SetTooltip("%s", legend.bar->valueAt(t).c_str());
    }
    return layout.height;
}

PixelRect framebufferRect(ImVec2 areaMin, ImVec2 areaMax)
{
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    return {static_cast<std::int32_t>(std::lround(areaMin.x * scale.x)),
            static_cast<std::int32_t>(std::lround(areaMin.y * scale.y)),
            static_cast<std::int32_t>(std::lround(areaMax.x * scale.x)),
            static_cast<std::int32_t>(std::lround(areaMax.y * scale.y))};
}

FrameInWindow::FrameInWindow(std::uint32_t width, std::uint32_t height, ImVec2 areaMin, ImVec2 areaMax)
{
    const ImVec2 framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
    if (width == 0 || height == 0 || framebufferScale.x <= 0.0f || framebufferScale.y <= 0.0f)
        return; // empty()
    const PixelRect box = letterbox(width, height, framebufferRect(areaMin, areaMax));
    left = static_cast<float>(box.x0) / framebufferScale.x;
    top = static_cast<float>(box.y0) / framebufferScale.y;
    scale = static_cast<float>(box.width()) / framebufferScale.x / static_cast<float>(width);
}

} // namespace thesis::app
