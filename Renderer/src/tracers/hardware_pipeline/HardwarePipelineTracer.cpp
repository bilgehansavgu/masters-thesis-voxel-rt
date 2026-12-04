// ============================================================================
// READING ORDER: 31 / 38  (Prev: trace_hardware.slang -> Next: pipeline_stages.slang)
// ============================================================================
// PURPOSE:
// One C++ plugin registering THREE closely-related thesis experiments using
// the Vulkan Ray Tracing Pipeline (`VK_KHR_ray_tracing_pipeline`, OptiX-style
// RayGen -> Intersection -> ClosestHit / Miss stages) and NVIDIA Shader
// Execution Reordering (`VK_NV_ray_tracing_invocation_reorder`, Ada/Blackwell
// hardware SER):
//
//   1. `hardware_pipeline`:
//      Same GPU BVH as `hardware`, but dispatched via `vkCmdTraceRaysKHR`
//      instead of inline compute `RayQuery`. Tests whether RT pipeline
//      hardware scheduling beats or trails inline `RayQuery` for voxel bricks.
//   2. `hardware_pipeline_reorder_hit` (SCIENTIFIC CONTROL):
//      Runs the brick intersection BEFORE calling `ReorderThread`, then groups
//      hitting vs. missing rays only right before `closestHit` decodes the
//      normal. Isolates SER's fixed call cost + post-hit gain alone!
//   3. `hardware_pipeline_reorder_box` (THE NOVEL SER EXPERIMENT):
//      Breaks the brick traversal OUT of the intersection shader!
//      - Pass 1 (RT core): finds ONLY the nearest brick AABB (`intersectBox`).
//      - SER (`ReorderThread` with coherence hint = `brickIndex`): physically
//        shuffles GPU threads across warps so rays hitting the SAME brick (or
//        nearby bricks) execute side-by-side in the same warp!
//      - Pass 2 (RayGen): runs the brick DDA test with higher memory/branch
//        coherence; if the brick turns out to be a miss (grazed air inside the
//        brick), steps `tMin` past `boxExit` and repeats!
//
// ALSO READ THE COMMENT ON `countsCycles()` (lines ~163-170):
// A textbook GPU architecture lesson — `TraceRay` is a Vulkan invocation-repack
// instruction, so a ray can migrate to a different SM with a different clock
// offset, making per-ray subgroup cycle deltas meaningless in RT pipelines!
// ============================================================================

// Hardware pipeline tracers: the GPU builds and walks the same BVH as the hardware tracer
// (tracing::BoxBvh), but the rays run in a ray tracing pipeline (vkCmdTraceRays) instead of a ray
// query inside a compute shader. This is the model of OptiX: the GPU calls an intersection
// shader for every box its walk reaches.
//
// Three tracers, one per question:
//   hardware_pipeline               pipeline instead of ray query, nothing else changed
//   hardware_pipeline_reorder_hit   + shader execution reordering after the hit (a control: the
//                                   brick tests run before the regrouping)
//   hardware_pipeline_reorder_box   the walk only finds boxes; rays are regrouped by box before
//                                   the brick test, which then runs in the ray generation shader
// The shaders say how each works: shaders/trace_pipeline*.slang.

#include "thesis/gpu/Context.h"
#include "thesis/tracers/hardware_pipeline/BoxOverlap.h"
#include "thesis/tracers/hardware_pipeline/HardwarePipelineShared.h"
#include "thesis/tracing/Bindings.h"
#include "thesis/tracing/BoxBvh.h"
#include "thesis/tracing/GridFrame.h"
#include "thesis/tracing/HiddenStructureDiagram.h"
#include "thesis/tracing/TracePipelines.h"
#include "thesis/tracing/Tracer.h"

#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace thesis::tracers {
namespace {

constexpr std::uint32_t kSceneBinding = THESIS_BINDING_HARDWARE_PIPELINE_SCENE;
static_assert(kSceneBinding >= THESIS_BINDING_TRACER_FIRST && kSceneBinding <= THESIS_BINDING_TRACER_LAST);

// Mirrors TraceParams in shaders/pipeline_stages.slang.
struct TraceParams {
    std::uint32_t rayCount;
    std::uint32_t pad0;
    std::uint32_t pad1;
    std::uint32_t pad2;
};

// What makes one of the three tracers: its name, its words, and the entry points of its pipeline.
// The one-line description for the registry is in registerHardwarePipelineTracers.
struct Variant {
    std::string name;
    tracing::TracerText text;
    std::string brickTest; // what the diagram calls a test of one primitive
    std::string shader;
    tracing::TraceEntryPoints entryPoints;
    bool reorders = false;           // needs shader execution reordering
    bool needsDisjointBoxes = false; // exact only when no two boxes overlap
};

Variant plainVariant()
{
    return {"hardware_pipeline",
            {"Hardware BVH, RT pipeline",
             "Walks the exact same GPU BVH on RT cores, but uses a multi-stage ray tracing pipeline "
             "(OptiX model): ray generation -> intersection shader (brick test) -> closest-hit (normal).\n"
             "Trade-off: compares full RT-pipeline scheduling against inline RayQuery, and enables SER."},
            "brick test in the intersection shader",
            "trace_pipeline",
            {"rayGeneration", "miss", "intersectBrick", "closestHit"}};
}

Variant reorderAfterHitVariant()
{
    return {"hardware_pipeline_reorder_hit",
            {"Hardware BVH, RT pipeline, SER by hit",
             "Scientific control for shader execution reordering (SER): BVH search and brick tests finish "
             "BEFORE threads are regrouped.\n"
             "Reorders hitting vs missing rays right before closest-hit decodes the normal, isolating "
             "how much regrouping helps post-hit work alone."},
            "brick test in the intersection shader",
            "trace_pipeline_reorder",
            {"reorderAfterHit", "miss", "intersectBrick", "closestHit"},
            true};
}

Variant reorderBeforeBrickTestVariant()
{
    return {"hardware_pipeline_reorder_box",
            {"Hardware BVH, RT pipeline, SER by box",
             "Uses RT cores only to find the nearest primitive box (brick box or leaf box) along each ray, regroups "
             "threads by box ID with shader execution reordering (SER) so rays in the same box share a warp, "
             "then runs the brick test side-by-side.\n"
             "On a miss inside the box, resumes tracing from where the ray exits that box.\n"
             "Requires disjoint (non-overlapping) primitive boxes, checked on load."},
            "brick test after regrouping by box",
            "trace_pipeline_reorder",
            {"reorderBeforeBrickTest", "miss", "intersectBox", ""},
            true,
            true};
}

class HardwarePipelineTracer final : public tracing::ITracer {
public:
    HardwarePipelineTracer(const tracing::TracerEnvironment& environment, Variant variant)
        : context_(environment.gpu),
          variant_(std::move(variant)),
          pipelines_(environment, variant_.shader, variant_.entryPoints,
                     {{kSceneBinding, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR}}, sizeof(TraceParams))
    {}

    std::string_view name() const override { return variant_.name; }
    tracing::TracerText text() const override { return variant_.text; }
    std::unique_ptr<tracing::IStructureDiagram> diagram(const tracing::DiagramInput& input) const override
    {
        return std::make_unique<tracing::HiddenStructureDiagram>(
            input, tracing::WalkText{"", variant_.brickTest, variant_.text.method});
    }

    tracing::PrepareReport prepare(const tracing::GpuScene& scene) override
    {
        if (!context_.rayTracingPipelines()) {
            throw tracing::UnsupportedScene("This GPU or driver has no ray tracing pipelines "
                                            "(VK_KHR_ray_tracing_pipeline).");
        }
        if (variant_.reorders && !context_.invocationReorder()) {
            throw tracing::UnsupportedScene(
                "This GPU or driver does not reorder rays (VK_NV_ray_tracing_invocation_reorder is missing, or "
                "the driver reports that it ignores the reorder calls).");
        }
        tracing::PrepareReport report;
        if (variant_.needsDisjointBoxes) {
            const auto start = std::chrono::steady_clock::now();
            const std::vector<core::Aabb> boxes = scene.downloadPrimitiveBounds(context_);
            tracing::GridFrame frame;
            try {
                frame = tracing::chooseGridFrame(boxes.size(), scene.bounds, scene.primitiveGrid);
            } catch (const std::length_error& reason) {
                throw tracing::UnsupportedScene(std::string("The check that no two boxes overlap needs a grid: ") +
                                                reason.what());
            }
            const std::optional<BoxOverlap> overlap = findBoxOverlap(boxes, frame);
            report.cpuMilliseconds =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (overlap) {
                throw tracing::UnsupportedScene(
                    std::format("Boxes {} and {} overlap. This tracer walks the boxes front to back one after the "
                                "other and is exact only when no two boxes overlap.",
                                overlap->first, overlap->second));
            }
        }
        bvh_ = tracing::BoxBvh::build(context_, scene);
        report.gpuMilliseconds = bvh_.gpuMilliseconds;
        report.memoryBytes = memoryBytes();
        report.shaderStatistics = pipelines_.prepare(scene);
        report.scratchBytes = bvh_.scratchBytes;
        return report;
    }

    void trace(VkCommandBuffer cmd, const tracing::RayBatch& batch) override { launch(cmd, batch, nullptr); }

    bool countsWork() const override { return true; }
    // The GPU does not report the nodes of its BVH.
    bool countsStructureSteps() const override { return false; }
    // WHY no cycles: they come from the clock of the subgroup (work.slang), read in ray generation
    // before TraceRay and in a later shader of the same ray. TraceRay is an invocation repack
    // instruction in Vulkan: after it the ray may run in another subgroup, on an SM whose clock
    // runs with another offset, and a constant offset does not show as a wrap. With reordering
    // this was measured on Lucy 2048 at 512 x 512: p99 near 2^32 (a difference below zero that
    // wrapped). Without reordering p99 was a sane 0.2 million cycles, but the specification
    // does not promise that, so no variant of a ray tracing pipeline reports cycles.
    bool countsCycles() const override { return false; }
    // WHY false: the driver decides which launch indices share a warp, and the reordering variants
    // regroup the threads during the trace.
    bool warpsFollowRayList() const override { return false; }

    void traceCounting(VkCommandBuffer cmd, const tracing::RayBatch& batch, const tracing::WorkOutput& work) override
    {
        launch(cmd, batch, &work);
    }

    std::uint64_t memoryBytes() const override { return bvh_.memoryBytes(); }

private:
    void launch(VkCommandBuffer cmd, const tracing::RayBatch& batch, const tracing::WorkOutput* work)
    {
        gpu::KernelResources own;
        own.accelerationStructure(kSceneBinding, bvh_.topLevel.handle());
        pipelines_.trace(cmd, batch, std::move(own), TraceParams{batch.count(), 0, 0, 0}, work);
    }

    const gpu::Context& context_;
    Variant variant_;
    tracing::TracePipelines pipelines_;
    tracing::BoxBvh bvh_;
};

tracing::TracerRegistry::Factory factoryOf(Variant (*variant)())
{
    return [variant](const tracing::TracerEnvironment& environment) {
        return std::make_unique<HardwarePipelineTracer>(environment, variant());
    };
}

} // namespace
} // namespace thesis::tracers

namespace thesis::plugins {

// WHY each name is a literal in registry.add: scripts/check_architecture.py reads the plugin
// names from these calls to keep them inside this folder.
void registerHardwarePipelineTracers(tracing::TracerRegistry& registry)
{
    registry.add("hardware_pipeline",
                 "Hardware pipeline: the RT cores walk the GPU's BVH; brick test in an intersection shader.",
                 tracers::factoryOf(tracers::plainVariant));
    registry.add("hardware_pipeline_reorder_hit",
                 "Hardware pipeline with shader execution reordering by hit, after the brick tests.",
                 tracers::factoryOf(tracers::reorderAfterHitVariant));
    registry.add("hardware_pipeline_reorder_box",
                 "Hardware pipeline: the BVH walk finds the first box, rays are regrouped by box, then the brick test.",
                 tracers::factoryOf(tracers::reorderBeforeBrickTestVariant));
}

} // namespace thesis::plugins
