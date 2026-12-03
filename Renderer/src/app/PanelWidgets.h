#pragma once

// Side: View

#include "Letterbox.h"

#include "thesis/resolve/ShadingParams.h"
#include "thesis/resolve/ViewLegend.h"

#include <imgui.h>

#include <cstdint>
#include <span>
#include <string>

namespace thesis::app {

// One view of the image: its key, its name in the panel, and what its colours mean.
struct ViewInfo {
    resolve::ShadingMode mode;
    ImGuiKey key;
    const char* keyName;
    const char* name;
    const char* legend;
};

// The views of the hit (1 to 5) and of the work of each ray (6 to 0, -, =), in panel order.
[[nodiscard]] std::span<const ViewInfo> imageViews();
[[nodiscard]] std::span<const ViewInfo> workViews();
[[nodiscard]] const ViewInfo* findView(resolve::ShadingMode mode);

// The text colour of a problem the user must act on.
inline constexpr ImVec4 kProblemColor{1.0f, 0.45f, 0.35f, 1.0f};
// The text colour of the one thing to look at: the hit, a positive step of the ray walk.
inline constexpr ImVec4 kHighlightColor{0.95f, 0.78f, 0.32f, 1.0f};

// "12.3 MiB" or "4.5 KiB".
[[nodiscard]] std::string formatBytes(std::uint64_t bytes);
// Every digit, in groups of three: "1,234,567".
[[nodiscard]] std::string groupedDigits(std::uint64_t count);
// Text at the right side of the current table cell, for numbers that line up.
void rightAligned(const std::string& text, bool disabled = false);
// Text that breaks at the right side of the window; `disabled`: in the muted colour.
void wrapped(const std::string& text, bool disabled = false);
// A muted "(?)" on the same line that shows `text` when the mouse is over it.
void helpMarker(const char* text);
// A wrapped tooltip on the previous item. Optional `title` sits above in accent text; optional
// `footer` sits below in muted text.
void wrappedTooltip(const char* text, const char* title = nullptr, const char* footer = nullptr);
// Same as wrappedTooltip(), but also shows when the previous item is disabled.
void wrappedTooltipWhenDisabled(const char* text, const char* title = nullptr, const char* footer = nullptr);
// Draws the header row of the current table, attaching a wrapped tooltip to each column whose
// entry in `tooltips` is non-null and non-empty.
void tableHeadersWithTooltips(std::span<const char* const> tooltips);
// A collapsing section header in grey: the accent colour stays for what is selected.
bool sectionHeader(const char* title, bool openByDefault = true);
// A label in a fixed-width column, so the controls after it line up: "Bit layout   (o) inline ( ) split".
void rowLabel(const char* label);

// The legend of a view (resolve::legendFor), with the same layout as below a --screenshot image.
// Drawn into `draw` from `origin` (top left) in a column of `width`; returns the height it used.
// When the mouse is over the colour strip of a bar (and not over a window), a tooltip shows the
// value there.
float drawLegend(ImDrawList* draw, ImVec2 origin, float width, const resolve::ViewLegend& legend);
// The height drawLegend() would use.
[[nodiscard]] float legendHeight(const resolve::ViewLegend& legend, float width);

// Where the frame is in the window: pixel (x, y) of the frame covers the window points from
// (left + x * scale, top + y * scale), in ImGui coordinates. `area` is the image area of the
// window in ImGui coordinates; the frame is letterboxed in it as the presenter does.
struct FrameInWindow {
    float left = 0.0f;
    float top = 0.0f;
    float scale = 0.0f; // window points for each pixel of the frame

    FrameInWindow(std::uint32_t width, std::uint32_t height, ImVec2 areaMin, ImVec2 areaMax);
    // The image area has no size (the first frame, before the dock layout exists, or an area
    // squeezed to nothing): no window point lies on the frame, and scale is 0.
    [[nodiscard]] bool empty() const { return scale <= 0.0f; }
};

// The image area in window pixels (framebuffer), as the presenter needs it.
[[nodiscard]] PixelRect framebufferRect(ImVec2 areaMin, ImVec2 areaMax);

} // namespace thesis::app
