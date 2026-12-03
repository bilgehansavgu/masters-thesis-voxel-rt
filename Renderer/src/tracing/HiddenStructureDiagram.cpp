#include "thesis/tracing/HiddenStructureDiagram.h"

#include <cctype>
#include <format>
#include <string>
#include <utility>

namespace thesis::tracing {

HiddenStructureDiagram::HiddenStructureDiagram(const DiagramInput& input, WalkText walkText)
    : boxes_(input.primitiveBounds.begin(), input.primitiveBounds.end()),
      words_(primitiveWords(input.shape)),
      walkText_(std::move(walkText))
{}

StructureCut HiddenStructureDiagram::cut(const CutPlane& plane, int /*detail*/) const
{
    StructureCut cut;
    for (const core::Aabb& box : boxes_) {
        if (const auto rect = plane.cut(box))
            cut.rects.push_back({rect->lo, rect->hi, CutRect::Kind::Full});
    }
    // A brick and a plain box are named with "box" added; a leaf box already is one.
    const PrimitiveWords boxes =
        words_.one.ends_with("box") ? words_ : PrimitiveWords{words_.one + " box", words_.one + " boxes"};
    cut.text = std::format("The {} {} that cross this cut. The program gives the GPU only these boxes. "
                           "The GPU builds its own tree from them and does not show that tree.",
                           cut.rects.size(), boxes.many);
    std::string legend = boxes.one + " given to the GPU";
    legend[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(legend[0])));
    cut.legend = {{CutRect::Kind::Full, std::move(legend)}};
    return cut;
}

std::optional<WalkStep> HiddenStructureDiagram::walkStep(std::span<const core::RayLogEntry> /*steps*/,
                                                         std::size_t /*i*/)
{
    return std::nullopt;
}

} // namespace thesis::tracing
