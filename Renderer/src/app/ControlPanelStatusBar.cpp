// The status bar: one line under everything with every setting of the frame on screen.

#include "ControlPanel.h"

#include "PanelWidgets.h"
#include "PathText.h"

#include "thesis/core/Statistics.h"
#include "thesis/shared/RayOrder.h"

#include <imgui.h>

#include <chrono>
#include <format>

namespace thesis::app {
namespace {

std::string cameraName(const std::optional<std::array<float, 3>>& preset)
{
    if (!preset)
        return "free";
    for (const CameraPreset& known : kCameraPresets) {
        if (known.camera == *preset)
            return known.name;
    }
    return std::format("{} {} x{}", (*preset)[0], (*preset)[1], (*preset)[2]);
}

} // namespace

void ControlPanel::drawStatusBar()
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float height = ImGui::GetFrameHeight();
    ImGui::SetNextWindowPos({viewport->WorkPos.x, viewport->WorkPos.y + viewport->WorkSize.y - height});
    ImGui::SetNextWindowSize({viewport->WorkSize.x, height});
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ImGui::GetFontSize() * 0.5f, 2.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##status", nullptr, flags)) {
        const std::filesystem::path& model = facts_.models.at(facts_.model);
        std::string text = model.empty() ? std::string("box field") : utf8(model.filename());
        if (!facts_.encodings.empty()) {
            text += "   " + facts_.encodingChoices.describe(facts_.encoding) +
                    std::format("   Brick {}   Leaf {}", facts_.brickSize,
                                facts_.leafSize == 0 ? std::string("whole brick") : std::to_string(facts_.leafSize));
        }
        text += std::format("   Rays {} {}x{}   Camera {}   {}",
                            facts_.rayOrder == THESIS_RAY_ORDER_TILES ? "tiles" : "rows", facts_.width, facts_.height,
                            bookmark_ ? *bookmark_ : cameraName(cameraPreset_),
                            tracerLabel(facts_.tracers.at(activeTracer_).name));
        if (const std::optional<std::size_t> right = splitTracer())
            text += std::format(" | B {}", tracerLabel(facts_.tracers.at(*right).name));
        text += std::format("   {}{}", resolve::kShadingModeNames.at(static_cast<std::size_t>(shading_.mode)),
                            resolve::showsCount(shading_.mode) && shading().warpSize > 0 ? ", warp maximum" : "");
        text += std::format("   Trace {:.3f} ms", traceMs_.value);
        // A counting frame runs the diagnosis shader: its time is no throughput (README, measuring rules).
        if (lastFrameCounted_)
            text += " (counting)";
        else if (traceMs_.value > 0.0)
            text += std::format(" · {:.0f} Mrays/s", core::megaRaysPerSecond(facts_.rayCount, traceMs_.value));
        text += vsyncWaits_ ? "   vsync" : "   no vsync";
        const bool noticeShown =
            !notice_.empty() && std::chrono::steady_clock::now() - noticeTime_ < std::chrono::seconds(4);
        if (!loading_.empty()) {
            ImGui::TextColored(kHighlightColor, "%s ...", loading_.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%s", text.c_str());
        } else if (noticeShown) {
            ImGui::TextColored(kHighlightColor, "%s", notice_.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%s", text.c_str());
        } else {
            ImGui::TextUnformatted(text.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

} // namespace thesis::app
