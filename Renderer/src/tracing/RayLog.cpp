#include "thesis/tracing/RayLog.h"

namespace thesis::tracing {

core::RayWork countWork(const RayLog& log)
{
    core::RayWork work{};
    for (const core::RayLogEntry& step : log.steps) {
        switch (step.kind) {
        case THESIS_LOG_STRUCTURE_STEP:
            ++work.structureSteps;
            break;
        case THESIS_LOG_PRIMITIVE:
            ++work.primitiveTests;
            break;
        case THESIS_LOG_MIPMAP:
            ++work.mipmapCells;
            if (step.f == 1) {
                ++work.mipmapSkips;
                work.skippedLevels |= 1u << step.a;
            }
            break;
        case THESIS_LOG_CELL:
            ++work.cells;
            break;
        case THESIS_LOG_RUN:
            ++work.runs;
            break;
        default:
            break;
        }
    }
    return work;
}

std::optional<float> structureStepDistance(const core::RayLogEntry& step)
{
    // The shader writes THESIS_LOG_NEVER as a float: compare with the same float.
    if (step.t >= static_cast<float>(THESIS_LOG_NEVER))
        return std::nullopt;
    return step.t;
}

} // namespace thesis::tracing
