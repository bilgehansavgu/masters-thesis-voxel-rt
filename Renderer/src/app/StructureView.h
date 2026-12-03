#pragma once

// Side: View

#include "Overlay.h"
#include "RayLesson.h"

#include "thesis/tracing/StructureDiagram.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace thesis::app {

// Makes the diagram of one tracer's search structure (tracing::ITracer::diagram); null if the
// tracer has none.
using DiagramFactory = std::function<std::unique_ptr<tracing::IStructureDiagram>(const tracing::DiagramInput&)>;

// Shows the search structure of one tracer in two cuts. On the model: a horizontal cut at a
// height that the user picks. In the panel: the vertical cut that holds the picked ray, with the
// steps of its walk. The tracer describes its structure (tracing::IStructureDiagram); this class
// only draws the shapes and the text, so it works for every tracer without knowing it.
class StructureView {
public:
    // The panel controls of the horizontal cut. `tracer` is the index of the tracer in the panel,
    // `make` its diagram.
    void controls(std::size_t tracer, const DiagramFactory& make, const LessonGeometry& scene,
                  const core::Bounds& bounds);
    // Keeps the horizontal cut that draw() shows on `tracer`, made again when the tracer, the
    // height or the detail changed. Call it each frame before draw(): the controls may be folded
    // away, and the S key and the Tab key work without them.
    void follow(std::size_t tracer, const DiagramFactory& make, const LessonGeometry& scene,
                const core::Bounds& bounds);
    [[nodiscard]] bool visible() const { return visible_; }
    void show(bool on) { visible_ = on; }
    // The horizontal cut on the model.
    void draw(const OverlayPainter& painter) const;

    // The cut through the vertical plane of the lesson's ray, flat in the panel, with the ray and
    // the highlights of one event of the walk. Left drag pans, the wheel zooms, a double-click fits.
    void rayPlane(std::size_t tracer, const DiagramFactory& make, const LessonGeometry& scene,
                  const core::Bounds& bounds, const RayLesson& lesson, std::size_t stage, std::size_t event);

    // The traversal of one recorded ray as a stage of the ray walk: one event for each structure
    // step and each brick test, in the order of the GPU log. None if the tracer has no diagram.
    // `ray` is the logged ray, for where it meets a box that the log does not place.
    [[nodiscard]] std::optional<RayStage> searchStep(const tracing::RayLog& log, const PrimaryRay& ray,
                                                     std::size_t tracer, const DiagramFactory& make,
                                                     const LessonGeometry& scene, const core::Bounds& bounds);

private:
    static constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

    // The diagram of `tracer`, made on first use.
    [[nodiscard]] tracing::IStructureDiagram* diagram(std::size_t tracer, const DiagramFactory& make,
                                                      const LessonGeometry& scene, const core::Bounds& bounds);

    bool visible_ = false;
    std::size_t tracer_ = kNone;
    int cutPercent_ = 50;
    std::vector<std::unique_ptr<tracing::IStructureDiagram>> diagrams_; // by tracer index
    std::vector<bool> made_;                                            // diagram of that tracer asked for
    std::vector<int> details_;                                          // value of each diagram's detail control

    // What the current horizontal cut was made for, to make it again only on change.
    std::size_t cutTracer_ = kNone;
    int cutPercentBuilt_ = -1;
    int detailBuilt_ = -1;
    tracing::CutPlane plane_;
    tracing::StructureCut cut_;

    // The same for the cut along the ray, and how the panel shows it.
    std::size_t rayTracer_ = kNone;
    int rayDetailBuilt_ = -1;
    glm::vec3 rayOrigin_{0.0f};
    glm::vec3 rayDirection_{0.0f};
    tracing::CutPlane rayPlane_;
    tracing::StructureCut rayCut_;
    std::optional<tracing::PlaneRect> rayScene_; // the scene box in the plane of the ray
    tracing::PlaneRect rayFit_;                  // what zoom 1 shows: the scene and the boxes of the walk
    float zoom_ = 1.0f;                          // 1: the scene fits
    glm::vec2 pan_{0.0f};                        // pixels
    std::pair<std::size_t, std::size_t> eventShown_{kNone, kNone}; // stage and event, to follow a new one
};

} // namespace thesis::app
