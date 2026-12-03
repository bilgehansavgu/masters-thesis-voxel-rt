#include "StructureView.h"

#include "PanelWidgets.h"

#include "thesis/shared/RayLog.h"

#include <glm/common.hpp>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <string>

namespace thesis::app {

namespace {

using Kind = tracing::CutRect::Kind;

constexpr ImU32 kEmptyColour = IM_COL32(150, 165, 175, 150);
constexpr ImU32 kFullColour = IM_COL32(80, 160, 255, 235);
constexpr ImU32 kFullFill = IM_COL32(80, 160, 255, 70);
constexpr ImU32 kGroupColour = IM_COL32(255, 140, 70, 235);
constexpr ImU32 kGridColour = IM_COL32(150, 165, 175, 110);
constexpr ImU32 kStepColour = IM_COL32(255, 205, 66, 255); // the ray and its steps, gold as on the model
constexpr ImU32 kStepFaint = IM_COL32(255, 205, 66, 90);
// More rectangles than this make the image unreadable and the frame slow.
constexpr std::size_t kMaxRects = 6000;

ImU32 colourOf(Kind kind)
{
    switch (kind) {
    case Kind::Empty:
        return kEmptyColour;
    case Kind::Full:
        return kFullColour;
    case Kind::Group:
        return kGroupColour;
    case Kind::Line:
        return kGridColour;
    }
    return kFullColour;
}

// The legend of a cut: a small square in the colour of each kind of line, and what it means.
void drawLegend(const tracing::StructureCut& cut)
{
    for (const auto& entry : cut.legend) {
        // The UI font has no square glyph.
        const float size = ImGui::GetTextLineHeight() * 0.7f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float inset = (ImGui::GetTextLineHeight() - size) * 0.5f;
        ImGui::GetWindowDrawList()->AddRect({at.x, at.y + inset}, {at.x + size, at.y + inset + size},
                                            colourOf(entry.kind), 0.0f, 0, 2.0f);
        ImGui::Dummy({size, ImGui::GetTextLineHeight()});
        ImGui::SameLine();
        ImGui::TextUnformatted(entry.text.c_str());
    }
    if (cut.rects.size() > kMaxRects)
        ImGui::TextDisabled("Only the first %zu rectangles are drawn.", kMaxRects);
}

// The outline of a rectangle of `plane` on the model.
void outline(const OverlayPainter& painter, const tracing::CutPlane& plane, glm::vec2 lo, glm::vec2 hi, ImU32 colour,
             float thickness)
{
    const glm::vec3 a = plane.world(lo), b = plane.world({hi.x, lo.y}), c = plane.world(hi),
                    d = plane.world({lo.x, hi.y});
    painter.line(a, b, colour, thickness);
    painter.line(b, c, colour, thickness);
    painter.line(c, d, colour, thickness);
    painter.line(d, a, colour, thickness);
}

} // namespace

tracing::IStructureDiagram* StructureView::diagram(std::size_t tracer, const DiagramFactory& make,
                                                   const LessonGeometry& scene, const core::Bounds& bounds)
{
    if (tracer >= diagrams_.size()) {
        diagrams_.resize(tracer + 1);
        made_.resize(tracer + 1, false);
        details_.resize(tracer + 1, 0);
    }
    if (!made_[tracer]) {
        made_[tracer] = true;
        if (make) {
            diagrams_[tracer] = make({scene.bounds, bounds, scene.grid, primitiveShape(scene)});
            if (diagrams_[tracer]) {
                if (const auto detail = diagrams_[tracer]->detail())
                    details_[tracer] = detail->initial;
            }
        }
    }
    return diagrams_[tracer].get();
}

void StructureView::follow(std::size_t tracer, const DiagramFactory& make, const LessonGeometry& scene,
                           const core::Bounds& bounds)
{
    tracer_ = tracer;
    if (!visible_)
        return;
    tracing::IStructureDiagram* shown = diagram(tracer, make, scene, bounds);
    if (!shown)
        return;
    const int detail = details_[tracer];
    if (cutTracer_ != tracer || cutPercentBuilt_ != cutPercent_ || detailBuilt_ != detail) {
        cutTracer_ = tracer;
        cutPercentBuilt_ = cutPercent_;
        detailBuilt_ = detail;
        plane_ = tracing::CutPlane::horizontal(bounds.lo.y + (bounds.hi.y - bounds.lo.y) *
                                                                 (static_cast<float>(cutPercent_) / 100.0f));
        cut_ = shown->cut(plane_, detail);
    }
}

void StructureView::controls(std::size_t tracer, const DiagramFactory& make, const LessonGeometry& scene,
                             const core::Bounds& bounds)
{
    ImGui::Checkbox("Show the search structure", &visible_);
    if (!visible_)
        return;
    const tracing::IStructureDiagram* shown = diagram(tracer, make, scene, bounds);
    if (!shown) {
        ImGui::TextDisabled("This method has no search structure.");
        return;
    }
    ImGui::SliderInt("Cut height", &cutPercent_, 0, 100, "%d %%");
    if (const auto spec = shown->detail())
        ImGui::SliderInt(spec->name.c_str(), &details_[tracer], spec->min, spec->max);
    follow(tracer, make, scene, bounds); // the text below is of the cut of this frame's height and detail

    ImGui::TextWrapped("%s", cut_.text.c_str());
    drawLegend(cut_);
}

void StructureView::draw(const OverlayPainter& painter) const
{
    if (!visible_ || cutTracer_ != tracer_)
        return;
    if (const auto& grid = cut_.gridLines; grid && !grid->u.empty() && !grid->v.empty()) {
        // The lines of every cell of the cut; the cells that hold a brick are drawn on top.
        for (const float u : grid->u)
            painter.line(plane_.world({u, grid->v.front()}), plane_.world({u, grid->v.back()}), kGridColour, 1.0f);
        for (const float v : grid->v)
            painter.line(plane_.world({grid->u.front(), v}), plane_.world({grid->u.back(), v}), kGridColour, 1.0f);
    }
    const std::size_t drawn = std::min(cut_.rects.size(), kMaxRects);
    for (const Kind kind : {Kind::Empty, Kind::Group, Kind::Full}) {
        for (std::size_t i = 0; i < drawn; ++i) {
            const tracing::CutRect& rect = cut_.rects[i];
            if (rect.kind == kind)
                outline(painter, plane_, rect.lo, rect.hi, colourOf(kind), kind == Kind::Empty ? 1.0f : 1.5f);
        }
    }
}

void StructureView::rayPlane(std::size_t tracer, const DiagramFactory& make, const LessonGeometry& scene,
                             const core::Bounds& bounds, const RayLesson& lesson, std::size_t stageIndex,
                             std::size_t eventIndex)
{
    tracing::IStructureDiagram* shown = diagram(tracer, make, scene, bounds);
    if (!shown)
        return;
    int& detail = details_[tracer];
    const bool newRay = rayTracer_ != tracer || rayOrigin_ != lesson.origin || rayDirection_ != lesson.direction;
    if (newRay || rayDetailBuilt_ != detail) {
        if (newRay) {
            zoom_ = 1.0f;
            pan_ = glm::vec2(0.0f);
            eventShown_ = {kNone, kNone};
        }
        rayTracer_ = tracer;
        rayOrigin_ = lesson.origin;
        rayDirection_ = lesson.direction;
        rayDetailBuilt_ = detail;
        rayPlane_ = tracing::CutPlane::vertical(lesson.origin, lesson.direction);
        rayCut_ = shown->cut(rayPlane_, detail);
        // At zoom 1 the panel shows the scene and every box of the walk: a walk can begin outside
        // the scene (the cube of an octree is larger than the scene).
        rayScene_ = rayPlane_.cut({bounds.lo, bounds.hi});
        rayFit_ = rayScene_.value_or(tracing::PlaneRect{});
        for (const RayStage& stage : lesson.stages)
            for (const RayEvent& event : stage.events)
                for (const core::Aabb& box : event.boxes)
                    if (const auto rect = rayPlane_.cut(box)) {
                        rayFit_.lo = glm::min(rayFit_.lo, rect->lo);
                        rayFit_.hi = glm::max(rayFit_.hi, rect->hi);
                    }
    }

    ImGui::TextDisabled("Cut along the ray");
    const std::string help = "Vertical plane that holds the ray. u: distance along the plane, the ray runs from left "
                             "to right; v: height y. Every cell, node and AABB that the ray enters lies in this "
                             "plane.\n\n" +
                             rayCut_.text;
    helpMarker(help.c_str());
    if (const auto spec = shown->detail())
        ImGui::SliderInt(std::format("{}##along the ray", spec->name).c_str(), &detail, spec->min, spec->max);
    if (!rayScene_) {
        ImGui::TextDisabled("The plane of the ray misses the scene.");
        return;
    }

    // Area and mouse: left drag pans, the wheel zooms towards the cursor.
    const ImVec2 start = ImGui::GetCursorScreenPos();
    // At least one point wide: an Inspector narrower than its padding leaves no room, and ImGui
    // asserts on a button of width 0.
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    const glm::vec2 extent = glm::max(rayFit_.hi - rayFit_.lo, glm::vec2(1e-6f));
    const float line = ImGui::GetTextLineHeight();
    const float height = std::clamp(width * extent.y / extent.x, 8.0f * line, 18.0f * line);
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::InvisibleButton("cut along the ray", {width, height}, ImGuiButtonFlags_MouseButtonLeft);
    // The wheel zooms the cut instead of scrolling the panel.
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const glm::vec2 middle{start.x + width * 0.5f, start.y + height * 0.5f};
    if (ImGui::IsItemActive())
        pan_ += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
    if (ImGui::IsItemHovered()) {
        if (io.MouseWheel != 0.0f) {
            // Keep the point under the cursor in place.
            const float zoom = std::clamp(zoom_ * std::pow(1.2f, io.MouseWheel), 1.0f, 512.0f);
            const glm::vec2 cursor = glm::vec2(io.MousePos.x, io.MousePos.y) - middle;
            pan_ = cursor - (cursor - pan_) * (zoom / zoom_);
            zoom_ = zoom;
        }
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            zoom_ = 1.0f;
            pan_ = glm::vec2(0.0f);
        }
    }
    ImGui::SetItemTooltip("Left drag: pan · wheel: zoom · double-click: fit (zoom %.1fx)", zoom_);

    // (u, v) to the screen: the scene fits at zoom 1, v goes up.
    const glm::vec2 centre = 0.5f * (rayFit_.lo + rayFit_.hi);
    const float scale = zoom_ * 0.94f * std::min(width / extent.x, height / extent.y);
    const auto screen = [&](glm::vec2 uv) {
        return ImVec2{middle.x + pan_.x + (uv.x - centre.x) * scale, middle.y + pan_.y - (uv.y - centre.y) * scale};
    };
    const auto onRay = [&](float t) { return rayPlane_.coordinates(lesson.origin + t * lesson.direction); };

    const RayStage* stage = stageIndex < lesson.stages.size() ? &lesson.stages[stageIndex] : nullptr;
    const RayEvent* event = stage && eventIndex < stage->events.size() ? &stage->events[eventIndex] : nullptr;
    // A new event that lies outside the area is moved to its middle.
    if (event && eventShown_ != std::pair{stageIndex, eventIndex}) {
        eventShown_ = {stageIndex, eventIndex};
        std::optional<glm::vec2> focus;
        if (event->t) {
            focus = onRay(*event->t);
        } else if (!event->boxes.empty()) {
            if (const auto rect = rayPlane_.cut(event->boxes.front()))
                focus = 0.5f * (rect->lo + rect->hi);
        }
        if (focus) {
            const ImVec2 at = screen(*focus);
            if (at.x < start.x || at.x > start.x + width || at.y < start.y || at.y > start.y + height)
                pan_ += middle - glm::vec2(at.x, at.y);
        }
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 end{start.x + width, start.y + height};
    draw->AddRectFilled(start, end, IM_COL32(16, 29, 39, 255), 4.0f);
    draw->PushClipRect(start, end, true);
    const auto rectangle = [&](glm::vec2 lo, glm::vec2 hi, ImU32 colour, float thickness) {
        draw->AddRect(screen({lo.x, hi.y}), screen({hi.x, lo.y}), colour, 0.0f, 0, thickness);
    };

    if (const auto& grid = rayCut_.gridLines; grid && !grid->u.empty() && !grid->v.empty()) {
        for (const float u : grid->u)
            draw->AddLine(screen({u, grid->v.front()}), screen({u, grid->v.back()}), kGridColour, 1.0f);
        for (const float v : grid->v)
            draw->AddLine(screen({grid->u.front(), v}), screen({grid->u.back(), v}), kGridColour, 1.0f);
    }
    const std::size_t drawn = std::min(rayCut_.rects.size(), kMaxRects);
    for (const Kind kind : {Kind::Empty, Kind::Group, Kind::Full}) {
        for (std::size_t i = 0; i < drawn; ++i) {
            const tracing::CutRect& rect = rayCut_.rects[i];
            if (rect.kind != kind)
                continue;
            if (kind == Kind::Full)
                draw->AddRectFilled(screen({rect.lo.x, rect.hi.y}), screen({rect.hi.x, rect.lo.y}), kFullFill);
            rectangle(rect.lo, rect.hi, colourOf(kind), kind == Kind::Empty ? 1.0f : 1.5f);
        }
    }
    rectangle(rayScene_->lo, rayScene_->hi, IM_COL32(110, 140, 160, 160), 1.0f);

    // The steps before the current one (faint), the ray, and the current step.
    if (stage && stage->cumulative)
        for (std::size_t i = 0; i < eventIndex && i < stage->events.size(); ++i)
            for (const auto& box : stage->events[i].boxes)
                if (const auto rect = rayPlane_.cut(box))
                    rectangle(rect->lo, rect->hi, kStepFaint, 1.0f);
    const ImVec2 from = screen(onRay(0.0f)), to = screen(onRay(lesson.length));
    draw->AddLine(from, to, IM_COL32(32, 30, 24, 230), 4.0f);
    draw->AddLine(from, to, kStepColour, 2.0f);
    if (lesson.face)
        draw->AddCircleFilled(to, 4.5f, kStepColour);
    std::size_t offPlane = 0;
    if (event) {
        if (const float reach = eventReach(lesson, *event); reach > lesson.length)
            draw->AddLine(to, screen(onRay(reach)), kStepFaint, 1.5f);
        for (const auto& box : event->boxes) {
            if (const auto rect = rayPlane_.cut(box))
                rectangle(rect->lo, rect->hi, kStepColour, 2.0f);
            else
                ++offPlane;
        }
        if (event->t) {
            const ImVec2 at = screen(onRay(*event->t));
            draw->AddCircleFilled(at, 5.0f, IM_COL32(18, 25, 32, 255));
            draw->AddCircleFilled(at, 3.0f, kStepColour);
        }
    }
    if (offPlane > 0)
        draw->AddText({start.x + 6.0f, start.y + 4.0f}, kStepColour,
                      offPlane == 1 ? "box of this step: off the plane" : "boxes of this step: off the plane");
    draw->PopClipRect();

    drawLegend(rayCut_);
    ImGui::TextDisabled("gold: ray, current step | faint gold: steps before");
}

std::optional<RayStage> StructureView::searchStep(const tracing::RayLog& log, const PrimaryRay& ray, std::size_t tracer,
                                                  const DiagramFactory& make, const LessonGeometry& scene,
                                                  const core::Bounds& bounds)
{
    tracing::IStructureDiagram* structure = diagram(tracer, make, scene, bounds);
    if (!structure)
        return std::nullopt;
    structure->beginWalk();
    const tracing::WalkText text = structure->walkText();
    RayStage stage{"Traversal", "", text.tooltip, {}, false, true};
    const auto& steps = log.steps;
    std::size_t nodes = 0, tests = 0;

    // What the brick test that starts at steps[i] (a PRIMITIVE event) logged before the next
    // primitive or structure step: the distance of a closer hit, if it found one, and how many
    // cells and mipmap cells it visited inside the brick.
    struct TestResult {
        std::optional<float> hit;
        std::size_t cells = 0;
        std::size_t mipmapCells = 0;
    };
    const auto testResult = [&](std::size_t i) {
        TestResult result;
        for (std::size_t j = i + 1; j < steps.size(); ++j) {
            const auto kind = steps[j].kind;
            if (kind == THESIS_LOG_CLOSER_HIT && steps[j].a == steps[i].a)
                result.hit = steps[j].t;
            else if (kind == THESIS_LOG_CELL)
                ++result.cells;
            else if (kind == THESIS_LOG_MIPMAP)
                ++result.mipmapCells;
            else if (kind == THESIS_LOG_PRIMITIVE || kind == THESIS_LOG_STRUCTURE_STEP || kind == THESIS_LOG_RESULT)
                break;
        }
        return result;
    };
    const auto visited = [](const TestResult& r) {
        return r.mipmapCells ? std::format("{} cells, {} mipmap cells", r.cells, r.mipmapCells)
                             : std::format("{} cells", r.cells);
    };

    // A test that visits no cell is not explained by the log alone. The label gives the facts the
    // reader needs: where the ray meets the box (CPU slab test on the same ray), and the closest
    // hit found before it. It names no cause: the GPU does not say why it handed over the box.
    float closestSoFar = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto& e = steps[i];
        if (e.kind == THESIS_LOG_CLOSER_HIT)
            closestSoFar = std::min(closestSoFar, e.t);
        RayEvent event;
        if (e.kind == THESIS_LOG_PRIMITIVE) {
            ++tests;
            const TestResult result = testResult(i);
            event.positive = result.hit.has_value();
            event.t = result.hit;
            if (result.hit) {
                event.label = std::format("{} · primitive {} · hit, t = {:.4g} · {}", text.brickTest, e.a, *result.hit,
                                          visited(result));
            } else if (result.cells > 0 || result.mipmapCells > 0) {
                event.label = std::format("{} · primitive {} · no hit · {}", text.brickTest, e.a, visited(result));
            } else {
                std::string where = "ray misses the box";
                if (e.a < scene.bounds.size())
                    if (const auto inside = rayBoxInterval(ray, scene.bounds[e.a]))
                        where = std::format("box from t = {:.4g}", inside->x);
                const std::string closest = std::isinf(closestSoFar)
                                                ? std::string("no hit before")
                                                : std::format("closest hit so far t = {:.4g}", closestSoFar);
                event.label =
                    std::format("{} · primitive {} · no hit · 0 cells · {}, {}", text.brickTest, e.a, where, closest);
            }
            if (e.a < scene.bounds.size())
                event.boxes.push_back(scene.bounds[e.a]);
        } else if (auto step = structure->walkStep(steps, i)) {
            ++nodes;
            event.label = std::move(step->label);
            event.boxes = std::move(step->boxes);
            event.t = step->t;
            event.positive = step->positive;
        } else {
            continue;
        }
        stage.events.push_back(std::move(event));
    }

    const tracing::PrimitiveWords words = tracing::primitiveWords(primitiveShape(scene));
    stage.summary = text.stepName.empty()
                        ? std::format("internal traversal not observable · {} candidate {}", tests, words.many)
                        : std::format("{} {} · {} {} tests", nodes, text.stepName, tests, words.one);
    if (log.lostSteps)
        stage.summary += " · log incomplete";
    if (stage.events.empty())
        stage.events.push_back({"no traversal events recorded"});
    return stage;
}

} // namespace thesis::app
