# Thesis Renderer — Complete Reading Order (`38` Core + `15` Bridge Files)

> Branch: `thesis-explanation`
> Before starting: skim [ARCHITECTURE.md](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/ARCHITECTURE.md) (2 min) for the module map.
>
> **How to read this list:** Numbered items (**1 / 38** .. **38 / 38**) match the `READING ORDER` banners inside `Renderer/`. **`Bridge`** items are short data-contract and glue headers (marked `OPTIONAL REFERENCE` in source banners) inserted right where you need them so no concept is left unexplained.

## Mental Model Cheat Sheet (Read Once Before Session 1)
- **Primitive vs. `PrimitiveHit` vs. `Hit`:**
  - A **Primitive** is a scene object (one voxel brick, one sub-brick leaf, or one solid box). There is no `struct Primitive` — primitive `#i` is split across three places sharing index `i`: its bounding box (`Scene::primitiveBounds[i]` / `gPrimitiveBounds[i]`), its encoding-specific GPU data (`Scene::primitiveData` at bindings `9..15`), and its shader behavior (`shaders/primitives/<kind>/primitive.slang`).
  - A **`PrimitiveHit`** is a temporary, **GPU-register-only** hit report (`t`, `face`, `detail`) returned by `intersectPrimitive()`. It has no CPU mirror and defers normal decoding until traversal ends.
  - A **`Hit`** is the final 16-byte result written **once** per ray to GPU VRAM by `ClosestHit::finish()` after calling `primitiveAttributes()` on the single winning hit.
- **CPU Mirror (`std430`):** GPU storage buffers are raw bytes with no type metadata. `types.slang` (GPU) and `GpuTypes.h` (CPU) define matching layouts verified automatically by `tests/TestShaderLayouts.cpp`.
- **Descriptor Set 0 Ports (`Bindings.h`):** `0`=`gRays`, `1`=`gHits`, `2..6`=tracer's own structure, `7`=`gRayWork`, `8`=`gPrimitiveBounds`, `9..15`=primitive kind's own buffers, `16`=`gRayLog`.
- **Timed vs. Counting:** Benchmarks run timed shaders (`WorkCounter` compiles to nothing). Counting shaders (`.counting.spv`) write `RayWork` and `RayLogEntry` for diagnosis only and are never timed.

---

## Session 1 — GPU Types, Data Contracts, Normals & Voxelization (5 core + 5 bridge, 634 LOC)
- [ ] **1 / 38** — [types.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/types.slang) (63 LOC) — `Ray`, `Hit`, `Aabb`, `PrimitiveHit`, `RayWork`, and `RayLogEntry` GPU structs
- [ ] **Bridge** — [GpuTypes.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/core/include/thesis/core/GpuTypes.h) (54 LOC) — CPU C++ mirror of `types.slang` + `static_assert` `std430` layout guards (and why `PrimitiveHit` has no mirror)
- [ ] **Bridge** — [Bindings.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shared/include/thesis/shared/Bindings.h) (15 LOC) — Descriptor Set 0 binding map (`0..16`) wiring rays, hits, tracers, bounds, and primitive buffers
- [ ] **Bridge** — [Hit.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shared/include/thesis/shared/Hit.h) (9 LOC) — Bit layout of `Hit.attributes` (16-bit normal + `THESIS_HIT_HAS_NORMAL`) & `RayWork.hitCell` (Reichl Fig. 7)
- [ ] **Bridge** — [Scene.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/core/include/thesis/core/Scene.h) (39 LOC) — **How a primitive is represented on CPU**: `core::Scene` (`primitiveKind` + `primitiveBounds` + opaque `primitiveData` + `primitiveGrid`)
- [ ] **2 / 38** — [RayOrder.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shared/include/thesis/shared/RayOrder.h) (17 LOC) — Row-major vs. 8x4 tiled warp-coherent ray indexing (`THESIS_RAY_INDEX`)
- [ ] **3 / 38** — [OctNormal.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/voxel/OctNormal.cpp) (46 LOC) — 16-bit octahedral normal quantization (CPU encode)
- [ ] **4 / 38** — [normals.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/normals.slang) (10 LOC) — Branchless GPU octahedral `decodeNormal`
- [ ] **Bridge** — [VoxelModel.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/voxel/include/thesis/voxel/VoxelModel.h) (70 LOC) — Canonical sparse `N×N×N` `VoxelBrick` model (64-bit occupancy + packed normals) between voxelizer & encodings
- [ ] **5 / 38** — [Voxelizer.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/voxel/Voxelizer.cpp) (311 LOC) — Sampled vs. conservative triangle-box voxelization *(skim boilerplate, focus on top banner + voxelization loops)*

## Session 2 — Voxel Brick Encodings on CPU (`VoxelModel` → `core::Scene`, 7 core, 1,212 LOC)
- [ ] **6 / 38** — [Encoding.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encoding/include/thesis/encoding/Encoding.h) (80 LOC) — `IEncoding` plugin interface (`VoxelModel` → `core::Scene`), leaf boxes & skipping twins
- [ ] **7 / 38** — [Brick2012.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shared/include/thesis/shared/Brick2012.h) (36 LOC) — Bit masks, cell tags & mipmap constants for Reichl et al. (2012)
- [ ] **8 / 38** — [ColumnBrick.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/brick2012/ColumnBrick.cpp) (215 LOC) — Extracting vertical RLE runs & height-field cells per column
- [ ] **9 / 38** — [BrickBuffers.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/brick2012/include/thesis/brick2012/BrickBuffers.h) (23 LOC) — CPU mirrors of `BrickModelHeader` (48 B) and per-primitive `BrickRecord` (16 B)
- [ ] **10 / 38** — [Brick2012Encoding.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/brick2012/Brick2012Encoding.cpp) (594 LOC) — Packing `inline`, `split`, `_mip` (min/max mipmaps) & sub-brick leaf boxes
- [ ] **11 / 38** — [BitmaskBuffers.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/bitmask/include/thesis/bitmask/BitmaskBuffers.h) (21 LOC) — CPU mirrors of `BitmaskModelHeader` (48 B) and per-primitive `BitmaskBrickRecord` (8 B)
- [ ] **12 / 38** — [BitmaskEncoding.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/encodings/bitmask/BitmaskEncoding.cpp) (243 LOC) — `bitmask` encoding plugin & column occupancy packing

## Session 3 — GPU Work Counters, AABBs & Primitive Shaders (8 core + 3 bridge, 904 LOC)
- [ ] **Bridge** — [RayLog.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shared/include/thesis/shared/RayLog.h) (17 LOC) — Binary event codes (`THESIS_LOG_*`) recorded into `RayLogEntry[]` for the Ray Inspector
- [ ] **13 / 38** — [work.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/work.slang) (141 LOC) — Zero-overhead compile-time counters (`THESIS_COUNT_WORK`), ray logging & subgroup clock cycles
- [ ] **Bridge** — [bounds.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/bounds.slang) (4 LOC) — Shared `gPrimitiveBounds` (`Aabb[]` at binding 8) read by every primitive kind
- [ ] **14 / 38** — [aabb.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/aabb.slang) (79 LOC) — Slab ray-AABB intersection (`intersectAabb`, `clipRayToBox`, `safeInverse`, `boxEntry`)
- [ ] **Bridge** — [box/primitive.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/primitives/box/primitive.slang) (13 LOC) — **Simplest primitive kind**: see the entire 2-function `import primitive;` contract (`intersectPrimitive` + `primitiveAttributes`) in 10 lines
- [ ] **15 / 38** — [closest.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/closest.slang) (68 LOC) — Shared hit tracker (`ClosestHit`), ray shortening (`shortened.tMax = t`) & deferred normal decoding (`finish()`)
- [ ] **16 / 38** — [brick2012.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012.slang) (316 LOC) — 2D column DDA, watertight height-interval test, RLE runs & hierarchical mipmap skipping inside a brick
- [ ] **17 / 38** — [brick2012_inline.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012_inline.slang) (21 LOC) — `InlineLayout`: 32-bit cell words with inline `HEIGHT` normals
- [ ] **18 / 38** — [brick2012_split.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012_split.slang) (32 LOC) — `SplitLayout`: 16-bit cell words + separate `gBrickAttributes` read only once in `finish()`
- [ ] **19 / 38** — [brick2012_mipmap.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/common/brick2012_mipmap.slang) (20 LOC) — `StoredMipmap`: hierarchical min/max height mipmap reads (plus sub-brick leaf-box index trick)
- [ ] **20 / 38** — [bitmask/primitive.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/shaders/primitives/bitmask/primitive.slang) (193 LOC) — 2D column DDA over `N`-bit (`8/16/32`) occupancy bitmasks using bitwise AND + `firstbitlow`/`firstbithigh`

## Session 4 — Tracer Socket, Baseline & Software Acceleration Structures (8 core + 4 bridge, 826 LOC)
- [ ] **Bridge** — [RayBatch.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/RayBatch.h) (28 LOC) — Flat GPU `rays` (`Ray[]`) and `hits` (`Hit[]`) buffers crossing the tracer socket every frame
- [ ] **Bridge** — [GpuScene.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/GpuScene.h) (32 LOC) — Uploads `core::Scene` once to VRAM and binds `primitiveBounds` + opaque `primitiveData` for any tracer
- [ ] **21 / 38** — [Tracer.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/Tracer.h) (71 LOC) — `ITracer` plugin interface (`prepare(GpuScene)`, `trace(RayBatch)`) & capability flags
- [ ] **Bridge** — [TraceKernels.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/TraceKernels.h) (37 LOC) — Shared compute-shader launcher loading `<shader>.<kind>.spv` (timed) & `.counting.spv` (lazy counting)
- [ ] **22 / 38** — [trace_null.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/null/shaders/trace_null.slang) (22 LOC) — `null` memory-traffic floor baseline
- [ ] **Bridge** — [GridFrame.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/GridFrame.h) (38 LOC) — Shared 3D regular grid framing (`chooseGridFrame`, `oneCellEach`) used by both grid & octree tracers
- [ ] **23 / 38** — [UniformGrid.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_grid/UniformGrid.cpp) (47 LOC) — Two-pass counting-sort CSR uniform grid build
- [ ] **24 / 38** — [trace_software_grid.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_grid/shaders/trace_software_grid.slang) (73 LOC) — Outer-level 3D DDA uniform grid traversal
- [ ] **25 / 38** — [Octree.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_octree/Octree.cpp) (128 LOC) — 3D Morton-code sorted sparse octree build
- [ ] **26 / 38** — [trace_software_octree.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_octree/shaders/trace_software_octree.slang) (105 LOC) — Register-stack octree walk + `firstbithigh` XOR LCA jump
- [ ] **27 / 38** — [Bvh.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_bvh/Bvh.cpp) (146 LOC) — Top-down 16-bin Surface Area Heuristic (SAH) binary BVH build
- [ ] **28 / 38** — [trace_software_bvh.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/software_bvh/shaders/trace_software_bvh.slang) (99 LOC) — Near-child-first ordered stack BVH traversal + pop culling

## Session 5 — Hardware Ray Tracing & Shader Execution Reordering (6 core + 1 bridge, 459 LOC)
- [ ] **29 / 38** — [BoxBvh.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/BoxBvh.h) (18 LOC) — GPU BLAS + TLAS built directly over procedural primitive `Aabb[]` (`VkAabbPositionsKHR`)
- [ ] **30 / 38** — [trace_hardware.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware/shaders/trace_hardware.slang) (42 LOC) — Inline `RayQuery` compute loop + `CommitProceduralPrimitiveHit`
- [ ] **Bridge** — [TracePipelines.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracing/include/thesis/tracing/TracePipelines.h) (44 LOC) — Vulkan RT pipeline (`vkCmdTraceRaysKHR` + SBT) counterpart to `TraceKernels`
- [ ] **31 / 38** — [HardwarePipelineTracer.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/HardwarePipelineTracer.cpp) (173 LOC) — All 3 RT pipeline / SER variants & why RT pipelines don't report cycles
- [ ] **32 / 38** — [pipeline_stages.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/shaders/pipeline_stages.slang) (89 LOC) — Shared `Payload`, `testBrick`, `testBox` & `finishHit` stages
- [ ] **33 / 38** — [trace_pipeline.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/shaders/trace_pipeline.slang) (28 LOC) — Plain multi-stage `TraceRay` RT pipeline
- [ ] **34 / 38** — [trace_pipeline_reorder.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/tracers/hardware_pipeline/shaders/trace_pipeline_reorder.slang) (65 LOC) — NVIDIA SER `HitObject` + `ReorderThread` (`reorder_hit` control vs. `reorder_box` brick regrouping)

## Session 6 — Frame Pipeline, Shading, Work Heatmaps & Benchmark Methodology (4 core + 2 bridge, 874 LOC)
- [ ] **35 / 38** — [camera_rays.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/workloads/shaders/camera_rays.slang) (31 LOC) — Stage 1: Primary pinhole ray generation in Row or Tiled order
- [ ] **Bridge** — [shade.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/resolve/shaders/shade.slang) (80 LOC) — Stage 3: Standard shading (`Hit[]` → RGBA8 image: shaded, depth, primitive ID, stored normal, voxel faces)
- [ ] **36 / 38** — [shade_work.slang](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/resolve/shaders/shade_work.slang) (108 LOC) — Stage 3 (diagnostic): Work heatmaps (Viridis linear/log2, Reichl Fig. 7 cell kinds, mip skips, warp-max divergence)
- [ ] **Bridge** — [FramePipeline.h](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/app/FramePipeline.h) (46 LOC) — Unified 3-stage pipeline interface (`CameraRays` → `ITracer` → `HitShading`), `freezeRays()` & lazy counting buffers
- [ ] **37 / 38** — [FramePipeline.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/app/FramePipeline.cpp) (90 LOC) — Pipeline execution, Vulkan barriers & GPU stage timing
- [ ] **38 / 38** — [Benchmark.cpp](vscode://file/c:/Users/bilge/Belgeler/TUM/Thesis/Renderer/src/app/Benchmark.cpp) (519 LOC) — Settled warm-up (`warmUp`), un-timed counting (`measureRayWork`), median-of-medians & fixed-view A/B verification (`compareView`) *(skim JSON formatting lines)*
