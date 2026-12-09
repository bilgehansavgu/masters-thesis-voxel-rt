// The Settings window: every setting of the frame, in the order a ray meets them.

#include "ControlPanel.h"

#include "FileDialog.h"
#include "PanelWidgets.h"
#include "PathText.h"
#include "ShellFiles.h"

#include "thesis/mesh/TriangleMesh.h"
#include "thesis/shared/RayOrder.h"

#include <glm/geometric.hpp>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <system_error>

namespace thesis::app {
namespace {

using resolve::ShadingMode;

std::string modelName(const std::filesystem::path& model)
{
    return model.empty() ? std::string("box field") : utf8(model.filename());
}

const char* rayOrderName(std::uint32_t order)
{
    return order == THESIS_RAY_ORDER_TILES ? "tiles 8x4" : "rows";
}

// The resolutions "Import mesh" offers in its list: multiples of every brick size.
constexpr std::array<std::uint32_t, 7> kImportResolutions{128, 256, 512, 1024, 2048, 4096, 8192};
// A typed resolution: a multiple of the largest brick size, so every brick size divides the grid.
constexpr std::uint32_t kResolutionStep = 32;
constexpr std::uint32_t kMaxResolution = 16384;

// The path typed or pasted into a text field. Surrounding spaces and quotes go: Windows
// "Copy as path" puts the path in quotes.
std::filesystem::path pathFromField(std::string_view text)
{
    const auto isTrimmed = [](char c) { return c == ' ' || c == '\t' || c == '"' || c == '\''; };
    while (!text.empty() && isTrimmed(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && isTrimmed(text.back()))
        text.remove_suffix(1);
    return pathFromUtf8(text);
}

// The kinds of file the dialogs offer.
std::vector<FileFilter> meshFilters()
{
    FileFilter filter{"Mesh files", {}};
    for (const std::string& extension : mesh::meshFileExtensions())
        filter.extensions.push_back(extension.substr(1));
    return {filter};
}

const std::vector<FileFilter> kVoxelFilters{{"Voxel files", {"voxels"}}};

// A number of voxels or bricks for people: 56.7 M, 93,970.
std::string formatCount(std::uint64_t count)
{
    if (count >= 10'000'000)
        return std::format("{:.1f} M", static_cast<double>(count) / 1e6);
    return groupedDigits(count);
}

// Runs the file dialog; a dialog that cannot open shows as a problem.
std::optional<std::filesystem::path> pickWithDialog(const std::vector<FileFilter>& filters,
                                                    const std::filesystem::path& start, std::string& problem)
{
    try {
        return pickFile(filters, start);
    } catch (const std::exception& error) {
        problem = error.what();
        return std::nullopt;
    }
}

// A section of the settings: a header that stays open unless the user closes it.
bool section(const char* title)
{
    ImGui::Spacing();
    return sectionHeader(title);
}

} // namespace

void ControlPanel::drawSettings()
{
    if (!problem_.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kProblemColor, "%s", problem_.c_str());
        ImGui::PopTextWrapPos();
    }
    drawSceneSettings();
    drawEncodingSettings();
    drawRaySettings();
    drawSearchSettings();
    drawOutputSettings();
    drawKeys();
}

void ControlPanel::drawSceneSettings()
{
    if (!section("Scene"))
        return;
    const bool locked = measuring() || !loading_.empty();
    const ImGuiStyle& style = ImGui::GetStyle();
    rowLabel("Model");
    const float openWidth = ImGui::CalcTextSize("Open...").x + 2.0f * style.FramePadding.x;
    ImGui::SetNextItemWidth(-(openWidth + style.ItemSpacing.x));
    if (ImGui::BeginCombo("##model", modelName(facts_.models.at(wantedModel_)).c_str())) {
        for (std::size_t i = 0; i < facts_.models.size(); ++i) {
            // "##model<i>": two files of one name from different folders stay two items for ImGui.
            const std::string label = modelName(facts_.models[i]) + "##model" + std::to_string(i);
            if (ImGui::Selectable(label.c_str(), i == wantedModel_) && !locked)
                selectModel(i);
            if (!facts_.models[i].empty()) {
                ImGui::SetItemTooltip("%s\nRight click: show in Explorer, remove", utf8(facts_.models[i]).c_str());
                drawModelMenu(facts_.models[i], true, locked);
            }
        }
        // Files opened in earlier runs that are not in the list: opening one adds it.
        std::vector<std::filesystem::path> recent;
        for (const std::filesystem::path& file : recent_.list("models")) {
            const bool listed = std::any_of(facts_.models.begin(), facts_.models.end(), [&](const auto& model) {
                std::error_code error;
                return !model.empty() && std::filesystem::equivalent(model, file, error);
            });
            if (!listed)
                recent.push_back(file);
        }
        if (!recent.empty()) {
            ImGui::SeparatorText("Recent");
            for (std::size_t i = 0; i < recent.size(); ++i) {
                if (ImGui::Selectable(std::format("{}##recent{}", utf8(recent[i].filename()), i).c_str()) && !locked)
                    requestOpen(recent[i]);
                ImGui::SetItemTooltip("%s\nRight click: show in Explorer, remove", utf8(recent[i]).c_str());
                drawModelMenu(recent[i], false, locked);
            }
        }
        ImGui::EndCombo();
    }
    drawRecycleConfirm();
    ImGui::SameLine();
    ImGui::BeginDisabled(locked);
    if (ImGui::Button("Open...")) {
        if (auto file = pickWithDialog(kVoxelFilters, facts_.importDirectory, problem_))
            requestOpen(*file);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Opens a voxel file (.voxels) from any folder. It joins the model list.");
    drawModelFacts();
    drawLoadingProgress();
    drawImportMesh();
}

void ControlPanel::drawModelMenu(const std::filesystem::path& file, bool listed, bool locked)
{
    if (!ImGui::BeginPopupContextItem())
        return;
    if (ImGui::MenuItem("Show in Explorer")) {
        try {
            revealFile(file);
        } catch (const std::exception& error) {
            problem_ = error.what();
        }
    }
    // The model on screen (or on its way) stays: the window always shows a model of the list.
    const bool inUse = file == facts_.models.at(facts_.model) || file == facts_.models.at(wantedModel_);
    if (!listed) {
        // A recent file is not loaded: it only leaves the list of recent files.
        if (ImGui::MenuItem("Remove from recent")) {
            try {
                recent_.remove(file);
            } catch (const std::exception& error) {
                problem_ = error.what();
            }
        }
        ImGui::EndPopup();
        return;
    }
    if (ImGui::MenuItem("Remove from list", nullptr, false, !inUse && !locked))
        requestModelListChange({ModelListRequest::Action::Remove, file});
    std::error_code error;
    const bool inModelFolder = std::filesystem::equivalent(file.parent_path(), facts_.importDirectory, error);
    ImGui::SetItemTooltip(inModelFolder ? "The file stays. It is in the model folder, so it is back at the next start."
                                        : "The file stays where it is.");
    if (ImGui::MenuItem("Move to Recycle Bin...", nullptr, false, !inUse && !locked)) {
        recycleCandidate_ = file;
        openRecycleConfirm_ = true;
    }
    if (inUse)
        ImGui::TextDisabled("The model on screen stays in the list.");
    ImGui::EndPopup();
}

void ControlPanel::drawRecycleConfirm()
{
    constexpr const char* kTitle = "Move to Recycle Bin?";
    if (std::exchange(openRecycleConfirm_, false))
        ImGui::OpenPopup(kTitle);
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    const std::filesystem::path file = recycleCandidate_.value_or(std::filesystem::path{});
    std::error_code error;
    const std::uintmax_t bytes = std::filesystem::file_size(file, error);
    ImGui::TextUnformatted(utf8(file.filename()).c_str());
    ImGui::TextDisabled("%s, in %s", error ? "size unknown" : formatBytes(bytes).c_str(),
                        utf8(file.parent_path()).c_str());
    ImGui::TextUnformatted("It leaves the model list. You can restore it from the Recycle Bin.");
    ImGui::Spacing();
    if (ImGui::Button("Move to Recycle Bin")) {
        requestModelListChange({ModelListRequest::Action::Recycle, file});
        recycleCandidate_.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        recycleCandidate_.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void ControlPanel::drawModelFacts()
{
    wrapped(facts_.sceneDetails, true);
    if (facts_.voxelCount == 0) {
        ImGui::TextDisabled("%u boxes", facts_.primitiveCount);
        return;
    }
    const double brickVoxels = std::pow(static_cast<double>(facts_.brickSize), 3.0);
    const double filled =
        static_cast<double>(facts_.voxelCount) / (static_cast<double>(facts_.brickCount) * brickVoxels);
    std::string counts = std::format("{} voxels in {} bricks, {:.1f}% filled", formatCount(facts_.voxelCount),
                                     formatCount(facts_.brickCount), 100.0 * filled);
    if (facts_.leafSize != 0)
        counts += std::format(", {} leaves", formatCount(facts_.primitiveCount));
    wrapped(counts, true);
    helpMarker(std::format("Filled: the voxels divided by the voxels of all bricks ({} bricks x {}^3). The rest of "
                           "each brick is empty space that the brick test steps through.{}",
                           facts_.brickCount, facts_.brickSize,
                           facts_.leafSize != 0 ? std::format("\nLeaves: non-empty {0}^3 cubes of the bricks, one "
                                                              "primitive (box) each.",
                                                              facts_.leafSize)
                                                : std::string())
                   .c_str());
    const std::optional<voxel::VoxelFileSummary>& summary =
        facts_.model < facts_.modelSummaries.size() ? facts_.modelSummaries[facts_.model] : std::nullopt;
    if (summary) {
        ImGui::TextDisabled("file %s, read in %.0f ms", formatBytes(summary->fileBytes).c_str(),
                            facts_.loadMilliseconds);
        ImGui::SetItemTooltip("%s", utf8(facts_.models.at(facts_.model)).c_str());
    }
}

void ControlPanel::drawLoadingProgress()
{
    if (loading_.empty())
        return;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float cancelWidth = loadingProgress_.cancellable
                                  ? ImGui::CalcTextSize("Cancel").x + 2.0f * style.FramePadding.x + style.ItemSpacing.x
                                  : 0.0f;
    // No share known: a moving bar (a negative fraction in ImGui).
    const float fraction = loadingProgress_.done ? *loadingProgress_.done : -static_cast<float>(ImGui::GetTime());
    const std::string label = loadingProgress_.done ? std::format("{:.0f}%", 100.0f * *loadingProgress_.done) : "";
    ImGui::ProgressBar(fraction, ImVec2(-cancelWidth, 0.0f), label.empty() ? nullptr : label.c_str());
    ImGui::SetItemTooltip("%s", loading_.c_str());
    if (loadingProgress_.cancellable) {
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            cancelRequest_ = true;
        ImGui::SetItemTooltip("Stops the import. No voxel file is written.");
    }
}

void ControlPanel::drawImportMesh()
{
    if (!ImGui::TreeNodeEx("Import mesh", ImGuiTreeNodeFlags_SpanAvailWidth))
        return;
    const bool locked = measuring() || !loading_.empty();
    const ImGuiStyle& style = ImGui::GetStyle();
    const auto setPath = [this](const std::filesystem::path& path) {
        const std::string text = utf8(path);
        if (text.size() >= importPath_.size()) {
            problem_ = "The path is too long for the field: " + text;
            return;
        }
        std::copy(text.begin(), text.end(), importPath_.begin());
        importPath_[text.size()] = '\0';
    };

    // The path field, a list of recent meshes and the file dialog, on one line.
    rowLabel("Mesh file");
    const float browseWidth = ImGui::CalcTextSize("Browse...").x + 2.0f * style.FramePadding.x;
    ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + browseWidth + style.ItemSpacing.x));
    ImGui::InputTextWithHint("##import path", ".ply, .obj, .gltf or .glb", importPath_.data(), importPath_.size());
    ImGui::SameLine(0.0f, 0.0f);
    const std::vector<std::filesystem::path> recentMeshes = recent_.list("meshes");
    ImGui::BeginDisabled(recentMeshes.empty());
    if (ImGui::BeginCombo("##recent meshes", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
        for (std::size_t i = 0; i < recentMeshes.size(); ++i) {
            if (ImGui::Selectable(std::format("{}##mesh{}", utf8(recentMeshes[i].filename()), i).c_str()))
                setPath(recentMeshes[i]);
            ImGui::SetItemTooltip("%s", utf8(recentMeshes[i]).c_str());
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Recent mesh files");
    ImGui::SameLine();
    const std::filesystem::path mesh = pathFromField(importPath_.data());
    ImGui::BeginDisabled(locked);
    if (ImGui::Button("Browse...")) {
        // Start where the mesh of the field or the last mesh is.
        std::filesystem::path start = mesh.parent_path();
        if (start.empty() && !recentMeshes.empty())
            start = recentMeshes.front().parent_path();
        if (auto file = pickWithDialog(meshFilters(), start, problem_))
            setPath(*file);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Picks a mesh file: PLY, OBJ, glTF (.gltf, .glb).");

    drawImportResolution();
    voxel::VoxelizeOptions& voxelize = importChoice_.voxelize;

    rowLabel("Up axis");
    for (const voxel::UpAxis axis : {voxel::UpAxis::Y, voxel::UpAxis::Z}) {
        if (axis != voxel::UpAxis::Y)
            ImGui::SameLine();
        const std::string label = std::format("+{}##import up", voxel::upAxisName(axis));
        if (ImGui::RadioButton(label.c_str(), importChoice_.upAxis == axis))
            importChoice_.upAxis = axis;
        wrappedTooltip(axis == voxel::UpAxis::Y
                           ? "Standard +Y-up orientation used by the renderer. Imports the mesh with no rotation."
                           : "Z-up orientation common in 3D scans (e.g. Lucy) and CAD files. Rotates the mesh a "
                             "quarter turn around X into the renderer's +Y-up space.",
                       axis == voxel::UpAxis::Y ? "Up axis: +y" : "Up axis: +z");
    }
    helpMarker("The axis of the mesh that points up. The renderer uses +y. Scans such as Lucy use +z: they are "
               "turned a quarter turn around x.");

    rowLabel("Rule");
    for (const voxel::VoxelizationRule rule :
         {voxel::VoxelizationRule::Sampled, voxel::VoxelizationRule::Conservative}) {
        if (rule != voxel::VoxelizationRule::Sampled)
            ImGui::SameLine();
        const std::string label = std::format("{}##import rule", voxel::ruleName(rule));
        if (ImGui::RadioButton(label.c_str(), voxelize.rule == rule))
            voxelize.rule = rule;
        wrappedTooltip(
            rule == voxel::VoxelizationRule::Sampled
                ? "Reichl et al. 2012 surface voxelization: casts rays through the centre of every grid column along "
                  "X, Y, and Z and fills voxels crossed by triangles. Produces a thin, watertight shell with fewer "
                  "voxels and more single-voxel columns."
                : "Fills every voxel whose cube touches any triangle. Produces a thicker shell with more voxels and "
                  "more multi-voxel columns, increasing VRAM footprint and RLE runs.",
            rule == voxel::VoxelizationRule::Sampled ? "Voxelization rule: sampled"
                                                     : "Voxelization rule: conservative");
    }
    helpMarker("sampled: Reichl et al. 2012. A line through the centre of every grid column, along each axis; a voxel "
               "is filled where a line crosses a triangle. Thin, and no ray passes through the surface.\n"
               "conservative: every voxel that a triangle touches is filled. Thicker.");

    // The file the import would read and the voxel file it would write.
    std::error_code error;
    const char* issue = nullptr;
    if (voxelize.resolution % kResolutionStep != 0)
        issue = "Resolution: not a multiple of 32";
    else if (!mesh.empty() && !std::filesystem::is_regular_file(mesh, error))
        issue = "No such file";
    else if (!mesh.empty() && !mesh::isMeshFile(mesh))
        issue = "Not a mesh file (.ply, .obj, .gltf, .glb)";
    if (!mesh.empty() && issue == nullptr)
        drawImportEstimate(mesh);
    ImGui::BeginDisabled(locked || mesh.empty() || issue != nullptr);
    if (ImGui::Button("Import")) {
        importChoice_.mesh = mesh;
        requestImport(importChoice_);
    }
    ImGui::EndDisabled();
    wrappedTooltipWhenDisabled("Voxelizes the mesh on a worker thread, writes the voxel file to the model folder and "
                               "opens it. Cancel stops it. Same as: thesis_model voxelize.");
    if (issue) {
        ImGui::SameLine();
        ImGui::TextColored(kProblemColor, "%s", issue);
    } else if (!mesh.empty()) {
        voxel::MeshImportOptions options{importChoice_.voxelize, importChoice_.upAxis, {}, facts_.importDirectory};
        const std::filesystem::path target = voxel::importTarget(mesh, options);
        ImGui::SameLine();
        ImGui::TextDisabled("to %s", utf8(target.filename()).c_str());
        if (std::filesystem::exists(target, error)) {
            ImGui::SameLine();
            ImGui::TextColored(kHighlightColor, "(replaces)");
            ImGui::SetItemTooltip("A voxel file of this name is in the model folder. The import writes over it.");
        }
    }
    ImGui::TreePop();
}

void ControlPanel::drawImportResolution()
{
    voxel::VoxelizeOptions& voxelize = importChoice_.voxelize;
    rowLabel("Resolution");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.5f);
    const std::string preview = customResolution_ ? std::string("custom") : std::to_string(voxelize.resolution);
    if (ImGui::BeginCombo("##import resolution", preview.c_str())) {
        for (const std::uint32_t resolution : kImportResolutions) {
            if (ImGui::Selectable(std::to_string(resolution).c_str(),
                                  !customResolution_ && voxelize.resolution == resolution)) {
                voxelize.resolution = resolution;
                customResolution_ = false;
            }
        }
        if (ImGui::Selectable("custom", customResolution_))
            customResolution_ = true;
        ImGui::EndCombo();
    }
    if (customResolution_) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
        int value = static_cast<int>(voxelize.resolution);
        if (ImGui::InputInt("##custom resolution", &value, static_cast<int>(kResolutionStep), 256))
            voxelize.resolution = static_cast<std::uint32_t>(
                std::clamp(value, static_cast<int>(kResolutionStep), static_cast<int>(kMaxResolution)));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("voxels");
    helpMarker(std::format("Voxels along the longest side of the mesh. The voxels lie on the surface, so their number "
                           "and the time grow with the square of the resolution. The models of the thesis use 2048.\n"
                           "custom: any multiple of {} up to {}, so that every brick size divides the grid.",
                           kResolutionStep, kMaxResolution)
                   .c_str());
}

void ControlPanel::drawImportEstimate(const std::filesystem::path& mesh)
{
    // An earlier import of the same mesh with the same rule: the one nearest in resolution.
    const voxel::VoxelizeOptions& voxelize = importChoice_.voxelize;
    const std::string meshName = utf8(mesh.stem());
    const std::string_view rule = voxel::ruleName(voxelize.rule);
    std::size_t from = facts_.models.size();
    double nearest = 0.0;
    for (std::size_t i = 0; i < facts_.modelSummaries.size(); ++i) {
        const std::optional<voxel::VoxelFileSummary>& summary = facts_.modelSummaries[i];
        if (!summary || summary->source.mesh != meshName || summary->source.rule != rule ||
            summary->source.resolution == 0)
            continue;
        const double distance = std::abs(
            std::log(static_cast<double>(voxelize.resolution) / static_cast<double>(summary->source.resolution)));
        if (from == facts_.models.size() || distance < nearest) {
            from = i;
            nearest = distance;
        }
    }
    if (from == facts_.models.size()) {
        ImGui::TextDisabled("Size: no earlier import of %s to scale from", meshName.c_str());
        helpMarker("After one import of this mesh (same rule), the panel estimates the size at other resolutions.");
        return;
    }

    // The voxels lie on the surface: they grow with the square of the resolution.
    const voxel::VoxelFileSummary& summary = *facts_.modelSummaries[from];
    const double scale = std::pow(static_cast<double>(voxelize.resolution) / summary.source.resolution, 2.0);
    const auto voxels = static_cast<std::uint64_t>(static_cast<double>(summary.voxels) * scale);
    const auto fileBytes = static_cast<std::uint64_t>(static_cast<double>(summary.fileBytes) * scale);
    std::string text = std::format("about {} voxels, file {}", formatCount(voxels), formatBytes(fileBytes));
    std::string help = std::format("Scaled from {} (resolution {}): the voxels lie on the surface, so they grow with "
                                   "the square of the resolution.",
                                   utf8(facts_.models.at(from).filename()), summary.source.resolution);
    if (facts_.voxelCount > 0 && !facts_.encodings.empty()) {
        const double bitsPerVoxel = 8.0 * static_cast<double>(facts_.sceneBytes) / facts_.voxelCount;
        const auto gpuBytes = static_cast<std::uint64_t>(static_cast<double>(voxels) * bitsPerVoxel / 8.0);
        text += std::format(", GPU {}", formatBytes(gpuBytes));
        help += std::format("\nGPU: at {:.1f} bits per voxel, the encoding on screen ({}). Another model packs a "
                            "little differently into bricks.",
                            bitsPerVoxel, facts_.encodingChoices.describe(facts_.encoding));
    }
    ImGui::TextDisabled("%s", text.c_str());
    helpMarker(help.c_str());
}

void ControlPanel::drawEncodingSettings()
{
    if (facts_.encodings.empty() || !section("Encoding"))
        return;
    const bool locked = measuring() || !loading_.empty();
    // One switch per setting of the encodings (IEncoding::settings): the panel names no encoding.
    for (const encoding::EncodingChoices::Switch& option : facts_.encodingChoices.switches()) {
        rowLabel(option.setting.c_str());
        const std::string wanted = facts_.encodingChoices.valueOf(wantedEncoding_, option.setting);
        for (const std::string& value : option.values) {
            if (value != option.values.front())
                ImGui::SameLine();
            const std::string id = value + "##" + option.setting;
            if (ImGui::RadioButton(id.c_str(), wanted == value) && !locked)
                selectEncodingSetting(option.setting, value);
            if (ImGui::IsItemHovered()) {
                const std::size_t target = facts_.encodingChoices.pick(wantedEncoding_, option.setting, value);
                const std::string& tip = facts_.encodingChoices.valueDescription(option.setting, value);
                const PanelFacts::Encoding& enc = facts_.encodings.at(target);
                const std::string title = std::format("{}: {} (--encoding {})", option.setting, value, enc.name);
                std::string footer;
                if (encodingSizesBrickSize_ == facts_.brickSize && encodingSizesLeafSize_ == facts_.leafSize &&
                    target < encodingSizes_.size() && encodingSizes_[target]) {
                    footer =
                        std::format("This model ({}): {} ({:.2f} bits/voxel)", bricksText(),
                                    formatBytes(encodingSizes_[target]->bytes), encodingSizes_[target]->bitsPerVoxel);
                } else if (facts_.brickSize > 0) {
                    footer = std::format("Click to encode this model with {} and measure exact VRAM.", bricksText());
                }
                wrappedTooltip(tip.empty() ? enc.description.c_str() : tip.c_str(), title.c_str(),
                               footer.empty() ? nullptr : footer.c_str());
            }
        }
    }
    if (!facts_.brickSizes.empty()) {
        rowLabel("Brick size");
        for (const std::uint32_t size : facts_.brickSizes) {
            if (size != facts_.brickSizes.front())
                ImGui::SameLine();
            if (ImGui::RadioButton(std::format("{}##brick", size).c_str(), wantedBrickSize_ == size) && !locked) {
                wantedBrickSize_ = size;
                problem_.clear();
                keepLeafSizeValid();
            }
            if (ImGui::IsItemHovered()) {
                const std::string title = std::format("Brick size: {}x{}x{} voxels", size, size, size);
                const char* tradeoff =
                    size <= 8
                        ? "Small bricks: tighter AABBs around curved surfaces and short in-brick walks, at the cost "
                          "of many more outer primitives (up to 64x as many boxes as 32^3) and higher per-brick "
                          "metadata overhead."
                        : (size <= 16
                               ? "Medium bricks: balances outer search structure size against in-brick traversal "
                                 "length. At N = 16, a dense 1-bit-per-voxel mask (N^3 bits) and a 16-bit 2D cell "
                                 "grid (16*N^2 bits) occupy the exact same base storage per brick."
                               : "Large bricks: fewest outer AABBs (smallest outer acceleration structure) and "
                                 "strongest 2D-column compression vs 3D masks (N^2 grows far slower than N^3), at the "
                                 "cost of longer walks inside each brick (where min/max mipmap skipping helps most).");
                const std::string body =
                    std::format("Partitions the voxel grid into {0}x{0}x{0} bricks in memory (no re-voxelization). "
                                "Each non-empty brick becomes one AABB primitive in the outer search structure (or "
                                "one per non-empty leaf, Leaf size).\n{1}",
                                size, tradeoff);
                std::string footer;
                if (size == facts_.brickSize && facts_.voxelCount > 0 && facts_.brickCount > 0) {
                    const double brickVoxels = std::pow(static_cast<double>(size), 3.0);
                    const double filled =
                        static_cast<double>(facts_.voxelCount) / (static_cast<double>(facts_.brickCount) * brickVoxels);
                    footer = std::format("Active on this model: {} bricks, {:.1f}% filled. Shortcut: B / Shift+B.",
                                         formatCount(facts_.brickCount), 100.0 * filled);
                } else {
                    footer = "Click to rebrick in memory. Shortcut: B / Shift+B.";
                }
                wrappedTooltip(body.c_str(), title.c_str(), footer.c_str());
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("voxels");
        helpMarker("Voxels along one side of a brick (rebricked in memory). With whole-brick leaves a brick is one "
                   "AABB primitive for the outer search structure. Key B / Shift+B.");
        drawLeafSizeSetting(locked);
    }
    const PanelFacts::Encoding& shown = facts_.encodings.at(facts_.encoding);
    ImGui::TextDisabled("%s, %.2f bits/voxel, encoded in %.0f ms", formatBytes(facts_.sceneBytes).c_str(),
                        8.0 * static_cast<double>(facts_.sceneBytes) /
                            static_cast<double>(std::max<std::uint64_t>(facts_.voxelCount, 1)),
                        facts_.encodeMilliseconds);
    helpMarker((shown.name + ": " + shown.description +
                "\nPer-buffer breakdown and sizes of other encodings are in Measurements -> Data & memory.")
                   .c_str());
}

void ControlPanel::drawLeafSizeSetting(bool locked)
{
    rowLabel("Leaf size");
    const PanelFacts::Encoding& wanted = facts_.encodings.at(wantedEncoding_);
    const std::vector<std::uint32_t> offered = wantedLeafSizeChoices();
    // Every power of two below the brick size, so the row keeps its shape; the ones the wanted
    // encoding cannot make are disabled.
    const std::vector<std::uint32_t> sizes = encoding::leafSizeChoices(wantedBrickSize_, true);
    // Five options do not fit beside the label in a narrow panel: the rest go on the next line,
    // under the first option.
    const float optionsX = ImGui::GetCursorPosX();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const ImGuiStyle& style = ImGui::GetStyle();
    for (const std::uint32_t size : sizes) {
        const std::string text = size == 0 ? std::string("whole brick") : std::to_string(size);
        if (size != sizes.front()) {
            const float width =
                ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(text.c_str()).x;
            if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right)
                ImGui::SameLine();
            else
                ImGui::SetCursorPosX(optionsX);
        }
        const bool available = std::find(offered.begin(), offered.end(), size) != offered.end();
        ImGui::BeginDisabled(!available);
        const std::string label = text + "##leaf";
        if (ImGui::RadioButton(label.c_str(), wantedLeafSize_ == size) && !locked)
            selectLeafSize(size);
        ImGui::EndDisabled();
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            continue; // the texts below are made only for the button under the mouse
        if (size == 0) {
            wrappedTooltip("One primitive (box) per brick, as in Reichl et al. 2012 (bricks of 32). Smaller leaves "
                           "give the search structure smaller boxes; the bricks stay stored as they are.",
                           "Leaf size: whole brick (--leaf-size 0)", "Shortcut: L / Shift+L.");
        } else if (!available) {
            const std::string body =
                std::format("{} keeps one primitive per brick: it cannot cut a brick into leaves.", wanted.name);
            wrappedTooltipWhenDisabled(body.c_str(), std::format("Leaf size: {0}x{0}x{0} voxels", size).c_str());
        } else {
            const std::string body =
                std::format("Each brick of {0}^3 is cut into {1}^3 cubes; each non-empty cube becomes one primitive "
                            "with the tight box around its voxels. Bricks stay stored as they are: the leaves of a "
                            "brick share its data. Smaller boxes for the outer search, more primitives.",
                            wantedBrickSize_, size);
            std::string footer = "Shortcut: L / Shift+L.";
            if (size == facts_.leafSize && wantedBrickSize_ == facts_.brickSize && facts_.brickCount > 0)
                footer = std::format("Active on this model: {} leaves in {} bricks. {}",
                                     formatCount(facts_.primitiveCount), formatCount(facts_.brickCount), footer);
            wrappedTooltip(body.c_str(), std::format("Leaf size: {0}x{0}x{0} voxels (--leaf-size {0})", size).c_str(),
                           footer.c_str());
        }
    }
    helpMarker("Voxels along one side of the cube that one primitive covers. Whole brick: one primitive per brick, "
               "the setup of Reichl et al. 2012. Smaller leaves give the outer search smaller boxes; the bricks stay "
               "stored as they are. Key L / Shift+L.");
}

void ControlPanel::drawRaySettings()
{
    if (!section("Rays"))
        return;
    const bool locked = measuring() || !loading_.empty();
    rowLabel("Ray order");
    for (const std::uint32_t order : {THESIS_RAY_ORDER_ROWS, THESIS_RAY_ORDER_TILES}) {
        if (order != THESIS_RAY_ORDER_ROWS)
            ImGui::SameLine();
        if (ImGui::RadioButton(rayOrderName(order), wantedRayOrder_ == order) && !locked)
            selectRayOrder(order);
        if (ImGui::IsItemHovered()) {
            const bool tiled = order == THESIS_RAY_ORDER_TILES;
            const std::string title =
                tiled ? "Ray order: tiles 8x4" : std::format("Ray order: rows ({}x1)", facts_.warpSize);
            const std::string body =
                tiled
                    ? "Maps each 32-ray GPU warp to a compact 8x4 2D pixel patch. Neighbouring lanes trace a tighter "
                      "ray cone, improving warp coherence, cache reuse, and shared brick traversal."
                    : std::format("Maps each {}-lane GPU warp to a horizontal strip along one scanline. Simple linear "
                                  "indexing, but rays span wider horizontally and can hit more distinct bricks within "
                                  "one warp.",
                                  facts_.warpSize);
            wrappedTooltip(body.c_str(), title.c_str(),
                           "Produces the exact same image and per-ray work counts; only warp grouping and memory "
                           "locality change.");
        }
    }
    helpMarker(std::format("Maps screen pixels to indices in the GPU ray buffer. Each {0}-lane warp traces "
                           "neighbouring ray indices together (a {0}x1 row strip vs an 8x4 2D tile). Same hits and "
                           "counts; affects warp coherence and cache locality.",
                           facts_.warpSize)
                   .c_str());

    drawBookmarks();
    wrapped(std::format("{} x {} rays, yaw {:.1f} deg, pitch {:.1f} deg, distance {:.4g}", facts_.width, facts_.height,
                        camera_.yawDegrees, camera_.pitchDegrees, camera_.distance),
            true);
    if (ImGui::SmallButton("Reset camera (R)") && !measuring())
        returnCamera();
}

void ControlPanel::drawBookmarks()
{
    rowLabel("Cameras");
    helpMarker("Kept cameras. They start as the cameras of the benchmark plan (standard, close, near); every one "
               "can be renamed, moved to the current view or deleted. A camera is kept relative to the scene "
               "(angles, distance factor, target offset), so it works on every model. An orbit camera (no "
               "offset) makes the benchmark command an orbit. Kept in %LOCALAPPDATA%/thesis_renderer/cameras.json.");
    const std::vector<CameraBookmark>& list = bookmarks_.list();
    std::optional<std::size_t> removed;
    if (ImGui::BeginTable("cameras", 1, ImGuiTableFlags_RowBg)) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            const CameraBookmark& bookmark = list[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            if (renaming_ == i) {
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (std::exchange(renameFocus_, false))
                    ImGui::SetKeyboardFocusHere();
                if (ImGui::InputText("##rename", renameText_.data(), renameText_.size(),
                                     ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
                    if (renameText_[0] != '\0') {
                        try {
                            const std::string previous = bookmark.name;
                            bookmarks_.rename(i, renameText_.data());
                            if (bookmark_ == previous)
                                bookmark_ = renameText_.data(); // the camera still stands there
                        } catch (const std::exception& error) {
                            problem_ = error.what();
                        }
                    }
                    renaming_.reset();
                } else if (ImGui::IsItemDeactivated()) {
                    renaming_.reset();
                }
            } else {
                if (ImGui::Selectable(bookmark.name.c_str(), bookmark_ == bookmark.name) && !measuring())
                    selectBookmark(i);
                ImGui::SetItemTooltip("yaw %.1f deg, pitch %.1f deg, distance x%.3g%s\nRight click: rename, move to "
                                      "this view, delete",
                                      bookmark.yaw, bookmark.pitch, bookmark.factor,
                                      bookmark.preset() ? ", orbit" : ", target moved");
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Rename")) {
                        renaming_ = i;
                        renameFocus_ = true;
                        std::snprintf(renameText_.data(), renameText_.size(), "%s", bookmark.name.c_str());
                    }
                    if (ImGui::MenuItem("Move to this view"))
                        saveBookmark(bookmark.name);
                    if (ImGui::MenuItem("Delete"))
                        removed = i;
                    ImGui::EndPopup();
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removed)
        removeBookmark(*removed);
    if (list.empty())
        ImGui::TextDisabled("No kept cameras.");

    const ImGuiStyle& style = ImGui::GetStyle();
    const float keepWidth = ImGui::CalcTextSize("Keep view").x + 2.0f * style.FramePadding.x;
    ImGui::SetNextItemWidth(-(keepWidth + style.ItemSpacing.x));
    const bool entered =
        ImGui::InputTextWithHint("##bookmark name", bookmarks_.freeName().c_str(), bookmarkName_.data(),
                                 bookmarkName_.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Keep view") || entered) {
        saveBookmark(bookmarkName_.data());
        bookmarkName_[0] = '\0';
    }
    ImGui::SetItemTooltip("Keeps the current camera under this name. The same name replaces a kept camera.");
    if (ImGui::SmallButton("Restore defaults")) {
        try {
            bookmarks_.restoreDefaults();
            bookmark_.reset(); // the old names may be gone
            renaming_.reset();
        } catch (const std::exception& error) {
            problem_ = error.what();
        }
    }
    ImGui::SetItemTooltip("Back to the three cameras of the benchmark plan. Kept cameras of your own are deleted.");
}

void ControlPanel::drawTracerTooltip(const PanelFacts::Tracer& tracer) const
{
    if (!ImGui::IsItemHovered())
        return;
    const std::string title = std::format("{} (--tracer {})", tracerLabel(tracer.name), tracer.name);
    const std::string& body = tracer.method.empty() ? tracer.description : tracer.method;
    std::string footer;
    if (tracer.memoryBytes > 0)
        footer = std::format("Structure memory: {}", formatBytes(tracer.memoryBytes));
    if (tracer.buildMilliseconds > 0.0) {
        if (!footer.empty())
            footer += " | ";
        footer += std::format("Build: {:.1f} ms ({})", tracer.buildMilliseconds, tracer.buildOnCpu ? "CPU" : "GPU");
    }
    if (tracer.findsHits) {
        std::string missing;
        const auto addMissing = [&](const char* what) {
            if (!missing.empty())
                missing += ", ";
            missing += what;
        };
        if (!tracer.countsStructureSteps)
            addMissing("internal structure steps");
        if (!tracer.countsCycles)
            addMissing("SM clock cycles");
        if (!tracer.warpsFollowRays)
            addMissing("per-warp max");
        if (!missing.empty()) {
            if (!footer.empty())
                footer += "\n";
            footer += "Cannot count: " + missing + ".";
        }
    }
    wrappedTooltip(body.c_str(), title.c_str(), footer.empty() ? nullptr : footer.c_str());
}

void ControlPanel::drawSearchSettings()
{
    if (!section("Search"))
        return;
    if (ImGui::BeginTable("tracers", 2, ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Tracer", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Structure", ImGuiTableColumnFlags_WidthFixed);
        for (std::size_t i = 0; i < facts_.tracers.size(); ++i) {
            const PanelFacts::Tracer& tracer = facts_.tracers[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(tracerLabel(tracer.name), i == activeTracer_, ImGuiSelectableFlags_SpanAllColumns) &&
                !measuring())
                selectTracer(i);
            drawTracerTooltip(tracer);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", formatBytes(tracer.memoryBytes).c_str());
        }
        ImGui::EndTable();
    }
    for (const std::string& skipped : facts_.skippedTracers) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kProblemColor, "Not available: %s", skipped.c_str());
        ImGui::PopTextWrapPos();
    }
    drawComparisonChoice();
}

void ControlPanel::drawComparisonChoice()
{
    rowLabel("A/B image");
    ImGui::SetNextItemWidth(-FLT_MIN);
    const char* preview = splitTracer_ ? tracerLabel(facts_.tracers.at(*splitTracer_).name) : "off";
    if (ImGui::BeginCombo("##split", preview)) {
        if (ImGui::Selectable("off", !splitTracer_))
            compareInImage(std::nullopt);
        for (std::size_t i = 0; i < facts_.tracers.size(); ++i) {
            if (i == activeTracer_)
                continue;
            const char* reason = unavailableViewFor(shading_.mode, i);
            ImGui::BeginDisabled(reason != nullptr);
            if (ImGui::Selectable(tracerLabel(facts_.tracers[i].name), splitTracer_ == i))
                compareInImage(i);
            ImGui::EndDisabled();
            if (reason)
                wrappedTooltipWhenDisabled(reason, tracerLabel(facts_.tracers[i].name));
            else
                drawTracerTooltip(facts_.tracers[i]);
        }
        ImGui::EndCombo();
    }
    helpMarker("The image shows the selected tracer (A) left of a line and this tracer (B) right of it: same rays, "
               "same view, same colour scale. Drag the line. Both tracers run in each frame, so the window keeps "
               "no trace times while it is on.");
    if (splitTracer_ && !splitTracer()) {
        if (const char* reason = unavailableViewFor(shading_.mode, *splitTracer_))
            ImGui::TextColored(kProblemColor, "B cannot show this view: %s", reason);
        else
            ImGui::TextDisabled("B is off while Quick timing runs.");
    }
}

void ControlPanel::drawOutputSettings()
{
    if (!section("Output"))
        return;
    rowLabel("View");
    ImGui::SetNextItemWidth(-FLT_MIN);
    const ViewInfo* current = findView(shading_.mode);
    if (ImGui::BeginCombo("##view", current ? std::format("{}  {}", current->keyName, current->name).c_str() : "")) {
        for (const auto& [title, views] : {std::pair{"Hit", imageViews()}, std::pair{"Work per ray", workViews()}}) {
            ImGui::SeparatorText(title);
            for (const ViewInfo& view : views) {
                const char* reason = unavailableView(view.mode);
                ImGui::BeginDisabled(reason != nullptr);
                if (ImGui::Selectable(std::format("{}  {}", view.keyName, view.name).c_str(),
                                      shading_.mode == view.mode))
                    selectView(view.mode);
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    const std::string heading = std::format("{}  {}", view.keyName, view.name);
                    if (reason)
                        wrappedTooltipWhenDisabled(reason, heading.c_str(), view.legend);
                    else
                        wrappedTooltipWhenDisabled(view.legend, heading.c_str());
                }
            }
        }
        ImGui::EndCombo();
    }
    if (current)
        helpMarker(!facts_.voxelCount && shading_.mode == ShadingMode::Shaded
                       ? "Light on the visible faces of the boxes."
                       : current->legend);

    rowLabel("Vsync");
    bool vsync = wantedVsync_;
    if (ImGui::Checkbox("##vsync", &vsync))
        setVsync(vsync);
    ImGui::SameLine();
    if (!wantedVsync_ && vsyncWaits_)
        ImGui::TextColored(kProblemColor, "off not offered by the driver");
    else
        ImGui::TextDisabled("%s", vsyncWaits_ ? "on: frames at the display rate" : "off: frames back to back");
    helpMarker("On: each frame waits for the display, the GPU idles between frames and lowers its clock (about 800 "
               "MHz instead of about 2500 MHz on a laptop GPU), so the trace times on screen and in Quick timing "
               "come out higher, and unevenly per tracer. Off: frames back to back, the GPU stays busy and keeps a "
               "high clock; more heat and power. Thesis numbers come from --benchmark either way. Start option "
               "--no-vsync.");

    drawLight();
    const bool ranged = shading_.mode == ShadingMode::Distance || resolve::showsCount(shading_.mode);
    if (ranged) {
        rowLabel("Range");
        bool automatic = autoRanges_;
        if (ImGui::Checkbox("automatic", &automatic))
            setAutoRanges(automatic);
        const char* rangeTip =
            "On: tracks the active frame (distance spans visible hits; count views set max to p99 once per second).\n"
            "Off (or after manual drag): locks the range so colours compare directly across tracers or encodings.";
        wrappedTooltip(rangeTip, "Automatic colour range");
        helpMarker(rangeTip);
    }
    if (shading_.mode == ShadingMode::Distance) {
        rowLabel("");
        ImGui::SetNextItemWidth(-FLT_MIN);
        const float speed = std::max(0.001f, 0.002f * (shading_.distanceFar - shading_.distanceNear));
        if (ImGui::DragFloatRange2("##distance", &shading_.distanceNear, &shading_.distanceFar, speed, 0.0f, 1e7f,
                                   "near %.4g", "far %.4g"))
            autoRanges_ = false;
    }
    if (resolve::showsCount(shading_.mode)) {
        resolve::ColorScale& scale = shading_.workScale;
        rowLabel("Scale max");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0f);
        const float speed = std::max(1.0f, 0.005f * scale.maximum);
        if (ImGui::DragFloat("##scale max", &scale.maximum, speed, 1.0f, 1e9f, "%.0f", ImGuiSliderFlags_AlwaysClamp))
            autoRanges_ = false;
        wrappedTooltip("Count mapped to the top of the colour bar (yellow). Counts above this clamp to white. Drag "
                       "to adjust (locks automatic range).",
                       "Scale maximum");
        ImGui::SameLine();
        if (ImGui::RadioButton("linear", scale.kind == resolve::ScaleKind::Linear))
            scale.kind = resolve::ScaleKind::Linear;
        wrappedTooltip("Maps counts linearly from 0 to Scale max across the Viridis palette. Best when counts fall "
                       "in a narrow range.",
                       "Linear colour scale");
        ImGui::SameLine();
        if (ImGui::RadioButton("log2", scale.kind == resolve::ScaleKind::Log2))
            scale.kind = resolve::ScaleKind::Log2;
        wrappedTooltip("Maps log2(count) / log2(Scale max) across the Viridis palette. Keeps both low counts and "
                       "rare extreme outliers readable in the same frame.",
                       "Logarithmic (log2) colour scale");
        helpMarker("Viridis colour map: equal steps of the count look like equal steps of colour, lightness rises "
                   "with the count. log2: position on the map is log2(count) / log2(maximum). The bar is on the "
                   "image.");
        rowLabel("Per warp");
        const bool warps = imageWarps();
        bool warpMaximum = warps && shading_.warpSize > 0; // as the image shows it (shading())
        const std::string warpHelp =
            warps ? std::format("A warp is {0} GPU threads executing together. Here one warp traces {0} neighbouring "
                                "rays of the ray list (Rays -> Ray order), and stays busy until its slowest ray "
                                "finishes.\nOn: each pixel shows its warp's maximum count (the true cost the GPU "
                                "pays). Measurements -> Ray work -> Warp use shows the fraction of that work rays "
                                "actually needed.",
                                facts_.warpSize)
                  : std::string(activeTracerWarps()
                                    ? "The B tracer of the A/B image is a ray tracing pipeline, whose warp grouping "
                                      "is driver-managed and unknown. Both sides share one legend, so both show "
                                      "per-ray counts."
                                    : "This tracer uses a ray tracing pipeline: the driver groups rays into warps and "
                                      "reordering may regroup them mid-trace, so per-warp grouping is not known.");
        ImGui::BeginDisabled(!warps);
        if (ImGui::Checkbox("largest in the warp", &warpMaximum))
            showWarpMaximum(warpMaximum);
        ImGui::EndDisabled();
        wrappedTooltipWhenDisabled(warpHelp.c_str(), "Per-warp maximum");
        helpMarker(warpHelp.c_str());
    }
    if (resolve::showsWork(shading_.mode))
        ImGui::TextDisabled("Counting shader: its frames give no trace time.");
}

void ControlPanel::drawLight()
{
    if (!resolve::usesLight(shading_.mode))
        return;
    resolve::LightDirection& light = shading_.light;
    drawLightSphere();
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
    ImGui::SliderAngle("Azimuth", &light.azimuth, -180.0f, 180.0f, "%.0f deg");
    wrappedTooltip("Angle of the light around the vertical axis (+Y). 0 deg: from +Z. Ctrl + left-drag in the image "
                   "also moves the light.");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
    ImGui::SliderAngle("Elevation", &light.elevation, -90.0f, 90.0f, "%.0f deg");
    wrappedTooltip("Angle of the light above the horizontal plane. 90 deg: straight from above.");
    if (ImGui::SmallButton("Reset light"))
        light = resolve::LightDirection{};
    ImGui::EndGroup();
}

void ControlPanel::drawLightSphere()
{
    // A sphere seen from the current camera, lit with the same rule and display curve as the
    // lit views (shade.slang). The dot marks the light: filled when the light is on the camera
    // side of the sphere, a ring when it is behind. A click or drag on the sphere puts the light
    // above the point under the mouse.
    resolve::LightDirection& light = shading_.light;
    const core::CameraFrame frame = camera_.frame(1.0f);
    const glm::vec3 right = glm::normalize(frame.right);
    const glm::vec3 up = glm::normalize(frame.up);
    const glm::vec3 back = -glm::normalize(frame.forward); // towards the viewer
    const float horizontal = std::cos(light.elevation);
    const glm::vec3 toLight{horizontal * std::sin(light.azimuth), std::sin(light.elevation),
                            horizontal * std::cos(light.azimuth)};
    const glm::vec3 lightInView{glm::dot(toLight, right), glm::dot(toLight, up), glm::dot(toLight, back)};

    const float size = ImGui::GetFrameHeight() * 3.0f + 2.0f * ImGui::GetStyle().ItemSpacing.y;
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##light sphere", ImVec2(size, size));
    const float radius = 0.5f * size - 1.0f;
    const ImVec2 centre(corner.x + 0.5f * size, corner.y + 0.5f * size);

    if (ImGui::IsItemActive()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        float x = (mouse.x - centre.x) / radius;
        float y = (centre.y - mouse.y) / radius;
        const float length = std::sqrt(x * x + y * y);
        if (length > 1.0f) {
            x /= length;
            y /= length;
        }
        const float z = std::sqrt(std::max(0.0f, 1.0f - x * x - y * y));
        const glm::vec3 world = glm::normalize(x * right + y * up + z * back);
        light.azimuth = std::atan2(world.x, world.z);
        light.elevation = std::asin(std::clamp(world.y, -1.0f, 1.0f));
    }
    wrappedTooltip("The light on a sphere seen from the camera. Filled dot: in front, ring: behind. Click or drag to "
                   "place the light.");

    ImDrawList* draw = ImGui::GetWindowDrawList();
    constexpr int kCells = 28;
    const float cell = 2.0f * radius / kCells;
    for (int row = 0; row < kCells; ++row) {
        for (int column = 0; column < kCells; ++column) {
            const float x = -1.0f + (column + 0.5f) * 2.0f / kCells;
            const float y = 1.0f - (row + 0.5f) * 2.0f / kCells;
            const float rr = x * x + y * y;
            if (rr > 1.0f)
                continue;
            const glm::vec3 normal{x, y, std::sqrt(1.0f - rr)};
            const float linear = 0.8f * (0.25f + 0.75f * std::max(glm::dot(normal, lightInView), 0.0f));
            const auto grey = static_cast<int>(255.0f * std::pow(linear, 1.0f / 2.2f) + 0.5f);
            const ImVec2 min(centre.x - radius + column * cell, centre.y - radius + row * cell);
            draw->AddRectFilled(min, ImVec2(min.x + cell + 0.5f, min.y + cell + 0.5f), IM_COL32(grey, grey, grey, 255));
        }
    }
    draw->AddCircle(centre, radius, ImGui::GetColorU32(ImGuiCol_Border), 48, 1.0f);

    const ImVec2 dot(centre.x + lightInView.x * radius, centre.y - lightInView.y * radius);
    const ImU32 yellow = ImGui::ColorConvertFloat4ToU32(kHighlightColor);
    if (lightInView.z >= 0.0f) {
        draw->AddCircleFilled(dot, 4.0f, yellow);
        draw->AddCircle(dot, 4.0f, IM_COL32(40, 30, 0, 255), 12, 1.0f);
    } else {
        draw->AddCircle(dot, 4.0f, yellow, 12, 2.0f);
    }
}

void ControlPanel::drawKeys()
{
    ImGui::Spacing();
    if (!sectionHeader("Keys and mouse", false))
        return;
    static constexpr std::pair<const char*, const char*> kKeys[] = {
        {"Left drag", "orbit"},
        {"Ctrl + left drag", "move the light"},
        {"Wheel", "zoom"},
        {"Right drag", "fly: look; W/A/S/D move, Q/E down/up, Shift x4, wheel speed"},
        {"Right click", "pick the pixel under the mouse"},
        {"Left / Right", "previous / next step of the ray walk"},
        {"V", "ray from the side"},
        {"S", "search structure"},
        {"Esc", "let the ray go"},
        {"Tab, E, B, L", "next tracer, encoding, brick size, leaf size (Shift: previous)"},
        {"1-9, 0, -, =, C", "views (C: GPU clock cycles)"},
        {"M", "quick timing"},
        {"R", "reset camera"},
        {"F", "image only: fold every window, or open them all"},
        {"P", "save the image (PNG, legend, command)"},
        {"Drag the A/B line", "move the line of the A/B image"},
    };
    if (ImGui::BeginTable("keys", 2, ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("key", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthStretch);
        for (const auto& [key, action] : kKeys) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(key);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", action);
        }
        ImGui::EndTable();
    }
}

} // namespace thesis::app
