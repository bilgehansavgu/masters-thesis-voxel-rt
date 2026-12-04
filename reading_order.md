# Thesis Renderer — Core Reading Order (`1 / 38` to `38 / 38`)

> Branch: `thesis-explanation`
> Before starting: skim [ARCHITECTURE.md](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/ARCHITECTURE.md) (2 min) for the module map.

## Session 1 — GPU Types, Ray Ordering, Normals & Voxelization (5 files, 447 LOC)
- [ ] **1 / 38** — [types.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/types.slang) (63 LOC) — `Ray`, `Hit`, `Aabb`, and `RayWork` structs
- [ ] **2 / 38** — [RayOrder.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shared/include/thesis/shared/RayOrder.h) (17 LOC) — Row-major vs. 8x4 tiled ray indexing (`THESIS_RAY_INDEX`)
- [ ] **3 / 38** — [OctNormal.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/voxel/OctNormal.cpp) (46 LOC) — 16-bit octahedral normal quantization (CPU encode)
- [ ] **4 / 38** — [normals.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/normals.slang) (10 LOC) — Branchless GPU octahedral `decodeNormal`
- [ ] **5 / 38** — [Voxelizer.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/voxel/Voxelizer.cpp) (311 LOC) — Sampled vs. conservative triangle-box voxelization *(skim boilerplate, focus on top banner + voxelization loops)*

## Session 2 — Voxel Brick Encodings on CPU (7 files, 1,212 LOC)
- [ ] **6 / 38** — [Encoding.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encoding/include/thesis/encoding/Encoding.h) (80 LOC) — `IEncoding` plugin interface, leaf boxes & skipping twins
- [ ] **7 / 38** — [Brick2012.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shared/include/thesis/shared/Brick2012.h) (36 LOC) — Bit masks, cell tags & mipmap constants for Reichl et al. (2012)
- [ ] **8 / 38** — [ColumnBrick.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/brick2012/ColumnBrick.cpp) (215 LOC) — Extracting vertical RLE runs & height-field cells per column
- [ ] **9 / 38** — [BrickBuffers.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/brick2012/include/thesis/brick2012/BrickBuffers.h) (23 LOC) — GPU buffer structs (`BrickHeader`, `RunEntry`, `LeafBox`)
- [ ] **10 / 38** — [Brick2012Encoding.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/brick2012/Brick2012Encoding.cpp) (594 LOC) — Packing `inline`, `split`, `_mip` (min/max mipmaps) & leaf boxes
- [ ] **11 / 38** — [BitmaskBuffers.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/bitmask/include/thesis/bitmask/BitmaskBuffers.h) (21 LOC) — 64-bit occupancy + normal buffer layout
- [ ] **12 / 38** — [BitmaskEncoding.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/bitmask/BitmaskEncoding.cpp) (243 LOC) — `bitmask` encoding plugin & occupancy packing

## Session 3 — GPU Work Counters, AABBs & Brick DDA Shaders (8 files, 870 LOC)
- [ ] **13 / 38** — [work.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/work.slang) (141 LOC) — Zero-overhead compile-time counters (`THESIS_COUNT_WORK`) & subgroup clock cycles
- [ ] **14 / 38** — [aabb.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/aabb.slang) (79 LOC) — Slab ray-AABB intersection (`clipRayToBox`, `boxEntry`, `safeInverse`)
- [ ] **15 / 38** — [closest.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/closest.slang) (68 LOC) — Shared hit tracker & deferred normal decoding (`ClosestHit`)
- [ ] **16 / 38** — [brick2012.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012.slang) (316 LOC) — 2D/3D DDA column walk & RLE run intersection inside a brick
- [ ] **17 / 38** — [brick2012_inline.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012_inline.slang) (21 LOC) — Inline cell-word unpacking (single-run fast path)
- [ ] **18 / 38** — [brick2012_split.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012_split.slang) (32 LOC) — Split metadata/payload buffer unpacking
- [ ] **19 / 38** — [brick2012_mipmap.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012_mipmap.slang) (20 LOC) — Hierarchical min/max height mipmap empty-space skipping
- [ ] **20 / 38** — [bitmask/primitive.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/primitives/bitmask/primitive.slang) (193 LOC) — 3D DDA over 64-bit occupancy bitmask bricks

## Session 4 — Tracer Socket, Baseline & Software Acceleration Structures (8 files, 691 LOC)
- [ ] **21 / 38** — [Tracer.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/Tracer.h) (71 LOC) — `ITracer` plugin interface & capability flags
- [ ] **22 / 38** — [trace_null.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/null/shaders/trace_null.slang) (22 LOC) — `null` memory-traffic floor baseline
- [ ] **23 / 38** — [UniformGrid.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_grid/UniformGrid.cpp) (47 LOC) — Two-pass counting-sort CSR uniform grid build
- [ ] **24 / 38** — [trace_software_grid.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_grid/shaders/trace_software_grid.slang) (73 LOC) — Outer-level 3D DDA uniform grid traversal
- [ ] **25 / 38** — [Octree.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_octree/Octree.cpp) (128 LOC) — 3D Morton-code sorted sparse octree build
- [ ] **26 / 38** — [trace_software_octree.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_octree/shaders/trace_software_octree.slang) (105 LOC) — Register-stack octree walk + `firstbithigh` XOR LCA jump
- [ ] **27 / 38** — [Bvh.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_bvh/Bvh.cpp) (146 LOC) — Top-down 16-bin Surface Area Heuristic (SAH) binary BVH build
- [ ] **28 / 38** — [trace_software_bvh.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_bvh/shaders/trace_software_bvh.slang) (99 LOC) — Near-child-first ordered stack BVH traversal + pop culling

## Session 5 — Hardware Ray Tracing & Shader Execution Reordering (6 files, 415 LOC)
- [ ] **29 / 38** — [BoxBvh.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/BoxBvh.h) (18 LOC) — GPU BLAS + TLAS over procedural primitive AABBs
- [ ] **30 / 38** — [trace_hardware.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware/shaders/trace_hardware.slang) (42 LOC) — Inline `RayQuery` compute loop + `CommitProceduralPrimitiveHit`
- [ ] **31 / 38** — [HardwarePipelineTracer.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/HardwarePipelineTracer.cpp) (173 LOC) — All 3 RT pipeline / SER variants & why RT pipelines don't report cycles
- [ ] **32 / 38** — [pipeline_stages.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/shaders/pipeline_stages.slang) (89 LOC) — Shared `Payload`, `testBrick`, `testBox` & `finishHit` stages
- [ ] **33 / 38** — [trace_pipeline.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/shaders/trace_pipeline.slang) (28 LOC) — Plain multi-stage `TraceRay` RT pipeline
- [ ] **34 / 38** — [trace_pipeline_reorder.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/shaders/trace_pipeline_reorder.slang) (65 LOC) — NVIDIA SER `HitObject` + `ReorderThread` (`reorder_hit` control vs. `reorder_box` brick regrouping)

## Session 6 — Frame Pipeline, Work Heatmaps & Benchmark Methodology (4 files, 748 LOC)
- [ ] **35 / 38** — [camera_rays.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/workloads/shaders/camera_rays.slang) (31 LOC) — Primary pinhole ray generation in Row or Tiled order
- [ ] **36 / 38** — [shade_work.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/resolve/shaders/shade_work.slang) (108 LOC) — Work heatmaps (Viridis linear/log2, Reichl Fig. 7 cell kinds, mip skips, warp-max divergence)
- [ ] **37 / 38** — [FramePipeline.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/app/FramePipeline.cpp) (90 LOC) — 3-stage pipeline (`CameraRays` -> `ITracer` -> `HitShading`), barriers & lazy counting pass
- [ ] **38 / 38** — [Benchmark.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/app/Benchmark.cpp) (519 LOC) — Settled warm-up (`warmUp`), un-timed counting (`measureRayWork`), median-of-medians & fixed-view A/B verification (`compareView`) *(skim JSON formatting lines)*