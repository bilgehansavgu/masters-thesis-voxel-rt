// ============================================================================
// READING ORDER: 24 / 38  (Prev: UniformGrid.cpp -> Next: Octree.cpp)
// ============================================================================
// PURPOSE:
// GPU compute shader implementing 3D DDA (Amanatides & Woo, 1987: "A Fast
// Voxel Traversal Algorithm for Ray Tracing") across the uniform grid.
//
// HOW 3D DDA WORKS (INTUITION):
// Think of the 3D grid as three orthogonal stacks of parallel planes (X, Y, Z)
// spaced by `cellSize`. As the ray advances from `tEnter` to `tExit`:
//   - `tNext.x / y / z` tracks the ray parameter `t` where the ray will next
//     cross an X, Y, or Z cell boundary.
//   - `tDelta.x / y / z = abs(cellSize / dir)` is the constant `t` increment
//     between consecutive planes along each axis.
//   - At each iteration we test every primitive listed in the current `cell`.
//   - Then we advance by 1 cell along whichever axis has the SMALLEST `tNext`
//     (that is the plane the ray hits first!), adding `tDelta[axis]` to
//     `tNext[axis]`.
//
// SUBTLE EARLY-EXIT RULE (`if (closest.t <= tLeave)`):
// Why can we NOT break immediately on the very first primitive hit?
// If a primitive's AABB spans multiple cells (or if a brick sits slightly
// beyond the cell face due to floating-point rounding), a hit found while
// testing `cell` might lie at `t > tLeave` — in which case an untested
// primitive in the NEXT cell might still be closer! Stopping only once
// `closest.t <= tLeave` guarantees we never miss a closer hit in a later cell.
//
// COMPARE THIS TO `brick2012.slang` (#16):
// The exact same 3D DDA algorithm is used at TWO scales in this thesis:
//   - Outer level (here): stepping across macro cells (bricks) in the scene.
//   - Inner level (`brick2012.slang`): stepping across 8x8x8 micro voxels
//     inside a single brick!
// ============================================================================

// Grid tracer: our own search structure, a uniform grid, walked in a compute shader.
//
// A uniform grid is a 3D array of equal cells over the scene. Each cell lists the primitives
// that belong to it (built in UniformGrid.cpp). The ray walks the cells front to back with a
// 3D DDA and tests the primitives of each cell. A hit inside the current cell is the closest
// hit, because every later cell is farther away.
//
// Compiled once per primitive kind; `primitive` resolves to shaders/primitives/<kind>/.

import types;
import aabb;
import closest;
#include "thesis/shared/Bindings.h"
#include "thesis/shared/RayLog.h"
#include "thesis/tracers/software_grid/GridShared.h"

struct TraceParams
{
    float3 gridOrigin; // corner of cell (0, 0, 0)
    uint   rayCount;
    float3 cellSize;
    uint   pad0;
    uint3  gridSize;   // cells along each axis
    uint   pad1;
};

[[vk::push_constant]] ConstantBuffer<TraceParams> gParams;

[[vk::binding(THESIS_BINDING_RAYS, 0)]] StructuredBuffer<Ray> gRays;
[[vk::binding(THESIS_BINDING_HITS, 0)]] RWStructuredBuffer<Hit> gHits;
// One entry for each cell and one more: the list of cell c is gGridItems[gGridCells[c] .. gGridCells[c + 1]).
[[vk::binding(THESIS_BINDING_GRID_CELLS, 0)]] StructuredBuffer<uint> gGridCells;
// Primitive indices.
[[vk::binding(THESIS_BINDING_GRID_ITEMS, 0)]] StructuredBuffer<uint> gGridItems;

[shader("compute")]
[numthreads(64, 1, 1)]
void main(uint3 threadId : SV_DispatchThreadID)
{
    uint rayIndex = threadId.x;
    if (rayIndex >= gParams.rayCount)
        return;

    Ray ray = gRays[rayIndex];
    ClosestHit closest = ClosestHit.none(ray, rayIndex);

    float tEnter;
    float tExit;
    const float3 gridHi = gParams.gridOrigin + gParams.cellSize * float3(gParams.gridSize);
    if (clipRayToBox(ray, gParams.gridOrigin, gridHi, tEnter, tExit))
    {
        // Set up the walk (Amanatides and Woo 1987).
        const int3 last = int3(gParams.gridSize) - 1;
        const float3 start = (ray.origin + tEnter * ray.direction - gParams.gridOrigin) / gParams.cellSize;
        int3 cell = clamp(int3(floor(start)), int3(0, 0, 0), last);
        int3 step = int3(0, 0, 0);
        float3 tNext = float3(kNever, kNever, kNever);  // where the ray leaves the current cell along each axis
        float3 tDelta = float3(kNever, kNever, kNever); // distance between two cell borders along each axis
        for (uint axis = 0; axis < 3; ++axis)
        {
            if (ray.direction[axis] == 0.0)
                continue;
            step[axis] = ray.direction[axis] > 0.0 ? 1 : -1;
            tDelta[axis] = abs(gParams.cellSize[axis] / ray.direction[axis]);
            const float border =
                gParams.gridOrigin[axis] + float(cell[axis] + (ray.direction[axis] > 0.0 ? 1 : 0)) * gParams.cellSize[axis];
            tNext[axis] = (border - ray.origin[axis]) / ray.direction[axis];
        }

        const uint maxCells = gParams.gridSize.x + gParams.gridSize.y + gParams.gridSize.z;
        float tCell = tEnter; // where the ray enters the current cell
        for (uint visited = 0; visited < maxCells; ++visited)
        {
            // Ray log structure step: a, b, c = the cell (x, y, z) (GridTracer::describeStructureStep).
            closest.work.structureStep(uint(cell.x), uint(cell.y), uint(cell.z), 0, tCell);
            const uint index = uint(cell.x) + gParams.gridSize.x * (uint(cell.y) + gParams.gridSize.y * uint(cell.z));
            const uint end = gGridCells[index + 1];
            for (uint item = gGridCells[index]; item < end; ++item)
                closest.test(ray, gGridItems[item]);

            // A primitive can reach into later cells, and so can its hit. The search is over
            // when the closest hit lies inside the cells visited so far.
            const float tLeave = min(min(tNext.x, tNext.y), tNext.z);
            if (closest.t <= tLeave || tLeave >= tExit)
                break;

            const uint axis = tNext.x <= tNext.y ? (tNext.x <= tNext.z ? 0 : 2) : (tNext.y <= tNext.z ? 1 : 2);
            cell[axis] += step[axis];
            if (cell[axis] < 0 || cell[axis] > last[axis])
                break;
            tNext[axis] += tDelta[axis];
            tCell = tLeave;
        }
    }

    gHits[rayIndex] = closest.finish();
    closest.work.store(rayIndex);
}
