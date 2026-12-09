# Master Thesis Outline and Writing Blueprint

This blueprint maps the full structure of the master thesis in Simple English. Every section links directly to source files in `Renderer/`, generated tables in `thesis/tables/`, generated figures in `thesis/figures/`, and bibliography entries in `thesis/bibliography.bib`. Follow the writing order at the end of this file instead of starting at Chapter 1.

## Thesis Spine

A thesis succeeds when one central question connects every chapter, every figure, and every measurement. State this spine clearly on page one. Make sure that every new paragraph supports it.

Central question: How well does the 2012 voxel brick format of Reichl et al. perform on a current GPU with hardware ray tracing when you compare the GPU BVH against custom software search structures?

Hold constant, change one: Every tracer receives the exact same ray buffer and writes to the exact same hit buffer. Every tracer also runs the same brick intersection shader through `import primitive` and uses the same GPU timer. Any difference in trace time comes from the outer search structure and its execution model.

Six concrete research questions anchor the thesis:

1. RQ1 (Search structure): How fast is a GPU hardware BVH (`hardware`) compared to custom software structures (`software_octree`, `software_bvh`, `software_grid`) on compressed voxel bricks?
2. RQ2 (Hardware execution model): How do inline Vulkan ray queries (`hardware`) compare against a ray tracing pipeline (`hardware_pipeline`) and NVIDIA Shader Execution Reordering (`hardware_pipeline_reorder_hit`, `hardware_pipeline_reorder_box`)?
3. RQ3 (Bit layout and baseline): How do the `brick2012_inline` and `brick2012_split` bit layouts compare in memory and speed against an uncompressed 1-bit-per-voxel `bitmask` baseline?
4. RQ4 (Intra-brick skipping): When does the 2D min/max height mipmap speed up brick traversal? Why does it slow down close views when it visits up to eight times fewer cells?
5. RQ5 (Brick size versus leaf size): Can splitting $32^3$ bricks into tighter sub-brick leaf boxes ($16^3$ or $8^3$) give BVH tracers small-brick speed while keeping large-brick compression?
6. RQ6 (Warp coherence): How much does changing screen ray order from scanline `rows` to $8 \times 4$ `tiles` change trace time without changing work per ray?

## Claim to Evidence Map

Each table and figure in the thesis answers one specific research question. Do not add a plot unless it directly supports a claim in this table.

| Research question | Primary LaTeX table | Primary vector figure | Planned renderer screenshot |
|---|---|---|---|
| RQ1: HW BVH vs. SW structures | `tables/tab_tracers_main.tex` | `figures/fig_tracer_comparison.tex` | A/B work view: `hardware` vs. `software_octree` |
| RQ2: Ray query vs. RT pipeline and SER | `tables/tab_ser_pipeline.tex` | `figures/fig_leaf_boxes.tex` | Ray inspector on `hardware` vs. `hardware_pipeline_reorder_box` |
| RQ3: Inline vs. split vs. bitmask | `tables/tab_memory_lucy.tex` | `figures/fig_memory_lucy8192.tex` | Hit cell kind view (Key 9, Reichl Fig. 7) |
| RQ4: Min/max mipmap crossover | `tables/tab_mipmap.tex` | `figures/fig_mipmap_crossover.tex` | Largest skipped mipmap square view (Key `=`) |
| RQ5: Brick size vs. leaf size | `tables/tab_leaf_boxes.tex` | `figures/fig_leaf_boxes.tex` | Primitive ID view (Key 3) for `b32/l32` vs. `b32/l8` |
| RQ6: Ray order rows vs. 8x4 tiles | `tables/tab_ray_order.tex` | `figures/fig_ray_order.tex` | Warp-max cells view (Key 6, Per warp on) |

## Chapter 1: Introduction

Draft this chapter last, after you freeze all final numbers and write Chapters 3 to 6. Keep it to three or four pages.

### 1.1 Motivation

Explain why dense triangle meshes waste rasterization throughput when triangles shrink below one pixel. Connect directly to Reichl et al. (2012), who proposed a compact sample-based voxel brick format to beat rasterization on a GTX 680 GPU. Explain what changed since 2012: modern GPUs include dedicated hardware ray tracing units (RT cores) and thread reordering units (SER).

### 1.2 Problem Statement and Research Questions

State the central question and list RQ1 through RQ6. State the explicit scope of the thesis: in-core voxel models, Vulkan and Slang on one RTX 4070 Laptop GPU, and custom bit layouts because the 2012 paper did not specify bit widths.

### 1.3 Contributions and Thesis Structure

List four concrete contributions:

1. Two concrete bit layouts (`inline` and `split`) for the 2012 brick format, plus a `bitmask` baseline and sub-brick leaf boxes.
2. A controlled Vulkan and Slang test bench with eight tracers behind one interface and automated correctness proofs.
3. A reproducible benchmark study on an RT-core GPU that isolates search structure cost, mipmap latency trade-offs, leaf box granularity, ray order, and SER.
4. An interactive ray inspector and work visualizer that exposes per-ray GPU traversal steps and warp utilization.

## Chapter 2: Background and Related Work

Write this chapter while long benchmark plans run on the GPU. End every subsection with one sentence that connects the related work to a design decision in this thesis.

### 2.1 Sparse Voxel Representations

Cover dense grids, Sparse Voxel Octrees (`\cite{laine2010esvo}`), GigaVoxels (`\cite{crassin2009gigavoxels}`), Far Voxels (`\cite{gobbetti2005farvoxels}`), and Sparse Voxel DAGs (`\cite{kampe2013svdag}`). Contrast pointer-heavy tree nodes against compact local 2D bricks.

### 2.2 The 2012 Hybrid Sample-Based Brick Format

Summarize Reichl et al. (`\cite{reichl2012hybrid}`) in detail. Cover orthogonal fragment buffers (`\cite{buerger2009ofb}`), primary-axis selection from the average surface normal, and the 2D primary grid with a 1D RLE indirection buffer. Also cover 2D min/max height mipmaps (`\cite{oh2006pyramidal}`, `\cite{tevs2008maxmip}`) and hybrid rasterization with a CPU octree. Name what the paper left unspecified: exact bit layouts, hardware BVH traversal, and sub-brick leaf boxes.

### 2.3 Spatial Search Structures for Ray Tracing

Review uniform grids with 3D DDA (`\cite{amanatides1987dda}`), octree ray traversal (`\cite{laine2010esvo}`), and SAH binary BVHs (`\cite{wald2007binned}`, `\cite{aila2009understanding}`). Explain why grid memory scales as $O(N^3)$ while octrees and BVHs stay sparse.

### 2.4 GPU Ray Tracing Hardware and Execution Models

Explain SIMT warps (32 lanes on NVIDIA GPUs), warp divergence, memory latency hiding, and cache coalescing. Contrast compute-shader inline ray queries (`VK_KHR_ray_query`) against multi-stage ray tracing pipelines (`VK_KHR_ray_tracing_pipeline`, modeled like OptiX `\cite{parker2010optix}`). Introduce NVIDIA Shader Execution Reordering (`VK_NV_ray_tracing_invocation_reorder`).

## Chapter 3: Voxel Brick Representation

Draft this chapter first. Every bit field and algorithm lives in `Renderer/shared/include/thesis/shared/Brick2012.h`, `Renderer/src/encodings/`, and `Renderer/shaders/common/brick2012.slang`.

### 3.1 Offline Voxelization and Normal Quantization

Describe `Voxelizer.cpp` (sampled rule matching the 2012 paper versus conservative voxelization) and `VoxelModel.h`. Describe 16-bit octahedral normal encoding (`OctNormal.cpp`, `normals.slang`, `\cite{cigolle2014normals}`). Show model statistics for Lucy 2048 and Lucy 8192.

### 3.2 Primary Axis Selection and Column Extraction

Describe `ColumnBrick.cpp`. First, explain how the encoder picks the primary axis closest to the sum of absolute voxel normals. Then explain how it classifies each column as zero voxels (`EMPTY`), one voxel (`HEIGHT`), or RLE spans (`POINTER`). Report the empirical analysis from `thesis_model report`: on Lucy 8192, 98.5% of non-empty cells are `HEIGHT` cells, and the paper heuristic agrees with the optimal axis on 98.3% of bricks.

### 3.3 Concrete Bit Layouts: Inline Versus Split

State clearly that the bit layouts are your own design because Reichl et al. (2012) did not publish bit widths. Draw a bit-field diagram comparing `brick2012_inline` (32-bit cell word with inline 16-bit normal) and `brick2012_split` (16-bit cell word with row prefix sums and a separate `attributes` buffer read only once in `ClosestHit::finish()`). Detail the 16-bit RLE run word (`start`, `length - 1`, `THESIS_RUN_LAST_BIT`).

### 3.4 Intra-Brick Traversal and 2D Min/Max Mipmaps

Describe `brick2012.slang`: ray clipping to the brick AABB, 2D column DDA in the primary plane, watertight height-interval testing, and early termination on the first hit. Describe the 4-level 2D min/max pyramid (`brick2012_mipmap.slang`, 680 bytes per $32^3$ brick). Explain how the walk descends and climbs back up with `firstbithigh`.

### 3.5 Sub-Brick Leaf Boxes

Describe `leavesOf()` in `Brick2012Encoding.cpp`. Show how one $32^3$ brick keeps its single primary grid and indirection buffer while emitting multiple tight power-of-two leaf AABBs ($16^3$ or $8^3$) into `primitiveBounds`. Explain how each leaf shares a copy of the parent `BrickRecord` so `brick2012.slang` needs zero extra logic.

### 3.6 The Uncompressed Bitmask Baseline

Describe `BitmaskEncoding.cpp` and `shaders/primitives/bitmask/primitive.slang`. Show the exact analytical memory crossover against `brick2012_split`: raw occupancy uses $N^3 / 8$ bytes per brick (64 B at $N = 8$, 512 B at $N = 16$, 4096 B at $N = 32$), while `brick2012_split` uses $2 N^2$ bytes for its primary grid (128 B, 512 B, 2048 B). Explain why the 2012 format saves memory over `bitmask` only at $N = 32$.

## Chapter 4: Traversal Architectures and Experimental Test Bench

Draft this chapter second. Ground every detail in `Renderer/ARCHITECTURE.md` and `Renderer/README.md`.

### 4.1 Controlled Architecture: Hold Constant, Change One

Present the three-layer architecture (`Data -> Work -> View`) and the five sockets (`ITracer`, `IEncoding`, primitive kind, `IBrickLayout`, `MetricSink`). Explain compile-time shader specialization per primitive kind (zero runtime branching) and the Descriptor Set 0 binding map (`Bindings.h`). Show the unified three-stage frame pipeline (`camera_rays.slang` -> `ITracer` -> `shade.slang`).

### 4.2 Software Search Structures

Describe all three software tracers in equal depth:

1. Uniform grid (`UniformGrid.cpp`, `trace_software_grid.slang`): single-level dense CSR array walked by 3D DDA (`\cite{amanatides1987dda}`). Explain why a $600 \times 1024 \times 344$ grid fails the memory limit on Lucy 8192 at brick size 8.
2. Sparse octree (`Octree.cpp`, `trace_software_octree.slang`): Morton-sorted tile-indexed SVO (32-byte 8-word child tiles) walked with a 10-level register tile cache and `firstbithigh` XOR LCA jump instead of root restarts.
3. Software BVH (`Bvh.cpp`, `trace_software_bvh.slang`): top-down 16-bin SAH binary BVH (`\cite{wald2007binned}`), 32-byte nodes (two per cache line), near-child-first stack traversal, and pop culling.

### 4.3 Hardware Ray Tracing and SER Variants

Describe `BoxBvh` (Vulkan BLAS over `VkAabbPositionsKHR` plus one-instance TLAS with `PREFER_FAST_TRACE`). Contrast the four hardware tracers:

1. Inline ray query (`hardware`, `trace_hardware.slang`): compute shader loop with `CommitProceduralPrimitiveHit`.
2. Plain RT pipeline (`hardware_pipeline`, `trace_pipeline.slang`): `vkCmdTraceRaysKHR` with procedural intersection and closest-hit shaders.
3. SER by hit (`hardware_pipeline_reorder_hit`): control variant that calls `ReorderThread` after traversal finds a hit.
4. SER by box (`hardware_pipeline_reorder_box`): front-to-back loop that finds the nearest box, calls `ReorderThread` by box ID (`kHintBits = 16`), and then tests the brick. State the disjoint-box requirement.

### 4.4 Correctness Proofs and Diagnostic Instrumentation

Describe the automated Catch2 proof suite (`TestEncodings`, `TestBrickTracing`, `TestAgreement`, `TestShaderLayouts`, `architecture_check`, `format_check`). State the hit agreement tolerances in `HitComparison.h` ($10^{-4}$ relative distance tolerance, at most $10^{-4}$ disagreeing rays). Explain timed versus `.counting.spv` shaders (`work.slang`), the `null` memory-traffic baseline (`trace_null.slang`), and the single-ray GPU log (`RayLog.h`) behind the interactive ray inspector.

### 4.5 Measurement Protocol

Document the six measurement rules from `Renderer/README.md`. Require at least 10 seconds of warm-up until the GPU clock and trace times settle within 2%. Report the median of repeat medians, enforce a 3% repeat spread limit, and turn validation layers off. Run all thesis benchmarks on a plugged-in RTX 4070 Laptop GPU and record git commit, driver, clocks, temperature, and power state in JSON. Explain why you show `null` beside each tracer and never divide two `above null` differences.

## Chapter 5: Evaluation

Lock down the clean-commit dataset first (see `thesis/RESULTS_AUDIT.md`), regenerate every table and plot with `thesis/scripts/build_data.py`, and then write each subsection around its table and figure.

### 5.1 Experimental Setup and Models

List hardware (RTX 4070 Laptop GPU, 8 GiB VRAM, 2520 MHz boost clock), driver, compiler, resolution ($1920 \times 1080$, 2,073,600 rays), orbits (`standard`, `close`, `near`), and voxelized models. State which runs come from clean commits.

### 5.2 Memory Footprint and Encoding Analysis

Include `\input{tables/tab_memory_lucy}` and `\input{figures/fig_memory_lucy8192}`. Explain the 19% memory drop from `inline` (55.75 bits/voxel) to `split` (45.13 bits/voxel) on Lucy 8192. Show the 37% savings over `bitmask` (71.66 bits/voxel) at brick size 32 and the crossover at $N = 16$ and $N = 8$. Include a screenshot of View 9 (hit cell kinds, which reproduces Reichl et al. Fig. 7).

### 5.3 Hardware BVH Versus Software Search Structures

Include `\input{tables/tab_tracers_main}` and `\input{figures/fig_tracer_comparison}`. Show that `hardware` wins on every configuration and widens its lead as model size and hit rate grow (1.131 ms versus 1.876 ms for `software_octree`, 2.372 ms for `software_bvh`, and 3.920 ms for `software_grid` on Lucy 8192 close views). Compare structure memory (0.92 MiB octree versus 3.36 MiB GPU BVH versus 5.74 MiB SW BVH) and build time (0.5 ms GPU BVH versus 65.8 ms SW BVH).

### 5.4 Hardware Ray Queries Versus RT Pipeline and SER

Include `\input{tables/tab_ser_pipeline}`. Show that `hardware` beats `hardware_pipeline` across all tested cases. Analyze why SER recovers part of the RT pipeline gap on close views (1.578 ms down to 1.183 ms for `reorder_box` and 1.312 ms for `reorder_hit`). Explain why inline ray queries (1.085 ms) stay fastest on coherent primary rays.

### 5.5 Min/Max Mipmap Empty-Space Skipping

Include `\input{tables/tab_mipmap}` and `\input{figures/fig_mipmap_crossover}`. Present the key crossover: on Lucy 8192 standard orbit ($b = 32$), the mipmap cuts visited cells from 16.50 to 2.05 and speeds up `hardware` by 24% (1.015 ms to 0.767 ms). On close orbits and smaller bricks, the mipmap slows down every tracer by 11% to 48% despite visiting up to eight times fewer cells. Use the `mipmap_warp_use` diagnostic data to rule out warp divergence as the sole cause and point to dependent memory latency across pyramid levels.

### 5.6 Sub-Brick Leaf Boxes: Brick Size Versus Leaf Size

Include `\input{tables/tab_leaf_boxes}` and `\input{figures/fig_leaf_boxes}`. Present the main architectural finding of the thesis. Keeping $32^3$ brick encoding with $8^3$ leaf AABBs drops `hardware` trace time from 0.966 ms (`b32/l32`) to 0.670 ms (`b32/l8`, 3,096 Mrays/s). That result beats native $8^3$ bricks (0.770 ms). Show why `software_octree` and `software_grid` slow down (`1.130 ms` to `1.837 ms` on octree) as `primitive_tests` rises from 2.58 to 42.08 per hit.

### 5.7 Ray Ordering and Warp Coherence

Include `\input{tables/tab_ray_order}` and `\input{figures/fig_ray_order}`. Show that $8 \times 4$ tiled ray order leaves every work counter identical. On close views, tiled order cuts trace times by 17% to 31% for software tracers and up to 25% for `hardware` on Lucy 2048.

## Chapter 6: Discussion and Limitations

Synthesize why every experiment points to one architectural shift: dedicated RT cores make outer BVH traversal cheap enough to absorb empty-space skipping that previously lived inside the software brick walk.

### 6.1 Architectural Synthesis: 2012 GTX 680 Versus Modern RT GPU

Summarize the design reversals between Reichl et al. (2012) and a current RT-core GPU. Cover outer BVH versus CPU octree, `split` versus `inline`, and sub-brick leaf boxes versus 2D min/max mipmaps. Also cover tiled ray coherence and inline ray queries versus RT pipelines. Discuss the future 8-bit $32^3$ split layout concept (about 31 bits/voxel).

### 6.2 Interactive Inspector as a Diagnostic and Teaching Tool

Discuss how the 13 heatmap views, 8 measurement tabs, and single-ray GPU log uncovered bugs and explained counterintuitive slowdowns (such as the mipmap slowdown and the vsync clock-drop artifact).

### 6.3 Threats to Validity and Limitations

State limitations directly and honestly:

1. Single GPU architecture (NVIDIA Ada Lovelace RTX 4070 Laptop, 8 GiB VRAM).
2. Primary camera rays only unless secondary/scattered rays are added before submission.
3. Static, in-core voxel models without streaming or level-of-detail switching.
4. No direct OptiX backend yet (Vulkan RT pipeline models the same execution stages).
5. Transparent disclosure of AI-assisted coding workflow and automated proof methodology, aligned with TUM chair policy.

## Chapter 7: Conclusion and Future Work

Write this chapter right after Chapter 6. Keep it concise (one to two pages).

### 7.1 Summary of Answers

Give a direct, numbered one-sentence answer to each of RQ1 through RQ6 with exact final numbers.

### 7.2 Future Work

List concrete follow-up steps. Include incoherent secondary rays (ambient occlusion, shadows, path tracing) where SER can regroup divergent paths. Also include level-of-detail brick hierarchies, an 8-bit $32^3$ split cell encoding, multi-model benchmarks (Dragon, David), and an OptiX tracer plugin.

## Appendix: Reproducibility and Commands

List the exact build commands, Catch2 test commands, benchmark plan JSON (`thesis/scripts/final_thesis_plan.json`), and exact `thesis_renderer.exe --screenshot` commands that generate every visual figure in the thesis.

## Recommended Writing Schedule

Write from the most concrete chapter outward instead of from Chapter 1 to Chapter 7:

1. Week 1: Align this outline and open questions with your supervisor. Run the clean final benchmark suite on a clean git commit.
2. Week 2: Draft Chapter 3 (Voxel Brick Representation) and Chapter 4 (Traversal Architectures and Experimental Test Bench). Capture renderer screenshots with `--screenshot`.
3. Week 3: Regenerate all tables and plots with `python thesis/scripts/build_data.py --strict`. Draft Chapter 5 (Evaluation) and Chapter 6 (Discussion and Limitations).
4. Week 4: Draft Chapter 2 (Background and Related Work), Chapter 1 (Introduction), Chapter 7 (Conclusion), and the Abstract.
5. Week 5: Run `check_simple_english.py` on every chapter, resolve every `\todo{}` marker, polish figures, and complete advisor review.
