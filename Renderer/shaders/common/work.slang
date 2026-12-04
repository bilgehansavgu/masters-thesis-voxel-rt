// ============================================================================
// READING ORDER: FILE 18 (Part 3: GPU Brick Traversal, Mipmaps & Work Counters)
// ============================================================================
// PURPOSE:
// Implements `WorkCounter`, the zero-overhead GPU telemetry & single-ray logging
// system shared by every tracer and primitive shader.
//
// THREE BIG GPU IDEAS IN THIS FILE:
// 1. Zero-Cost Compile-Time Stripping (`#ifdef THESIS_COUNT_WORK`):
//    Every tracer shader is compiled TWICE:
//      - Timed (`.spv`): `WorkCounter` is an EMPTY struct with empty `{}` methods.
//        The compiler eliminates 100% of counter instructions — zero benchmark bias!
//      - Counting (`.counting.spv`): Counts `structureSteps`, `primitiveTests`,
//        `mipmapCells`, `mipmapSkips`, `skippedLevels`, `cells`, `runs`, `hitCell`,
//        `cycles`, AND logs every step of ONE picked ray into `gRayLog` (slot 16).
// 2. Multi-Stage RT Pipeline Coherence (`globallycoherent` + `resume()`):
//    In a compute shader (`software_*`, `hardware`), a ray starts and finishes in
//    ONE shader invocation (`start` -> `store`). In a ray tracing pipeline
//    (`hardware_pipeline*`), one ray bounces across RayGen -> Intersection ->
//    ClosestHit/Miss stages — possibly moving across GPU Streaming Multiprocessors
//    (SMs) under Shader Execution Reordering! Declaring `gRayWork` and `gRayLog`
//    `globallycoherent` bypasses per-SM L1 caches so `resume(rayIndex)` in the next
//    stage always sees fresh counts and log entries from the previous stage!
// 3. Per-Warp GPU Clock Cycles (`clock2x32ARB().x`):
//    Reads the SM's hardware cycle counter (`VK_KHR_shader_clock`, subgroup scope)
//    at `start()` and subtracts it at `store()`. Because warp threads run in lockstep,
//    a ray that finishes early waits for the slowest ray in its warp — so `cycles`
//    visualizes true warp-level execution cost! (Invalid in RT pipelines where a ray
//    can migrate between SMs with different clock counters, see `ITracer::countsCycles()`.)
// ============================================================================

import types;
#include "thesis/shared/Bindings.h"
#include "thesis/shared/RayLog.h"

#ifdef THESIS_COUNT_WORK

// WHY globallycoherent: a ray tracing pipeline runs one ray in several shaders, and the count and
// the log pass from one to the next through these buffers (store, then resume). The GPU may run
// the next shader on another multiprocessor (shader execution reordering moves rays on purpose).
// Without coherent access that shader may read an old copy from its own cache: the count starts
// again from an old value and the log overwrites its own steps. Coherent access reads and writes
// past the multiprocessor's cache. Only the counting variant has these buffers, so timed shaders
// are unchanged. TestBrickTracing ("the ray log stays whole ...") fails without it.
[[vk::binding(THESIS_BINDING_RAY_WORK, 0)]]
globallycoherent RWStructuredBuffer<RayWork> gRayWork;

// Entry 0: the header. Entries 1 .. THESIS_RAY_LOG_CAPACITY: the steps of the chosen ray.
[[vk::binding(THESIS_BINDING_RAY_LOG, 0)]]
globallycoherent RWStructuredBuffer<RayLogEntry> gRayLog;

public struct WorkCounter
{
    RayWork work;
    bool logging; // this is the ray that the log is for
    uint logged;  // steps written
    uint lost;    // steps that did not fit

    public static WorkCounter start(uint rayIndex)
    {
        WorkCounter counter;
        counter.work.primitiveTests = 0;
        counter.work.cells = 0;
        counter.work.runs = 0;
        counter.work.hitCell = 0;
        counter.work.structureSteps = 0;
        counter.work.mipmapCells = 0;
        counter.work.mipmapSkips = 0;
        counter.work.skippedLevels = 0;
        counter.work.cycles = 0;
        counter.work.clockStart = clock2x32ARB().x;
        counter.logging = gRayLog[0].kind == rayIndex;
        counter.logged = 0;
        counter.lost = 0;
        return counter;
    }

    // Continues the count that an earlier shader of the same ray stored. A ray tracing pipeline
    // runs one ray in several shaders (ray generation, intersection, closest hit), one after
    // the other, so the count passes through the work list between them (by ray index: the
    // shaders of one ray need not run in the same subgroup).
    public static WorkCounter resume(uint rayIndex)
    {
        WorkCounter counter;
        counter.work = gRayWork[rayIndex];
        counter.logging = gRayLog[0].kind == rayIndex;
        counter.logged = counter.logging ? gRayLog[0].a : 0;
        counter.lost = counter.logging ? gRayLog[0].b : 0;
        return counter;
    }

    [mutating] void log(uint kind, uint a, uint b, uint c, uint d, uint e, uint f, float t)
    {
        if (!logging)
            return;
        if (logged >= THESIS_RAY_LOG_CAPACITY)
        {
            lost += 1;
            return;
        }
        logged += 1;
        RayLogEntry entry;
        entry.kind = kind;
        entry.a = a;
        entry.b = b;
        entry.c = c;
        entry.d = d;
        entry.e = e;
        entry.f = f;
        entry.t = t;
        gRayLog[logged] = entry;
    }

    // A cell or node of the tracer's own search structure. a to d: what the tracer says (its shader
    // and ITracer::describeStructureStep). t: where the step begins along the ray, a distance
    // whose point lies in the cell or node; kNever if the ray does not enter its box.
    [mutating] public void structureStep(uint a, uint b, uint c, uint d, float t)
    {
        work.structureSteps += 1;
        log(THESIS_LOG_STRUCTURE_STEP, a, b, c, d, 0, 0, t < kNever ? t : THESIS_LOG_NEVER);
    }

    [mutating] public void primitiveTest(uint primitive)
    {
        work.primitiveTests += 1;
        log(THESIS_LOG_PRIMITIVE, primitive, 0, 0, 0, 0, 0, 0.0);
    }

    [mutating] public void closerHit(uint primitive, float t)
    {
        log(THESIS_LOG_CLOSER_HIT, primitive, 0, 0, 0, 0, 0, t);
    }

    [mutating] public void result(Hit hit)
    {
        log(THESIS_LOG_RESULT, hit.primitive, hit.face, hit.attributes, 0, 0, 0, hit.t);
    }

    // A cell of the min/max mipmap: the square of 2^level x 2^level cells from `first`, with its
    // lowest and highest filled voxel. `skipped`: the ray passes by, the walk skips the square.
    [mutating] public void mipmapCell(uint level, uint2 first, uint lowest, uint highest, bool skipped, float t)
    {
        work.mipmapCells += 1;
        if (skipped)
        {
            work.mipmapSkips += 1;
            work.skippedLevels |= 1u << level;
        }
        log(THESIS_LOG_MIPMAP, level, first.x, first.y, lowest, highest, skipped ? 1 : 0, t);
    }

    // A cell of the primary grid of a brick. For a height cell, `bottom` and `top` give its voxel.
    [mutating] public void cell(uint2 position, uint kind, uint bottom, uint top, float t)
    {
        work.cells += 1;
        log(THESIS_LOG_CELL, position.x, position.y, kind, bottom, top, 0, t);
    }

    [mutating] public void run(uint first, uint length, bool met, float t)
    {
        work.runs += 1;
        log(THESIS_LOG_RUN, first, length, met ? 1 : 0, 0, 0, 0, t);
    }

    [mutating] public void voxelHit(uint2 position, uint height, uint face, float t)
    {
        log(THESIS_LOG_VOXEL_HIT, position.x, position.y, height, face, 0, 0, t);
    }

    [mutating] public void hitCell(uint kind) { work.hitCell = kind; }

    // WHY the clock of the subgroup (the SM's cycle counter) and not the device clock: it counts
    // cycles, fine enough for one ray, where the device clock ticks too coarsely. The low 32 bits
    // wrap after seconds; the unsigned difference stays right across one wrap. The SM clocks
    // differ, so the difference is valid only if the ray's start and its store ran in the same
    // subgroup. A ray tracing pipeline does not promise that across TraceRay (Vulkan may repack
    // the invocations there), so its tracers report no cycles: ITracer::countsCycles says so.
    [mutating] public void store(uint rayIndex)
    {
        work.cycles = clock2x32ARB().x - work.clockStart;
        gRayWork[rayIndex] = work;
        if (logging)
        {
            gRayLog[0].a = logged;
            gRayLog[0].b = lost;
        }
    }
};

#else

public struct WorkCounter
{
    public static WorkCounter start(uint rayIndex)
    {
        WorkCounter counter;
        return counter;
    }

    public static WorkCounter resume(uint rayIndex)
    {
        WorkCounter counter;
        return counter;
    }

    [mutating] public void structureStep(uint a, uint b, uint c, uint d, float t) {}
    [mutating] public void primitiveTest(uint primitive) {}
    [mutating] public void closerHit(uint primitive, float t) {}
    [mutating] public void result(Hit hit) {}
    [mutating] public void mipmapCell(uint level, uint2 first, uint lowest, uint highest, bool skipped, float t) {}
    [mutating] public void cell(uint2 position, uint kind, uint bottom, uint top, float t) {}
    [mutating] public void run(uint first, uint length, bool met, float t) {}
    [mutating] public void voxelHit(uint2 position, uint height, uint face, float t) {}
    [mutating] public void hitCell(uint kind) {}

    [mutating] public void store(uint rayIndex) {}
};

#endif
