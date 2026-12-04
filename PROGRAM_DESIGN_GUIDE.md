# Thesis Renderer — Complete Deep-Dive Study Manual

> **How to use this manual:** This is a self-contained **2–3 hour study guide** covering the entire `Renderer/` codebase (synced to commit `d2837be`) in **exact data-flow order**—from a triangle mesh on disk all the way to GPU pixels, work counters, and benchmark tables.  
> It assumes **no prior Vulkan or ray-tracing mastery**. Every algorithm, bit layout, GPU hardware rule, and design decision is explained from zero with **bit diagrams, worked numerical examples, real bug stories from your git history, hands-on app labs, and self-check questions with answers**.

---

## Table of Contents

- [Big Picture: End-to-End Pipeline](#big-picture-end-to-end-pipeline)
- [Chapter 0 — The Thesis Spine & Architecture Rules](#chapter-0--the-thesis-spine--architecture-rules)
- [Chapter 1 — Offline Prep: Triangle Mesh → `.voxels`](#chapter-1--offline-prep-triangle-mesh--voxels)
- [Chapter 2 — Encodings: `.voxels` → GPU Buffers (Bit-by-Bit)](#chapter-2--encodings-voxels--gpu-buffers-bit-by-bit)
- [Chapter 3 — Inside One Brick: Ray Intersection Math & Mipmap Skipping](#chapter-3--inside-one-brick-ray-intersection-math--mipmap-skipping)
- [Chapter 4 — How GPUs Execute Rays: Memory Floor, Warps & Ray Order](#chapter-4--how-gpus-execute-rays-memory-floor-warps--ray-order)
- [Chapter 5 — The 8 Tracers: Hardware BVH, RT Pipelines, SER & Software Structures](#chapter-5--the-8-tracers-hardware-bvh-rt-pipelines-ser--software-structures)
- [Chapter 6 — Trust & Timing: Verification Proofs & Benchmark Hygiene](#chapter-6--trust--timing-verification-proofs--benchmark-hygiene)
- [Chapter 7 — The Observatory & Vulkan Plumbing](#chapter-7--the-observatory--vulkan-plumbing)
- [Chapter 8 — Master Reference: Explaining Every Result Like a Researcher](#chapter-8--master-reference-explaining-every-result-like-a-researcher)

---

## Big Picture: End-to-End Pipeline

Every single file in `Renderer/` belongs to one of three phases in time:

```text
PHASE 1 — OFFLINE, ONCE PER MESH (thesis_model voxelize / Window Import)       [Chapter 1]
  Mesh (.ply / .obj / .gltf / .glb)
    └─► CPU Double-Precision 3-Axis Voxelizer (--rule sampled | conservative)
          └─► .voxels file (sparse N×N×N bricks: occupancy bitmasks + 16-bit oct normals)

PHASE 2 — ON MODEL LOAD / ENCODING OR BRICK-SIZE SWITCH                        [Chapter 2]
  .voxels ──► Rebrick (8³, 16³, or 32³ without re-voxelizing)
           ──► [ ENCODING SOCKET ] (IEncoding — guaranteed lossless round-trip)
                 ├─ brick2012_inline       32-bit cells (height + normal), RLE runs
                 ├─ brick2012_split        16-bit cells, normals in separate buffer
                 ├─ brick2012_inline_mip   inline + 2D min/max mipmap
                 ├─ brick2012_split_mip    split  + 2D min/max mipmap
                 └─ bitmask                uncompressed baseline: 1 bit/voxel + normals
           ──► Upload to GPU VRAM (tight world-space AABB per brick + encoding buffers)
           ──► Active tracer builds its outer search structure ONCE (ITracer::prepare)

PHASE 3 — EVERY FRAME (Window, Screenshot, and Benchmark share FramePipeline)
  Step 1: Camera ──► camera_rays.slang ──► Ray buffer in VRAM (66.4 MB @ 1080p) [Chapter 4]
  Step 2: Pipeline Barrier (wait for all rays to finish writing)
  Step 3: [ TRACER SOCKET ] (ITracer: flat Ray buffer in → flat Hit buffer out) [Chapter 5]
            ├─ hardware                       Compute + Vulkan RayQuery (RT cores)
            ├─ hardware_pipeline              vkCmdTraceRays + intersection shader
            ├─ hardware_pipeline_reorder_hit  + SER after hit (control)
            ├─ hardware_pipeline_reorder_box  + SER by brick box before brick test
            ├─ software_grid                  Compute + uniform 3D grid DDA
            ├─ software_octree                Compute + sparse octree + level stack
            ├─ software_bvh                   Compute + binary SAH BVH + stack
            └─ null                           Baseline: reads rays, writes misses
            (Every real tracer calls the EXACT SAME brick intersection code!)   [Chapter 3]
  Step 4: Pipeline Barrier (wait for all hits to finish writing)
  Step 5: Resolve / Shade (Window & Screenshot only; skipped in Benchmark)      [Chapter 7]
            └─► Hit buffer (33.2 MB) + optional RayWork buffer (82.9 MB)
                  └─► 13 views, legends, warp-max, A/B split, ray inspector
```

Keep this picture open in your head. Every chapter below zooms into one box of this diagram.

---

## Chapter 0 — The Thesis Spine & Architecture Rules

**Core file:** [`Renderer/ARCHITECTURE.md`](Renderer/ARCHITECTURE.md)

### 0.1 What Question Is This Program Built to Answer?
In 2012, Reichl, Chajdas, Bürger, and Westermann (at your own TUM chair!) published *Hybrid Sample-based Surface Rendering* ([`Hybrid Sample-based Surface Rendering.pdf`](Hybrid%20Sample-based%20Surface%20Rendering.pdf)). They stored high-resolution voxel surfaces in compact $32^3$ bricks using 2D height-field grids + RLE runs + 2D min/max mipmaps, and ray-cast them on a **2012 GTX 680** (which had **no ray tracing hardware**) using a software octree.

In 2018+, GPUs gained dedicated **RT cores** (fixed-function silicon that walks a Bounding Volume Hierarchy, or BVH, over bounding boxes). Your thesis asks:
> **On a modern RT-core GPU (RTX 4070 Laptop), how fast can the 2012 voxel brick format be ray traced—and does the GPU's own hardware BVH beat custom voxel search structures written in software?**

Everything in `Renderer/` exists to answer that question **fairly and provably**.

### 0.2 The Six Architectural Laws (and *Why* Each Exists)

#### Law 1 — "Hold Constant, Change One" (`ARCHITECTURE.md` §1.1)
* **What it means:** When comparing tracers (say `hardware` vs. `software_octree`), the **only** code allowed to differ is how the ray discovers which brick boxes to test. Every tracer receives the exact same `Ray` buffer, invokes the exact same `intersectPrimitive()` function via `ClosestHit::test()`, writes the exact same `Hit` struct, and is timed by the exact same `gpu::GpuTimer`.
* **Alternative rejected:** Writing separate specialized brick loops for each tracer (e.g., fusing octree steps with brick steps).
* **Why:** If two tracers differed in both outer search *and* brick math, you could never tell which caused a speedup.

#### Law 2 — One-Way Layers: `Data → Work → View` (`ARCHITECTURE.md` §1.2, §2)
Every header declares its layer on line 3 (`// Side: CPU`, `GPU`, `Shared`, or `View`):
* **`CPU` (Data & CPU work):** `core`, `mesh`, `voxel`, `encoding`, `encodings`, `metrics`, `tools/model`. These libraries **do not link Vulkan**—the compiler literally refuses `#include <vulkan/vulkan.h>` inside them. You can unit-test all voxel math, encodings, statistics, and hit comparison without touching a GPU.
* **`GPU` (Work):** `gpu`, `tracing`, `tracers/*`, `workloads`, `resolve`. Owns Vulkan resources and records GPU commands.
* **`Shared`:** Pure C-preprocessor `#define` headers read identically by C++ and Slang.
* **`View` (Window UI):** `ControlPanel*`, `StructureView`, `Overlay`, `RayLesson`. Shows truth as plain CPU structs (`ShadingParams`, `RayLog`, `RayWorkSummary`); never owns GPU buffers or makes measurement decisions.

Dependency arrows never form a cycle:
```text
app ──► tracers/* ──► tracing ──► gpu ──► profiling
 │        workloads ─┘   │
 │        resolve ───────┘
 ├──► metrics ──► core ◄── tracing
 └──► encodings/* ──► encoding ──► voxel ──► mesh
                         └──► core
```
**Enforcement:** An automated test (`architecture_check` in [`Renderer/scripts/check_architecture.py`](Renderer/scripts/check_architecture.py)) parses every header and fails `ctest` if a `CPU` header includes Vulkan, a `View` header includes a `GPU` header, or any code outside a plugin mentions a plugin's name string (like `"hardware"`).

#### Law 3 — Sockets & CMake-Registered Plugins (`ARCHITECTURE.md` §1.3, §1.5)
The renderer has **5 plug-in sockets**, each defined by one strict contract:

| Socket | Interface / Location | The One Rule | Automated Proof |
|---|---|---|---|
| **Tracer** | `tracing::ITracer` | Flat ray list in → flat hit list out (same index) | Agreement, known-answer, CPU cube-by-cube |
| **Encoding** | `encoding::IEncoding` | `decode(encode(model)) == model` bit-for-bit | Round-trip test, `thesis_model report` |
| **Primitive kind** | `shaders/primitives/<kind>/primitive.slang` | Provides `intersectPrimitive` + `primitiveAttributes` | Every tracer compiles against it |
| **Brick layout** | `IBrickLayout` in `brick2012.slang` | Provides 4 bit-access functions | Cube-by-cube test |
| **Measurement sink** | `metrics::MetricSink` | Numbers go out; measurer doesn't know destination | JSON file + Tracy plots |

* **Why CMake registration instead of C++ static global objects?**  
  In C++, putting `static RegisterMe reg;` inside a static `.lib` is a famous trap: if nothing in `main()` directly references a symbol from that `.obj`, the MSVC/ld linker silently discards the `.obj` and the plugin disappears! Instead, each plugin calls `thesis_register_plugin(...)` in its `CMakeLists.txt`, and [`Renderer/cmake/ThesisPlugins.cmake`](Renderer/cmake/ThesisPlugins.cmake) generates a C++ file that calls every registration function explicitly.
* **No `if (name == ...)` anywhere:** Instead of branching on tracer names, callers query capability methods on `ITracer`:
  * `findsHits()` → `false` only for `null` (correctness tests skip it).
  * `countsWork()` → `false` for `null` (no counting shader compiled).
  * `countsStructureSteps()` → `false` for hardware tracers (NVIDIA hides internal BVH nodes).
  * `countsCycles()` → `false` for ray tracing pipeline tracers (repacking across SMs breaks per-SM clocks—see Chapter 6!).
  * `warpsFollowRayList()` → `false` for ray tracing pipeline tracers (driver repacks warps, so per-32-ray warp-max is meaningless).
  * `prepare()` throwing `UnsupportedScene` → clean refusal (e.g., uniform grid too big for RAM, or `reorder_box` given overlapping boxes). No silent fallbacks!

#### Law 4 — Compile-Time Shader Variants (Zero Runtime Switches)
Every tracer shader is compiled once per primitive kind (`box`, `brick2012_inline`, `brick2012_split`, `brick2012_inline_mip`, `brick2012_split_mip`, `bitmask`), and **twice** for each:
1. `<shader>.spv` — the **timed** variant (`WorkCounter` is an empty struct → compiles to zero instructions).
2. `<shader>.counting.spv` — compiled with `-DTHESIS_COUNT_WORK` (records counters, clock cycles, and ray log).

**Why?** Inside a GPU ray-tracing loop, even an unused `if (useMipmap)` or `if (countWork)` burns GPU registers, lowers occupancy (fewer concurrent warps per SM), and slows down the timed benchmark. Compile-time specialization lets Slang completely erase dead branches (`NoMipmap::topLevel()` returns literal `0`).

#### Law 5 — "Write Once" Shared Headers & Startup Reflection
Every descriptor slot number lives in **one** file ([`Renderer/shared/include/thesis/shared/Bindings.h`](Renderer/shared/include/thesis/shared/Bindings.h)):

```text
Descriptor Set 0 — Tracing Shaders (Bindings 0..16):
  Slot  0      THESIS_BINDING_RAYS              StructuredBuffer<Ray>       (read)
  Slot  1      THESIS_BINDING_HITS              RWStructuredBuffer<Hit>     (write)
  Slots 2..6   TRACER-OWNED                     (e.g. BLAS/TLAS, octree nodes, BVH nodes, grid)
  Slot  7      THESIS_BINDING_RAY_WORK          RWStructuredBuffer<RayWork> (counting variant only)
  Slot  8      THESIS_BINDING_PRIMITIVE_BOUNDS  StructuredBuffer<Aabb>      (every primitive kind)
  Slots 9..15  PRIMITIVE-KIND-OWNED             (brick header, table, cells, indirection, attrs, mipmap)
  Slot  16     THESIS_BINDING_RAY_LOG           RWStructuredBuffer<uint>    (counting variant only)
```

Notice the elegance: **a tracer never knows what buffers live in slots 9..15**, and **an encoding never knows what search structure lives in slots 2..6**!  
At build time, `slangc` emits a JSON reflection report (`<shader>.json`) beside every `.spv`. When C++ creates a pipeline, it verifies every descriptor slot, type, and push-constant size against that JSON, and `TestShaderLayouts` checks every struct field offset (`Ray`, `Hit`, `RayWork`, `Aabb`, brick headers/records) against C++ `offsetof()`.

#### Law 6 — Vulkan + Slang First (Instead of OptiX)
* **Decision:** Build the testbed in Vulkan 1.4 + Slang rather than NVIDIA OptiX/CUDA.
* **Why:** Vulkan gives you **compute shaders** (software tracers), **inline `RayQuery`** (hardware BVH inside compute), **full RT pipelines** (`vkCmdTraceRays` + intersection shaders — the exact execution model of OptiX), and **SER** (`VK_NV_ray_tracing_invocation_reorder`) all sharing the exact same buffers and `GpuTimer` with zero API interop. OptiX can still be added later as one `ITracer` plugin if your professor wants a direct driver comparison.

> **Check yourself (Chapter 0):**
> 1. *Why are binding slots 2..6 separated from slots 9..15?*
> 2. *Why are timed and counting shaders compiled into two separate `.spv` binaries?*
>
> <details><summary>Answers</summary>
> 1. Slots 2..6 belong strictly to the tracer's search structure; slots 9..15 belong strictly to the primitive encoding. That way, any tracer can trace any encoding without knowing its buffer names or layout.<br>
> 2. Counting adds memory writes, registers, and branches. Compiling `WorkCounter` as an empty struct in the timed `.spv` guarantees zero measurement overhead.
> </details>

---

## Chapter 1 — Offline Prep: Triangle Mesh → `.voxels`

**Folders:** [`Renderer/src/mesh/`](Renderer/src/mesh/), [`Renderer/src/voxel/`](Renderer/src/voxel/), [`Renderer/src/tools/model/`](Renderer/src/tools/model/)

### 1.1 What Happens Here?
You start with a triangle mesh (like Stanford Lucy: 28,055,742 triangles in `Models/lucy/lucy.ply`).  
Running `thesis_model voxelize` (or **Import mesh** in the window) scales the mesh so its longest axis spans `--resolution` voxels (e.g., `2048` or `8192`), aligns the bounding box to a multiple of `brickSize` (32), determines which $1\times 1\times 1$ cubes contain the surface, computes a packed normal for each filled voxel, and writes a `.voxels` file.

On `lucy-8192`:
* Grid dimensions: **$4800 \times 8192 \times 2752$** voxels ($\approx 108$ billion grid slots!)
* Actual surface voxels filled (`sampled` rule): **56,727,672** (only **0.05%** of the 3D volume is solid—surfaces are *extremely* sparse in 3D!)
* Non-empty $32^3$ bricks: **93,970** (out of $150 \times 256 \times 86 = 3.30$ million total brick slots—**97.2% of bricks are completely empty** and never stored!).

### 1.2 Design Decisions

#### D1.1 — Voxels Only, In-Core (How We Differ Intentionally From Reichl et al. 2012)
* **What the 2012 paper did:** It was a **hybrid** renderer (rasterization + ray-casting). In Section 3.1, it **deleted** the voxel brick whenever (a) all triangles in the brick were $> 2\times$ the voxel size, or (b) the brick's fill rate was too low, falling back to triangle rasterization instead. It also built a multi-level **LoD octree** and streamed visible bricks out-of-core via an LRU cache.
* **What your renderer does:** Keeps **100% of bricks as voxels**, loads **100% of the finest resolution** into GPU VRAM, and uses no triangle rasterization.
* **Why:** Mixing rasterization or disk paging would confound the pure ray-tracing comparison between RT hardware and software structures.
* **Consequence you must know for your defense:** Because you keep every sparse corner brick (even one with 5 voxels!), **42.2% of primary-grid cells on `lucy-8192` are empty** (40.6M empty out of 96.2M total). Together with 16-bit/32-bit cell padding, this is why your full `lucy-8192` takes **305 MiB (`split`)** vs. Table 1 of the 2012 paper (**~170 MB** for retained bricks + LoD) and Table 2 (**58 MB** for one view at coarse LoD).

#### D1.2 — Why Offline `.voxels` Files?
* **Decision:** Save an encoding-neutral `.voxels` file storing each non-empty brick as:
  * `coordinate` (`uvec3`: brick index on the brick grid)
  * `occupancy` (`std::vector<uint64_t>`: $N^3 / 64$ words = 512 words = 4 KB for a $32^3$ brick; bit $x + N(y + Nz)$ is `1` if filled)
  * `normals` (`std::vector<uint16_t>`: one 16-bit packed normal per `1` bit, in ascending bit order!)
* **Why:** Voxelizing 28M triangles takes minutes; encoding `.voxels` into `brick2012_split` or `bitmask` takes ~0.5–1.5 seconds. Every encoding is guaranteed to start from the exact same voxels, and you can switch encodings/brick sizes live in the window.

#### D1.3 — CPU 3-Axis `sampled` Rule vs. 2012 GPU Depth Peeling (and `conservative`)
Look at [`Renderer/src/voxel/Voxelizer.cpp`](Renderer/src/voxel/Voxelizer.cpp):
1. **Binning (lines 250–292):** Every triangle's 3D bounding box is projected onto brick coordinates, emitting `(brickId << 32) | triangleId` pairs, sorted in parallel. Now every brick owns an independent slice of triangles and can be voxelized in parallel on all CPU cores with zero locks!
2. **`--rule sampled` (`fillSampled`, lines 65–112 — default, matches 2012 paper):**
   * For each of the **3 orthogonal axes** (`axis = 0, 1, 2`, i.e., X, Y, Z):
     * Project the triangle onto the remaining 2D plane `(u, v)`.
     * Test every integer column center `(i + 0.5, j + 0.5)` inside the triangle's 2D bounding box using 2D barycentric signed areas (`wa`, `wb`, `wc`).
     * If inside the triangle, interpolate `depth = (wa*a[axis] + wb*b[axis] + wc*c[axis]) / (wa + wb + wc)`, quantize `k = floor(depth)`, set voxel `(i, j, k)` filled, and add the unit triangle normal to `normalSum[voxel]`.
   * **Why 3 axes?** If you only shoot lines along Z, a vertical wall is seen edge-on (zero 2D area) and disappears, leaving holes. Taking the **union over X, Y, and Z** guarantees a thin (mostly 1-voxel-thick), **watertight** surface!
   * **Why CPU instead of the 2012 paper's GPU depth peeling?** In 2012 they had a 4-core 2008 CPU and a 950M-triangle David mesh, so they used the GTX 680 rasterizer from 3 orthographic views and had to "peel" multiple depth passes because a hardware Z-buffer only stores the front-most layer. Your CPU `fillSampled` executes the **exact same mathematical rule**, except in **64-bit `double` precision**, catching **unlimited overlapping layers** in one pass, and with deterministic shared-edge ordering (`edge(p, q, s) == -edge(q, p, s)` on lines 47–54) so two adjacent triangles can never leave a crack on their shared edge!
3. **`--rule conservative` (`fillConservative`, lines 115–161):**
   * Uses the 3D Separating Axis Theorem (SAT: 3 box axes + 1 triangle normal + 9 edge cross products) to fill **every voxel cube a triangle even barely touches**.
   * **Why keep both rules?** `sampled` matches the 2012 paper (thin, ~98.5% single-voxel height cells on Lucy). `conservative` produces a thicker shell (~2–3 voxels thick per column), creating way more pointer cells and longer RLE runs—great for testing how the 2012 format behaves under thicker surfaces!

#### D1.4 — 16-Bit Octahedral Normals (`OctNormal.cpp`)
* **Problem:** Storing a normal `(nx, ny, nz)` as three 32-bit floats costs **96 bits/voxel**—that would be **680 MB** for Lucy's normals alone!
* **How octahedral encoding works ([`OctNormal.cpp`](Renderer/src/voxel/OctNormal.cpp)):**
  1. Project the unit vector onto the **octahedron** $|x| + |y| + |z| = 1$ by dividing by $|x| + |y| + |z|$ (L1 norm).
  2. Now $(x, y) \in [-1, 1]^2$ covers the upper hemisphere ($z \ge 0$) inside the diamond $|x| + |y| \le 1$.
  3. Fold the lower hemisphere ($z < 0$) outward into the four empty corners of the $[-1, 1]^2$ square:
     ```cpp
     x_folded = (1 - |y|) * signNotZero(x);
     y_folded = (1 - |x|) * signNotZero(y);
     ```
  4. Quantize `x` and `y` from $[-1, 1]$ to unsigned bytes `0..255` and pack into one `uint16_t`: `byte(x) | (byte(y) << 8)`.
* **Worked example:** Take normal `(0, 0, -1)` (pointing straight down):
  * L1 sum = `1.0` → `(x, y) = (0, 0)`, `z < 0` → folds to `(+1, +1)` → bytes `(255, 255)` → `0xFFFF`.
  * Decoding `0xFFFF`: `x = +1, y = +1` → `z = 1 - 1 - 1 = -1` → `fold = max(-(-1), 0) = 1` → `x = 1 - 1 = 0`, `y = 1 - 1 = 0` → normalize `(0, 0, -1)`!
* **Result:** **16 bits/voxel** (6× smaller than float3), uniform precision across the entire sphere, fast branchless decode in [`shaders/common/normals.slang`](Renderer/shaders/common/normals.slang).

#### D1.5 — On-the-Fly Rebricking (`Rebrick.cpp`)
* **How it works:** Suppose `lucy-8192.voxels` was voxelized with $32^3$ bricks, and you press **`B`** to switch to $8^3$ bricks. [`Rebrick.cpp`](Renderer/src/voxel/Rebrick.cpp) cuts each $32^3$ brick into $(32/8)^3 = 64$ sub-bricks (dropping empty ones!). Because a brick's occupancy bits are laid out row-by-row along `x` (`voxelIndex = x + N*(y + N*z)`), each 8-voxel row lies inside one 64-bit word. It extracts the row bits with a shift+mask and uses `std::popcount` on earlier words (`filledBefore`) to copy the exact slice of normals in order. Merging $8^3 \to 32^3$ does the exact reverse.
* **Why:** Switching brick size takes <1 second and uses the **exact same voxels**—zero re-voxelization bias!

> **Hands-on Lab (Chapter 1):**
> 1. Run `build/src/tools/model/Release/thesis_model.exe report --model ../Models/lucy-2048.voxels` and compare its output with `lucy-2048-conservative.voxels`. Watch `voxels`, `pointer` cell count, and `pointer_runs_by_length` jump under `conservative`!
> 2. Open `thesis_renderer.exe`, press **`5`** (voxel cube face shading) and zoom right onto Lucy's face to see the actual discrete voxel cubes. Press **`1`** to see how the 16-bit octahedral normals make those exact cubes look smooth!

> **Check yourself (Chapter 1):**
> 1. *Why do we shoot sampling lines along all 3 axes (X, Y, Z) instead of just one axis?*
> 2. *Why does our `.voxels` file store `normals` as a compact list rather than an $N^3$ array?*
>
> <details><summary>Answers</summary>
> 1. Any triangle nearly parallel to one sampling axis projects to ~0 area on that axis and would leave holes. Unioning X, Y, and Z guarantees every surface orientation is captured cleanly.<br>
> 2. Over 95%+ of voxels inside a $32^3$ surface brick are empty! Storing normals only for filled voxels (indexed by `popcount` of the occupancy bitmask) avoids wasting ~60 KB of empty normals per brick.
> </details>

---

## Chapter 2 — Encodings: `.voxels` → GPU Buffers (Bit-by-Bit)

**Files:** [`Renderer/shared/include/thesis/shared/Brick2012.h`](Renderer/shared/include/thesis/shared/Brick2012.h), [`Renderer/src/encodings/brick2012/ColumnBrick.cpp`](Renderer/src/encodings/brick2012/ColumnBrick.cpp), [`Brick2012Encoding.cpp`](Renderer/src/encodings/brick2012/Brick2012Encoding.cpp), [`Renderer/src/encodings/bitmask/include/thesis/bitmask/BitmaskShared.h`](Renderer/src/encodings/bitmask/include/thesis/bitmask/BitmaskShared.h), [`BitmaskEncoding.cpp`](Renderer/src/encodings/bitmask/BitmaskEncoding.cpp)

### 2.1 The Core Idea of the 2012 Brick Format
A $32^3$ brick has $32{,}768$ voxel slots, but a thin 3D surface slicing through it only touches around **~600 voxels** (about $1.8\%$ of the cube!).  
If you pick the brick's **primary axis** $w \in \{X, Y, Z\}$ closest to the surface's average normal, looking along $w$ makes the surface look like a **2D height map** of size $N \times N$ (`1024` cells for $N=32$):
* The two axes spanning the 2D primary grid are cyclic: $u = (w + 1) \bmod 3$, $v = (w + 2) \bmod 3$.
* Cell index is `index = u + N * v` (from `0` to $N^2 - 1$).
* Along column `(u, v)`, voxels sit at heights `h = 0 .. N-1`:
  * **0 voxels** → `EMPTY` cell
  * **1 voxel** → `HEIGHT` cell (stores `h` directly—no indirection!)
  * **$\ge 2$ voxels** → `POINTER` cell (points into the **indirection buffer**, where consecutive filled voxels are grouped into **RLE runs** `[start, length]`).

### 2.2 Exact Bit Diagrams (Every Single Bit Accounted For)

#### Shared Metadata (`gBrickHeader` at binding 9, `gBrickTable` at binding 10)
* **`BrickModelHeader` (48 bytes):** `origin` (`float3`), `voxelSize` (`float`), `gridSize` (`uint3`), `brickSize` (`N`), `brickCount`, `layout` (`1=inline`, `2=split`), `mipmapLevels` (`0` or `log2(N)-1`).
* **`BrickRecord` (16 bytes per brick, indexed by `primitiveId`):**
  ```text
  word 0: position         [31..30: primary axis (0=X,1=Y,2=Z)] [29..20: bz] [19..10: by] [9..0: bx]
                           (10 bits/axis → up to 1024 bricks per axis = up to 32,768³ voxels at N=32!)
  word 1: cellBase         index of brick's first cell in gBrickCells (= primitiveId * N * N)
  word 2: indirectionBase  index of brick's first 16-bit word in gBrickIndirection
  word 3: attributeBase    (split only) index of brick's first 16-bit normal in gBrickAttributes
  ```
* **`gPrimitiveBounds` (binding 8, 32 bytes per brick):** Tight world-space `Aabb` (`lo.xyz`, `pad`, `hi.xyz`, `pad`) wrapped tightly around the brick's *filled* voxels (`[lo, hi + 1]`). Also read directly by Vulkan's hardware BVH builder (`VkAabbPositionsKHR`)!

#### Layout A — `brick2012_inline` (32-bit cells, matches 2012 paper's inline attribute order)
```text
gBrickCells — ONE 32-bit word per cell (N×N words per brick):
  EMPTY:   [31 ....................... 2 | 1..0: 00]
  HEIGHT:  [31..24: 0 | 23..8: 16-bit normal | 7..2: height (0..31) | 1..0: 01]
  POINTER: [31..2: 30-bit offset into brick's indirection words     | 1..0: 10]

gBrickIndirection — 16-bit words (packed 2 per uint, read with word16()):
  For each POINTER column:
    [run_0] [run_1] ... [run_{k-1} (LAST=1)] [normal_0] [normal_1] ... [normal_{V-1}]

Each 16-bit Run Word:
  [15..13: 0 | 12: LAST bit | 11..6: length - 1 (0..31) | 5..0: start height (0..31)]
```

#### Layout B — `brick2012_split` (16-bit cells, attributes separated into `gBrickAttributes`)
```text
gBrickCells — ONE 16-bit word per cell (packed 2 per uint — HALF the size of inline!):
  EMPTY:   [15 ....................... 2 | 1..0: 00]
  HEIGHT:  [15..8: 0 | 7..2: height (0..31) | 1..0: 01]
  POINTER: [15..2: 14-bit offset into brick's indirection words | 1..0: 10]

gBrickIndirection — 16-bit words per brick:
  First N words (row prefix sums):
    word[v] = total number of HEIGHT cells in rows 0 .. v-1
  Then for each POINTER column (at its 14-bit offset):
    [firstNormalIdx (16-bit)] [run_0] [run_1] ... [run_{k-1} (LAST=1)]

gBrickAttributes — 16-bit normals per brick (ZERO bytes spent on empty cells!):
  [all HEIGHT cell normals in cell order 0..N²-1] [all POINTER column normals in cell order, ascending height]
```

#### Add-On — 2D Min/Max Mipmap (`brick2012_inline_mip`, `brick2012_split_mip`)
```text
gBrickMipmap — 16-bit words, FIXED (N² - 4) / 3 words per brick (340 words = 680 B for N=32):
  Level 1: 16×16 = 256 words (each covers 2×2 columns)
  Level 2:  8×8  =  64 words (each covers 4×4 columns)
  Level 3:  4×4  =  16 words (each covers 8×8 columns)
  Level 4:  2×2  =   4 words (each covers 16×16 columns)   Total = 256+64+16+4 = 340 words!

Each 16-bit Mipmap Cell:
  [15..12: 0 | 11..6: highest voxel (0..31) | 5..0: lowest voxel (0..31)]
  Empty square sentinel: lowest = 63, highest = 0 (0x003F) → lowest > highest!
```
Notice why `BrickRecord` needs **no** `mipmapBase` field: every brick has the exact same `(N*N - 4) / 3` mipmap words, so brick `b` always starts at `b * THESIS_MIP_CELLS_OF_BRICK(N)`!

#### Baseline — `bitmask` (`BitmaskShared.h`)
```text
Columns fixed along X (height w = x, cell (u,v) = (y,z), cell index = y + N*z):
  gBitmaskMasks      N³/32 uint32 words per brick (1024 words = 4096 B for N=32).
                     Bit h of column `cell` is literally the voxel occupancy bit unchanged!
  gBitmaskRowCounts  N uint16 words per brick: filled voxels in rows before row v.
  gBitmaskNormals    16-bit normals, one per filled voxel in ascending bit order.
```

### 2.3 Worked Mini-Example (One Tiny $4 \times 4 \times 4$ Brick, Byte by Byte)
Suppose $N = 4$, primary axis $w = Z$, and row `v = 0` has 4 columns `(u=0..3)`:
* `cell 0` `(0,0)`: empty (0 voxels)
* `cell 1` `(1,0)`: 1 voxel at height `h = 2` with normal `N_a`
* `cell 2` `(2,0)`: 3 voxels at heights `0, 1` and `3` with normals `N_b, N_c, N_d` → **2 RLE runs**: `(start=0, len=2)` and `(start=3, len=1, LAST)`
* `cell 3` `(3,0)`: 1 voxel at height `h = 1` with normal `N_e`

Look how the two layouts pack this exact row:
* **In `brick2012_inline`:**
  * `cells[0] = 0x00000000` (`EMPTY`)
  * `cells[1] = 1 | (2 << 2) | (N_a << 8)` (`HEIGHT`, normal right inside!)
  * `cells[2] = 2 | (0 << 2)` (`POINTER`, indirection offset `0`)
  * `cells[3] = 1 | (1 << 2) | (N_e << 8)` (`HEIGHT`, normal right inside!)
  * `indirection[0..4] = [ run(0, len=2), run(3, len=1, LAST), N_b, N_c, N_d ]`
* **In `brick2012_split`:**
  * `cells[0..3]` (16-bit each!): `[ EMPTY, HEIGHT(2), POINTER(offset=4), HEIGHT(1) ]`
  * `indirection[0..3]` (row prefix sums for rows `v = 0..3`): `[ 0, 2, ... ]` (row 0 has 0 height cells before it; row 1 has 2 height cells before it!)
  * `indirection[4..6]` (for `cell 2` at offset 4): `[ firstNormal=2, run(0, len=2), run(3, len=1, LAST) ]`
  * `attributes[0..4] = [ N_a, N_e, N_b, N_c, N_d ]` (height normals first, then pointer normals!).
  * **How `split` finds `cell 3`'s normal on a hit:** `row = 0` → `indirection[0] = 0` → scan earlier cells in row 0 (`cell 0`: empty, `cell 1`: HEIGHT → +1, `cell 2`: pointer) → index = `1` → `attributes[1] = N_e`!
  * **How `split` finds `cell 2`'s 3rd voxel (`h = 3`) normal on a hit:** read `firstNormal = indirection[4] = 2`, count voxels in earlier runs (`run 0` had length `2` → `voxel = 2`) → `attributes[2 + 2] = N_d`!

### 2.4 Real Memory Breakdown on `lucy-8192` ($N=32$, 56.7M voxels, 93,970 bricks)
From [`Renderer/results/20261121-125025_model_lucy-8192.json`](Renderer/results/20261121-125025_model_lucy-8192.json):

| Encoding | `cells` / `masks` | `attributes` / `normals` | `indirection` / `rowCounts` | `mipmap` | `bounds` + `table` | **Total** | **Bits / voxel** |
|---|---:|---:|---:|---:|---:|---:|---:|
| **`brick2012_split`** | 192.5 MB | 113.5 MB | 9.6 MB | — | 4.5 MB | **305.2 MiB** | **45.1** |
| **`brick2012_split_mip`** | 192.5 MB | 113.5 MB | 9.6 MB | 63.9 MB | 4.5 MB | **366.1 MiB** | **54.1** |
| **`brick2012_inline`** | 384.9 MB | *(in cells/ind)* | 5.9 MB | — | 4.5 MB | **377.0 MiB** | **55.7** |
| **`brick2012_inline_mip`** | 384.9 MB | *(in cells/ind)* | 5.9 MB | 63.9 MB | 4.5 MB | **437.9 MiB** | **64.8** |
| **`bitmask`** | 384.9 MB | 113.5 MB | 6.0 MB | — | 3.8 MB | **484.6 MiB** | **71.7** |

Look at two huge numbers in that table:
1. **`brick2012_split` only beats `bitmask` at $32^3$!** Why? A `bitmask` brick costs $N^3$ bits ($64$ B at $8^3$, $512$ B at $16^3$, $4096$ B at $32^3$), whereas a `brick2012_split` cell grid costs $16 \cdot N^2$ bits ($128$ B at $8^3$, $512$ B at $16^3$, $2048$ B at $32^3$). At $N=8$, $N^3 < 16 N^2$! At $N=16$, $N^3 = 16 N^2$ (tie!). Only at $N=32$ does $16 N^2$ become half of $N^3$!
2. **42.2% of `cells` are empty** (40.6M empty, 54.7M height, 0.83M pointer). That's ~78 MiB of empty cells in `split` and ~155 MiB in `inline`!

> **Hands-on Lab (Chapter 2):**
> Open `thesis_renderer.exe` on `lucy-2048`, open the **Memory** tab at the bottom, and press **`B`** (cycles brick size $8 \to 16 \to 32$) and **`E`** (cycles encodings). Watch the crossover where `bitmask` is smaller than `brick2012` at $8^3$, ties at $16^3$, and loses at $32^3$! Press **`9`** to see the cell kinds on Lucy (almost all green = `HEIGHT`).

> **Check yourself (Chapter 2):**
> 1. *Why is `bitmask` smaller than `brick2012_split` at brick size 8, roughly tied at 16, and much bigger at 32?*
> 2. *In `brick2012_split`, why are 9 out of 16 bits unused in every `HEIGHT` cell?*
>
> <details><summary>Answers</summary>
> 1. Occupancy bits scale as $N^3$ (1 bit/voxel), while `split`'s 2D primary grid scales as $16 N^2$ (16 bits/column). $N^3 < 16 N^2$ when $N < 16$, equal at $N = 16$, and $2\times$ larger at $N = 32$.<br>
> 2. A height for $N=32$ only needs 5 bits (0..31) plus 2 bits for cell kind = 7 bits, leaving 9 unused bits. Those bits exist in the 16-bit word so `POINTER` cells can store a 14-bit indirection offset (up to 16,383 words per brick) and keep clean 16-bit GPU alignment.
> </details>

---

## Chapter 3 — Inside One Brick: Ray Intersection Math & Mipmap Skipping

**Files:** [`Renderer/shaders/common/brick2012.slang`](Renderer/shaders/common/brick2012.slang), [`brick2012_inline.slang`](Renderer/shaders/common/brick2012_inline.slang), [`brick2012_split.slang`](Renderer/shaders/common/brick2012_split.slang), [`brick2012_mipmap.slang`](Renderer/shaders/common/brick2012_mipmap.slang), [`Renderer/shaders/primitives/bitmask/primitive.slang`](Renderer/shaders/primitives/bitmask/primitive.slang), [`Renderer/shaders/common/closest.slang`](Renderer/shaders/common/closest.slang)

### 3.1 Step 1 — Local Brick Coordinates & The Slab Test
Suppose a tracer hands `intersectBrick` a candidate brick `primitiveId`.
1. Read `brick.position` → unpack brick grid coordinate `(bx, by, bz)` and primary axis `axisW`.
2. Transform the ray into **voxel coordinates** where the brick is $[0, N]^3$ and every voxel has side length `1`:
   ```hlsl
   origin    = (ray.origin - brickOrigin) / voxelSize;
   direction = ray.direction / voxelSize;
   ```
   **Subtle trick:** Because *both* `origin` and `direction` are divided by `voxelSize`, `origin + t * direction` reaches the same physical point at the **exact same world-space distance `t`**! You never have to convert `t` back.
3. **Slab Test against tight AABB (`lo`, `hi`):**  
   A 3D box is the intersection of 3 axis slabs (`[lo.x, hi.x]`, `[lo.y, hi.y]`, `[lo.z, hi.z]`). For each axis, compute `tA = (lo - origin) / dir` and `tB = (hi - origin) / dir`.
   * The ray enters the box at `tEnter = max(ray.tMin, min(tA, tB) across all 3 axes)` — and whichever axis won that `max` tells us `enterAxis` (which face the ray came in through!).
   * The ray leaves the box at `tExit = min(ray.tMax, max(tA, tB) across all 3 axes)`.
   * If `tEnter > tExit`, the ray misses the tight box → `return false` immediately!

### 3.2 Step 2 — 2D DDA Across the Primary Grid (Without Mipmap)
Now project the ray onto the 2D floor `(u, v)` of the primary grid:
* `step = (+1 or -1)` along `u` and `v`, depending on the sign of `grid.direction`.
* Start at `cell = clamp(floor(grid.origin + tEnter * grid.direction), loCell, hiCell - 1)`.
* Track `tFar.x` (distance where the ray crosses the next vertical border along `u`) and `tFar.y` (distance where it crosses the next horizontal border along `v`), always computed by one formula:
  ```hlsl
  crossing(k, border) = (float(border) - grid.origin[k]) * grid.inverse[k];
  ```

In each loop iteration:
1. The ray stays inside the current column from `tIn` to `tOut = min(tFar.x, tFar.y, tExit)`.
2. Compute the ray's height at entry and exit:
   ```hlsl
   wIn  = originW + tIn  * directionW;
   wOut = originW + tOut * directionW;
   ```
3. **Test the column (`ColumnPass::meets(bottom, top)`):**
   Imagine a filled voxel (or RLE run) as a vertical bar spanning `[bottom, top]` inside this column:
   * **Case 1 — Passes completely above or below:** `max(wIn, wOut) < bottom || min(wIn, wOut) > top` → **Miss!**
   * **Case 2 — Already inside `[bottom, top]` at `tIn`:** `wIn >= bottom && wIn <= top` → **Hit through the SIDE of the column at `t = tIn`!** Face axis = `sideAxis` (the border we just crossed to enter this column).
   * **Case 3 — Enters from below (`wIn < bottom`) or above (`wIn > top`) and crosses into the span before `tOut`:** **Hit through the BOTTOM or TOP face (`axisW`)** at:
     ```hlsl
     t = clamp(((wIn < bottom ? bottom : top) - originW) / directionW, tIn, tOut);
     ```
   * **For a `HEIGHT` cell:** One call to `pass.meets(h, h + 1)`.
   * **For a `POINTER` cell:** Loop over the column's RLE runs (`word16(gBrickIndirection, firstRun + run)`), calling `pass.meets(runBottom, runTop)` for each run and keeping the smallest `runT` (important because runs are stored ascending by height, while a downward-sloping ray hits the *highest* run first!). Stop when `THESIS_RUN_LAST_BIT` is set.
   * **Early exit:** If any voxel/run in this column hit, **stop immediately and return `true`!** Since columns are visited strictly front-to-back, no later column can be closer.
4. **Step to the next column:**
   * Pick whichever border comes first: `k = (tFar.x < tFar.y) ? 0 : 1`.
   * Advance `cell[k] += step[k]`. If outside `[loCell, hiCell)`, return miss.
   * Update `tFar[k] = grid.farBorder(k, cell, 0)`, set `tIn = tOut`, `sideAxis = (k == 0 ? axisU : axisV)`.

#### Worked Numerical Trace (2D DDA)
Suppose `grid.origin = (0.2, 0.5)`, `grid.direction = (1.0, 0.5)` (moving +u, +v), `originW = 5.0`, `directionW = -1.0` (descending in height), `tEnter = 0.0`, `cell = (0, 0)`:
* Far borders of `(0, 0)`: `u = 1` at `tFar.x = (1 - 0.2)/1.0 = 0.8`; `v = 1` at `tFar.y = (1 - 0.5)/0.5 = 1.0`.
* **Iter 0 — cell `(0, 0)`:** `tIn = 0.0, tOut = 0.8` → height drops from `wIn = 5.0` to `wOut = 4.2`. Suppose cell `(0,0)` has height voxel `2` (`[2, 3]`). `min(5.0, 4.2) = 4.2 > 3.0` → **Miss!** Cross `u = 1` (`k = 0`) → `cell` becomes `(1, 0)`, `tFar.x` updates to `(2 - 0.2)/1.0 = 1.8`.
* **Iter 1 — cell `(1, 0)`:** `tIn = 0.8, tOut = min(1.8, 1.0) = 1.0` → height `[4.2, 4.0]`. Suppose cell `(1,0)` has height voxel `3` (`[3, 4]`). `min(4.2, 4.0) = 4.0 <= 4.0` → **Hit top face (`+w`) at `t = (4.0 - 5.0)/(-1.0) = 1.0`!** Return immediately!

### 3.3 Step 3 — How the 2D Min/Max Mipmap Walk Works (`brick2012.slang` lines 282–423)
When an encoding has a mipmap (`topLevel = 4` for $N=32$), the **exact same loop** now operates on a square of size $2^{\text{level}} \times 2^{\text{level}}$ cells instead of always $1 \times 1$:

```text
Start at level = topLevel (e.g. 4 → 16×16 square containing `cell`):
  ┌───────────────────────────────────────────────────────────┐
  │ Is level > 0?                                             │
  │  YES: Read [lowest, highest] for square (cell >> level).  │
  │       Does ray pass completely below lowest or above      │
  │       highest+1 while crossing this 2^L×2^L square?       │
  │         • NO (may hit): level -= 1, recompute tFar,       │
  │                         `continue` (stay at same tIn!)    │
  │         • YES (skip!):  Fall through to "Leave square"    │
  │                         and jump over ALL 2^L×2^L cells!  │
  │  NO (level == 0):                                         │
  │       Test the single column (same height/run code).      │
  └───────────────────────────────────────────────────────────┘
  Leave the square across nearer border k:
    • Move next[k] just past the square's far side along k.
    • If level > 0, compute which row/col along the OTHER axis j
      the ray reached when exiting (two tiny correction loops
      guarantee the EXACT same cell a 1×1 DDA would reach!).
    • Ascend to largest aligned square starting at that border:
        level = min(firstbithigh(cell[k] ^ next[k]), topLevel)
```

**Why does `firstbithigh(cell[k] ^ next[k])` magically give the exact ascent level?**  
Work an example! Suppose you step along `u` from `cell.x = 7` (`00111₂`) to `next.x = 8` (`01000₂`):
* `7 ^ 8 = 00111₂ ^ 01000₂ = 01111₂` → highest differing bit is **bit 3** (`2³ = 8`)! Sure enough, `8` is the exact start of an aligned $8 \times 8$ square (`8..15`)!
* Now suppose you step from `8` (`01000₂`) to `9` (`01001₂`): `8 ^ 9 = 00001₂` → highest differing bit is **bit 0** (`2⁰ = 1`) — you're in the middle of a $2\times 2$ square, so you stay at `level = 0`!
* Step from `9` (`01001₂`) to `10` (`01010₂`): `9 ^ 10 = 00011₂` → **bit 1** (`2¹ = 2`) — aligned $2\times 2$ square (`10..11`)!

It's a classic bit-twiddling gem: the highest bit that flips across an integer boundary is *always* the largest power-of-two block aligned to that boundary.

### 3.4 Deferred Normal Lookup (`ClosestHit::finish()` in `closest.slang`)
Notice that `intersectBrick` **never touches `gBrickAttributes`** and **never runs `SplitLayout`'s row scan**! It only packs `hit.detail = cellIndex | (voxelHeight << 10)`.  
Only *after* the outer tracer finishes searching all bricks and knows the final winning `primitive`, `ClosestHit::finish()` calls `primitiveAttributes(primitive, hit, work)` **once per hitting ray**:
* `InlineLayout`: if `HEIGHT` cell, extract bits `8..23` in 1 shift; if `POINTER`, skip `runCount` run words and read `word16(gBrickIndirection, firstRun + runCount + voxel)`.
* `SplitLayout`: if `HEIGHT` cell, read `rowCount = word16(gBrickIndirection, brick.indirectionBase + row)` and loop `earlier = row*N .. index-1` counting `HEIGHT` cells in that row (up to 31 iterations!), then read `gBrickAttributes`.
* `bitmask`: read `rowCount`, loop `earlier = row*N .. index-1` adding `countbits(columnBits(...))`, plus `countbits(bits & ((1u << height) - 1u))`, then read `gBitmaskNormals`.

### 3.5 How `bitmask` Tests a Column Without Any Loops (`bitmask/primitive.slang`)
In `bitmask`, each column along X is a single 32-bit integer `bits` (bit `h` = 1 if voxel `h` is filled). Inside the same 2D DDA loop:
1. Convert the ray's `[wLow, wHigh]` interval to integer voxel range `[hFirst, hLast]`.
2. Build a bitmask of bits `hFirst .. hLast` (`bitsFromTo`) and bitwise-AND: `touched = bits & bitsFromTo(hFirst, hLast)`.
3. If `touched == 0` → **Miss in 3 ALU instructions!**
4. If `touched != 0`:
   * If the entry voxel `floor(wIn)` is set → hit through column side at `t = tIn`.
   * Otherwise pick the first set bit in ray direction: `directionW > 0 ? firstbitlow(touched) : firstbithigh(touched)` → hit bottom/top face!

Zero indirection fetches, zero run loops, uniform control flow across all columns!

> **Hands-on Lab (Chapter 3):**
> 1. Open `thesis_renderer.exe`, press **`E`** until `brick2012_inline_mip` is active, and press **`=`** (*Largest mipmap square skipped*). You will literally see red ($32\times 32$ / $16\times 16$), orange, yellow, green, and blue regions showing where mipmap jumps fired!
> 2. Right-click a pixel near Lucy's edge, press **`V`** (side view), and step with the **Right Arrow key**. Watch the ray log list every `mipmap` square (with its `[low, high]` and `skipped` vs `down`), every `cell`, every `run`, and the final `voxel hit`.

> **Check yourself (Chapter 3):**
> 1. *Why do we divide both `ray.origin - brickOrigin` and `ray.direction` by `voxelSize` before the brick DDA?*
> 2. *In `brick2012.slang`, why must the pointer-cell run loop check ALL runs in the column instead of stopping at the first run that intersects?*
>
> <details><summary>Answers</summary>
> 1. Scaling both origin and direction by `1 / voxelSize` puts the brick in unit voxel coordinates $[0, N]^3$ while preserving the exact world-space meaning of distance `t`—so `hit.t` needs no rescaling.<br>
> 2. Runs are stored in ascending height order (`0..31`). If a ray travels *downward* (`directionW < 0`), it hits a higher run *before* a lower run, so the loop must test all runs in that column and keep the minimum `runT`.
> </details>


---

## Chapter 4 — How GPUs Execute Rays: Memory Floor, Warps & Ray Order

**Files:** [`Renderer/src/core/include/thesis/core/GpuTypes.h`](Renderer/src/core/include/thesis/core/GpuTypes.h), [`Renderer/src/workloads/shaders/camera_rays.slang`](Renderer/src/workloads/shaders/camera_rays.slang), [`Renderer/shared/include/thesis/shared/RayOrder.h`](Renderer/shared/include/thesis/shared/RayOrder.h)

To explain *any* number in your benchmark tables to a professor, you need **three concrete hardware mental models** of your RTX 4070 Laptop GPU (Ada Lovelace, 8 GB GDDR6, 32 MB L2 cache, 32-thread warps, ~256 GB/s peak VRAM bandwidth).

### 4.1 Model 1 — The Decoupled Ray Buffer & Why `null` Takes ~0.44 ms
Look at the exact structs in [`GpuTypes.h`](Renderer/src/core/include/thesis/core/GpuTypes.h):

```text
Ray (32 bytes, std430):
  [0..11: origin (float3)] [12..15: tMin (float)] [16..27: direction (float3)] [28..31: tMax (float)]

Hit (16 bytes, std430):
  [0..3: t (float)] [4..7: primitive (uint, 0xFFFFFFFF=miss)] [8..11: face (0..5)] [12..15: attributes]
```

At $1920 \times 1080 = 2{,}073{,}600$ rays per frame:
* `gRays` read by tracer = $2{,}073{,}600 \times 32\text{ B} = \mathbf{66.35\text{ MB}}$
* `gHits` written by tracer = $2{,}073{,}600 \times 16\text{ B} = \mathbf{33.18\text{ MB}}$
* **Total mandatory VRAM traffic per trace = $99.53\text{ MB}$** (larger than the 32 MB L2 cache, so it *must* go to GDDR6 VRAM!).

Now do the physics math:
$$\frac{99.53\text{ MB}}{\approx 225\text{ GB/s achievable GDDR6 bandwidth}} \approx \mathbf{0.44\text{ ms}}$$

**That is literally where the `null` tracer's `0.44 ms` comes from!** It is hitting ~88% of your laptop GPU's peak memory bandwidth just reading rays and writing misses.

* **Why not generate camera rays inside each tracer to save that 0.44 ms?**
  1. **Fairness:** Every tracer gets the exact same floating-point rays in VRAM.
  2. **Extensibility:** Secondary workloads (Ambient Occlusion, shadow rays, diffuse bounces) are *already* stored in ray buffers in real wavefront path tracers. Keeping the ray buffer lets you plug new workloads into `src/workloads/` with zero changes to any tracer.

### 4.2 Model 2 — SIMT Warps & Divergence (Why One Slow Ray Hurts 31 Neighbors)
An NVIDIA GPU does **not** run 2 million independent threads. It groups every **32 consecutive threads** (`rayIndex = 0..31`, `32..63`, ...) into a **warp** that executes **one instruction at a time in lockstep** (SIMT — Single Instruction, Multiple Threads).

Think of a warp as a row of 32 runners tied together at the finish line:
* If 31 rays hit Lucy on their 1st column and finish in 20 cycles, while **1 grazing ray** skims Lucy's wing and walks 400 columns taking 3,000 cycles, **all 31 finished lanes sit idle for 2,980 cycles** waiting for that 1 ray!
* If 16 rays in a warp are at `level > 0` (mipmap check) and 16 rays are at `level == 0` (column test) inside `if (hasMipmap && level > 0) ... else ...`, the GPU runs the `if` branch with 16 lanes masked off, *then* runs the `else` branch with the other 16 lanes masked off—**serializing both halves!**

This is exactly what your **`warp_use`** metric measures (`RayWorkSummary.cpp`):
$$\text{warp\_use} = \frac{\sum_{\text{all rays}} \text{work}(r)}{\sum_{\text{all warps } w} 32 \times \max_{r \in w} \text{work}(r)}$$
* `warp_use = 1.00 (100%)` → all 32 rays in every warp did identical work (zero idle lanes!).
* `warp_use = 0.30 (30%)` → on average, **70% of each warp sat idle** waiting for its slowest ray!

### 4.3 Model 3 — Ray Order (`rows` vs. `8×4 tiles`) & Cache Lines
Every tracer reads `gRays[threadId.x]` linearly. [`RayOrder.h`](Renderer/shared/include/thesis/shared/RayOrder.h) controls which 32 screen pixels sit next to each other in `gRays`:

```text
ROWS (--ray-order rows):  one warp = 32×1 strip
  [ 0  1  2  3  4  5  6  7  8  9 10 ... 31 ]   ← wide horizontal spread!

TILES (--ray-order tiles): one warp = 8×4 compact rectangle
  [  0  1  2  3  4  5  6  7 ]
  [  8  9 10 11 12 13 14 15 ]   ← 4× tighter horizontal spread,
  [ 16 17 18 19 20 21 22 23 ]     rays hit the same brick & same
  [ 24 25 26 27 28 29 30 31 ]     128-byte L1/L2 cache lines!
```

* **What your own data proved** ([`results/20261120-233107_ray_order/table.md`](Renderer/results/20261120-233107_ray_order/table.md)): Switching `rows → tiles` changes **zero** algorithmic counters (`cells`, `brick tests`, `structure steps` stay identical to 2 decimal places!), yet cuts trace time by **17%–30%** on close-up views (e.g., `software_octree` on `lucy-8192` close drops from **1.820 ms → 1.425 ms**; `hardware` on `lucy-2048` close drops from **0.823 ms → 0.617 ms**).
* **Why `rows` is still kept as default:** Having both as an explicit toggle proves how sensitive each tracer is to warp coherence—and prevents accidental bias.

> **Hands-on Lab (Chapter 4):**
> Open `thesis_renderer.exe` on `lucy-2048`, press **`6`** (cells visited), zoom close, then toggle **Per warp, largest in the warp** on and off. Switch **Ray order** between `rows` and `tiles` while **Per warp** is on—you will literally *see* horizontal 32-pixel streaks (`rows`) turn into tight $8\times 4$ blocks (`tiles`), and watch `warp_use` climb in the *Work per ray* tab!

> **Check yourself (Chapter 4):**
> 1. *Why do `rows` and `tiles` report the exact same `mean cells` and `mean structure steps`, yet run at very different speeds?*
> 2. *What does `warp_use = 0.40` mean in plain English?*
>
> <details><summary>Answers</summary>
> 1. Both trace the exact same 2,073,600 rays, so per-ray algorithmic work is identical. `tiles` simply packs more coherent 2D neighbors into each 32-thread warp, reducing warp tail-waiting (divergence) and improving L1/L2 cache hit rates.<br>
> 2. Across the whole frame, 60% of thread-step capacity in active warps was wasted idle waiting for slower rays in the same 32-ray warp to finish.
> </details>

---

## Chapter 5 — The 8 Tracers: Hardware BVH, RT Pipelines, SER & Software Structures

**Folders:** [`Renderer/src/tracing/`](Renderer/src/tracing/), [`Renderer/src/tracers/`](Renderer/src/tracers/)

All 8 tracers plug into `tracing::ITracer`. Let's walk through **how each search structure is built in memory** and **how each shader walks it**.

### 5.1 The Shared Hardware BVH (`tracing::BoxBvh`)
All four `hardware*` tracers share [`Renderer/src/tracing/BoxBvh.cpp`](Renderer/src/tracing/BoxBvh.cpp):
1. `core::Aabb` is laid out so its first 6 floats match Vulkan's `VkAabbPositionsKHR` (`minX, minY, minZ, maxX, maxY, maxZ`) at 32-byte stride—checked with `static_assert(offsetof(...))`.
2. Vulkan builds a **BLAS** (Bottom-Level Acceleration Structure) directly from `scene.primitiveBounds` on the GPU using `VK_GEOMETRY_TYPE_AABBS_KHR`, `VK_GEOMETRY_OPAQUE_BIT_KHR`, and `PREFER_FAST_TRACE`.
3. A single-instance **TLAS** (Top-Level Acceleration Structure) wraps that BLAS with an identity matrix.
4. **Build cost on `lucy-8192` ($32^3$, 93,970 bricks):** **0.5 ms on GPU**, **3.36 MiB** VRAM. (Even at $8^3$ with **1,457,801 bricks**, the GPU builds the BLAS in **6 ms** and uses **52 MiB**!)

---

### 5.2 Tracer 1 — `hardware` (Vulkan `RayQuery` in Compute)
**File:** [`Renderer/src/tracers/hardware/shaders/trace_hardware.slang`](Renderer/src/tracers/hardware/shaders/trace_hardware.slang) (only 56 lines!)

```hlsl
RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
query.TraceRayInline(gScene, RAY_FLAG_NONE, 0xFF, desc);
while (query.Proceed()) {
    if (query.CandidateType() == CANDIDATE_PROCEDURAL_PRIMITIVE) {
        if (closest.test(ray, query.CandidatePrimitiveIndex()))
            query.CommitProceduralPrimitiveHit(closest.t);  // shrinks hardware tMax!
    }
}
gHits[rayIndex] = closest.finish();
```

* **How it executes:** Runs as an ordinary 64-thread compute shader (`[numthreads(64,1,1)]`). Each call to `query.Proceed()` hands control to the **RT Core** to traverse NVIDIA's hidden hardware BVH until it intersects a brick's `Aabb`. The RT core pauses and hands back `CandidatePrimitiveIndex()`. Your shader runs `closest.test()` (the brick DDA). If it finds a closer voxel hit at `closest.t`, `CommitProceduralPrimitiveHit(closest.t)` tells the RT core to **prune every BVH branch farther than `closest.t`**.
* **Why `hardware` is currently fastest (`1.085 ms` on `lucy-8192` close, `split`):** Zero ray-tracing pipeline dispatch overhead, zero shader-binding-table indirection, full hardware BVH acceleration.
* **Subtle quirk to know:** Because NVIDIA's wide BVH (internally an N-ary tree) doesn't guarantee strict binary front-to-back ordering across all child boxes, `hardware` tests **1.92 bricks/hit** vs. `software_bvh`'s **1.51 bricks/hit**—yet still runs 2× faster thanks to fixed-function silicon!

---

### 5.3 Tracer 2 — `hardware_pipeline` (`vkCmdTraceRays` — OptiX Execution Model)
**Files:** [`HardwarePipelineTracer.cpp`](Renderer/src/tracers/hardware_pipeline/HardwarePipelineTracer.cpp), [`pipeline_stages.slang`](Renderer/src/tracers/hardware_pipeline/shaders/pipeline_stages.slang), [`trace_pipeline.slang`](Renderer/src/tracers/hardware_pipeline/shaders/trace_pipeline.slang)

Instead of a single compute shader calling `Proceed()`, Vulkan splits the ray across **four separate shader stages** connected via a **Shader Binding Table (SBT)** and a small `Payload` struct (`Hit`):
1. **`rayGeneration`:** reads `gRays[rayIndex]`, calls `TraceRay(gScene, ..., payload)`.
2. **`intersectBrick` (intersection shader):** called by hardware for every candidate AABB; runs `closest.test()` and calls `ReportHit(closest.t, 0, primitiveHit)`.
3. **`closestHit`:** called **once** after traversal finishes on the winning primitive; runs `closest.finish()` to fetch the normal!
4. **`miss`:** empty (payload already initialized to miss).

* **Why include this if `RayQuery` already uses the exact same BVH?**
  1. This is the exact execution model of **OptiX** (so it directly tests whether the RT pipeline driver scheduler beats inline compute).
  2. It is required to test **SER (Shader Execution Reordering)**!
* **Observation (`lucy-8192` close, `split`):** `hardware_pipeline` takes **1.578 ms** vs. `hardware`'s **1.085 ms**—on coherent primary rays, the extra stage transitions, SBT dispatch, and payload spilling hurt.

---

### 5.4 Tracers 3 & 4 — `hardware_pipeline_reorder_hit` & `hardware_pipeline_reorder_box` (SER)
**File:** [`Renderer/src/tracers/hardware_pipeline/shaders/trace_pipeline_reorder.slang`](Renderer/src/tracers/hardware_pipeline/shaders/trace_pipeline_reorder.slang)

**What is SER (`VK_NV_ray_tracing_invocation_reorder`)?**  
On Ada Lovelace (RTX 40-series, including your RTX 4070 Laptop!), NVIDIA added hardware support to **dynamically shuffle/repack threads across warps mid-shader** via `ReorderThread(...)`. If 32 incoherent rays hit 32 different bricks, SER sorts them so threads hitting the **same brick** are packed into the same warp!  
*(Why `NV` instead of cross-vendor `EXT`? The pinned vcpkg Vulkan headers v309 only know `NV`, so the build passes `spvShaderInvocationReorderNV` to Slang.)*

You have **two** SER tracers—designed as a scientific control + test pair:

#### `hardware_pipeline_reorder_hit` (The Control)
```hlsl
HitObject hitObject = HitObject.TraceRay(...);  // brick tests ALREADY happened inside here!
ReorderThread(hitObject);                       // regroups hits vs. misses after the fact
HitObject.Invoke(gScene, hitObject, payload);   // runs closestHit (normal lookup) or miss
```
* **Surprising discovery on `lucy-8192` close, `split`:** Even though brick tests ran *before* reordering, `reorder_hit` dropped time from **1.578 ms → 1.312 ms (−17%)**! Why? Because 76% of rays miss, and the 24% that hit run `SplitLayout`'s row-scanning normal lookup in `closestHit`—compacting hitting rays into dense warps before `closestHit` eliminates 76% idle lanes during normal lookup!

#### `hardware_pipeline_reorder_box` (Regrouping *Before* the Brick Test!)
```hlsl
float start = ray.tMin;
while (start < closest.t) {
    desc.TMin = start;  desc.TMax = closest.t;
    HitObject box = HitObject.TraceRay(...);     // runs tiny intersectBox ONLY (no brick test!)
    if (!box.IsHit()) break;
    uint primitive = box.GetPrimitiveIndex();
    ReorderThread(box, primitive, 16);           // regroup rays by brick ID (low 16 bits)!
    BoxExit exit = box.GetAttributes<BoxExit>();
    closest.test(ray, primitive);                // NOW run brick DDA side-by-side!
    start = exit.t;                              // if missed inside brick, resume after box exit
}
```
* **What happened on `lucy-8192` close, `split`:** Dropped `hardware_pipeline` from **1.578 ms → 1.183 ms (−25%)**, AND dropped brick tests from **1.92 → 1.50** (matching `software_bvh`'s strict front-to-back optimality because `intersectBox` always finds the *closest* box entry first!).
* **Why `reorder_box` MUST refuse scenes with overlapping boxes (`findBoxOverlap` in `prepare()`):**  
  Look at this 1D counterexample along a ray:
  ```text
  Box A:  [==================]          enters at t=1, exits at t=10
  Box B:        [====]                  enters at t=3, exits at t=6 (nested inside A!)
  ```
  `TraceRay` finds Box A first (`enter = 1`, `exit = 10`). Suppose the ray misses the voxels inside Box A and advances `start = exit.t = 10` — **it just jumped completely over Box B (`t = 3..6`) and missed a real hit!**  
  For voxel bricks, every brick lives inside its own disjoint $N^3$ grid cell, so brick AABBs **never overlap**—making `reorder_box` 100% exact on voxel models (and `prepare()` proves disjointness before running!). Also notice `exit > ray.tMin` strictly in `testBox()` ([`pipeline_stages.slang`](Renderer/src/tracers/hardware_pipeline/shaders/pipeline_stages.slang#L109)) so a ray resuming right at `start = exit.t` never re-hits the same box in an infinite loop!

---

### 5.5 Tracer 5 — `software_grid` (Uniform 3D Grid + 3D DDA)
**Files:** [`UniformGrid.cpp`](Renderer/src/tracers/software_grid/UniformGrid.cpp), [`trace_software_grid.slang`](Renderer/src/tracers/software_grid/shaders/trace_software_grid.slang)

* **Memory layout (CSR — Compressed Sparse Row):**
  * `gGridCells`: flat 3D array of `size.x * size.y * size.z + 1` `uint` offsets (one per brick cell, **including empty cells**!).
  * `gGridItems`: flat list of primitive IDs. Cell `c`'s bricks are `gGridItems[gGridCells[c] .. gGridCells[c + 1])`.
  * Built in linear time via counting sort (2 passes).
* **Traversal:** Standard Amanatides & Woo 3D DDA stepping cell-by-cell (`tNext.x/y/z`, `tDelta.x/y/z`), stopping as soon as `closest.t <= tLeave`.
* **Why it has `kMaxGridCells = 2^26` (67M cells = 256 MiB):** A uniform grid stores every empty cell in the bounding volume—scaling as $O(R^3)$ even though a surface only occupies $O(R^2)$ cells! On `lucy-8192` at $8^3$ bricks ($600 \times 1024 \times 344 = 211\text{M}$ cells), `prepare()` cleanly refuses with `UnsupportedScene`. Even when it fits ($16^3$ bricks: 102 MiB!), rays waste **166 steps** walking empty air (**7.35 ms** vs. `hardware`'s **0.92 ms**!).

---

### 5.6 Tracer 6 — `software_octree` (Sparse Octree with Level Stack)
**Files:** [`OctreeShared.h`](Renderer/src/tracers/software_octree/include/thesis/tracers/software_octree/OctreeShared.h), [`Octree.cpp`](Renderer/src/tracers/software_octree/Octree.cpp), [`trace_software_octree.slang`](Renderer/src/tracers/software_octree/shaders/trace_software_octree.slang)

* **How it is built (`Octree.cpp`):**
  1. Round the longest grid side up to a power of two $2^{\text{depth}}$ (max `depth = 10` → $1024^3$ brick cells).
  2. Compute the 3D **Morton code** (Z-order bit interleaving: bit $i$ of $x, y, z$ go to bits $3i, 3i+1, 3i+2$) for every brick cell and sort by Morton code. Now every octree cube is a contiguous `[begin, end)` slice!
  3. Recursively allocate **tiles of 8 consecutive 32-bit words** (one word per octant child):
     ```text
     Octree Node Word (32 bits):
       [31..30: kind]  [29..0: 30-bit payload]
         00 = EMPTY     (entire 2^L×2^L×2^L empty cube collapsed into ONE word!)
         01 = INTERIOR  (payload = child tile index; its 8 children sit at gOctreeNodes[tile*8 + 0..7])
         10 = SINGLE    (leaf cell with 1 brick: payload = primitiveId directly — no item buffer read!)
         11 = LIST      (leaf cell with >1 primitives: payload = start index in gOctreeItems)
     ```
  * **Memory magic:** On `lucy-8192` ($32^3$ bricks), the entire octree is only **0.92 MiB** (vs. `grid` 12.96 MiB, `bvh` 5.74 MiB, `hardware` BLAS 3.36 MiB!) and builds in **~6 ms**!

* **How it is walked (`trace_software_octree.slang`):**
  1. **Descend** from `(tile, level)` down to the first non-`INTERIOR` node containing `cell`, saving `tiles[level] = tile` in a tiny 10-uint register array as you go down.
  2. If `SINGLE` or `LIST`, test the brick(s). (If `EMPTY`, skip immediately!)
  3. Find `tLeave` (nearest of the 3 far faces of the current $2^{\text{level}}$ cube) and `leaveAxis`. If `closest.t <= tLeave`, **done!**
  4. Step `next` across `leaveAxis` into the adjacent cell.
  5. **Lowest Common Ancestor Jump (no root restart!):**
     ```hlsl
     uint differ = uint((cell.x ^ next.x) | (cell.y ^ next.y) | (cell.z ^ next.z));
     level = uint(firstbithigh(differ));
     tile  = tiles[level];
     ```
     *Why this beats the 2012 paper's stackless walk:* Reichl et al. (2012) restarted from the root on every step; keeping 10 `uint`s in registers jumps straight to the lowest ancestor cube shared by `cell` and `next`!
  * **Result:** Fastest of your software tracers (**1.88 ms** on `lucy-8192` close, `split`—and **1.43 ms** with `tiles` ray order!).

* **Why does `software_octree` report `2.67` brick tests vs. `software_bvh`'s `1.51`?**  
  Because octree leaves are **full cubic $N^3$ grid cells** (not tight brick AABBs!). When a ray grazes the empty corner of a cubic brick cell, the octree invokes `closest.test()`—which increments `primitiveTests` even though `intersectBrick`'s tight AABB slab test immediately rejects it on line 252!

---

### 5.7 Tracer 7 — `software_bvh` (16-Bin SAH Binary BVH)
**Files:** [`Bvh.cpp`](Renderer/src/tracers/software_bvh/Bvh.cpp), [`trace_software_bvh.slang`](Renderer/src/tracers/software_bvh/shaders/trace_software_bvh.slang)

* **Memory layout (`BvhNode`, 32 bytes each — two sibling children sit side-by-side at `child` and `child + 1`):**
  ```text
  [0..11: lo (float3)] [12..15: child (uint)] [16..27: hi (float3)] [28..31: primitive (0xFFFFFFFF=inner)]
  ```
* **How it is built (`Bvh.cpp` — 16-bin Surface Area Heuristic):**
  At each node, test 3 axes × 15 split planes (16 spatial bins of primitive centers), picking the split minimizing the **Surface Area Heuristic (SAH)** cost:
  $$\text{Cost} = \text{HalfArea}(B_{\text{left}}) \cdot N_{\text{left}} + \text{HalfArea}(B_{\text{right}}) \cdot N_{\text{right}}$$
  *(Intuition: the probability a random ray hits a bounding box is proportional to its surface area, so minimizing $\text{Area} \times \text{Count}$ minimizes expected ray work!)*
  * **Build cost:** Single-threaded CPU build takes ~60–100 ms at $32^3$ (94k bricks) and ~1.1 s at $8^3$ (1.46M bricks). Memory is `5.74 MiB` at $32^3$ ($2N - 1$ nodes × 32 B).
* **How it is walked (`trace_software_bvh.slang`):**
  * At an inner node, test **both** children (`first` and `second`) with `boxEntry(...)`.
  * If both hit: descend immediately into the **nearer** child (`entryFirst <= entrySecond`) and push the **farther** child `(nodeIdx, entryDist)` onto a per-thread stack (`stackNode[64]`, `stackEntry[64]`).
  * When popping from the stack, skip any node with `stackEntry[i] >= closest.t`!
* **Why `software_bvh` tests the fewest bricks (`1.46–1.51`) yet loses to `software_octree` (`2.37 ms` vs `1.88 ms`):**  
  A binary tree over 94k bricks is ~17 levels deep, costing **51.8 node steps** (two 32-byte node reads + two slab tests per inner node, plus stack traffic), whereas the octree's 8-way branching only takes **30.7 cheap 4-byte node reads**!

---

### 5.8 Tracer 8 — `null`
Reads `gRays[rayIndex]`, writes a miss `Hit`, exits. Quantifies the ~0.44 ms ray/hit memory bandwidth floor.

> **Hands-on Lab (Chapter 5):**
> 1. Open `thesis_renderer.exe`, press **`S`** (*Show search structure*), and press **`Tab`** slowly through all tracers. Watch the horizontal cut transform: uniform grid squares → sparse octree power-of-two cubes → tight non-uniform BVH boxes → brick AABBs (hardware).
> 2. Right-click a pixel on Lucy, open the **Inspector** ray log, and press **`Tab`** across `software_grid`, `software_octree`, `software_bvh`, and `hardware`. Watch the exact same pixel's ray log compare structure steps and brick tests side-by-side!

> **Check yourself (Chapter 5):**
> 1. *What happens if you run `hardware_pipeline_reorder_box` on a scene where Box B sits inside Box A?*
> 2. *Why is `software_octree` faster than `software_bvh` even though `software_bvh` tests fewer bricks per ray?*
> 3. *Why does `software_grid` refuse `lucy-8192` with $8^3$ bricks?*
>
> <details><summary>Answers</summary>
> 1. If the ray enters Box A, misses A's contents, and advances `tMin = exit(A)`, it jumps straight over Box B and misses a valid hit. That's why `prepare()` verifies disjoint boxes and throws `UnsupportedScene` on overlaps.<br>
> 2. `software_bvh` is a binary tree requiring ~52 node steps (64 B read + 2 box tests each) + stack traffic, whereas the 8-way octree takes ~31 cheap 4-byte integer lookups with a 10-uint register stack.<br>
> 3. At $8^3$ bricks, the grid is $600 \times 1024 \times 344 = 211\text{M}$ cells, exceeding `kMaxGridCells = 2^26` (67M cells / 256 MiB) because a uniform grid must store every empty cell.
> </details>

---

## Chapter 6 — Trust & Timing: Verification Proofs & Benchmark Hygiene

**Folders:** [`Renderer/tests/`](Renderer/tests/), [`Renderer/src/metrics/`](Renderer/src/metrics/), [`Renderer/src/app/Benchmark.cpp`](Renderer/src/app/Benchmark.cpp), [`Renderer/scripts/`](Renderer/scripts/)

This chapter is your **armor** in a thesis defense—especially when code was AI-assisted.

### 6.1 How We Prove Every Result Is Correct (`ctest --preset release`)

1. **Cross-tracer agreement (`TestAgreement.cpp` + `HitComparison.h`):**  
   Every tracer with `findsHits() == true` traces identical rays from multiple angles. Two hits agree if both miss or both hit within relative distance tolerance **`1e-4`**.
   * *Why allow at most `1e-4` (1 in 10,000) disagreements instead of strictly zero?*  
     A ray grazing the exact corner of a voxel cube can land at `t = 1.0000000` in one shader and `1.0000001` in another due to different FMA/compiler rounding—hitting in one and missing in the other. Touching surfaces (same `t`, different brick or adjacent voxel) are tracked separately (`<= 1e-3`) because both answers are geometrically valid.
2. **Known-answer tests:** Hand-computed rays (axis-aligned, clipped by `tMin`/`tMax`, grazing misses) catch bugs that *all* tracers would otherwise share.
3. **Independent CPU cube-by-cube oracle (`CubeByCubeTracer.cpp`, `TestBrickTracing.cpp`):**  
   A completely independent **double-precision CPU** loop tests every ray against the 3D cube of every single filled voxel, sharing zero code with any shader. Every encoding (`brick2012_inline`, `split`, `*_mip`, `bitmask`) must match it.
4. **Encoding lossless round-trip (`TestEncodings.cpp`):** `decode(encode(model))` must reproduce the exact input voxels and normals.
5. **Compile-time & runtime guards:**
   * **Vulkan validation + synchronization validation** ON in every `[gpu]` test (any warning = red test).
   * **`TestShaderLayouts.cpp`:** Compares every field offset of `Ray`, `Hit`, `RayWork`, `Aabb`, and brick structs between C++ `offsetof()` and `slangc` JSON reflection.
   * **`format_check` & `architecture_check`:** Enforce `.clang-format`, layer boundaries, and zero plugin names leaking outside their folder.

### 6.2 Real Bug War Stories From Your Own Git History (Unforgettable!)
Mentioning real bugs your tests caught proves you didn't blindly trust AI code:
* **The Step-0 `Aabb` Layout Bug:** On the very first run, `TestAgreement` failed because `core::Aabb` didn't match `VkAabbPositionsKHR`'s packed 6-float stride, causing the hardware BVH to see only part of the scene. Fixed + locked forever with `static_assert`s in [`BoxBvh.cpp`](Renderer/src/tracing/BoxBvh.cpp#L16-L22).
* **The 5-Second Driver Slow-Start Trap:** Early 3-second warm-ups gave reproducible *wrong* timings—the NVIDIA driver runs freshly submitted compute shaders up to **1.8× slower for their first ~5 seconds** at a steady rate that fools short stability checks! That is why warm-up is now **≥10 seconds** (up to 30 s, waiting for both clock stability AND 3 consecutive orbits within 2%).
* **The Per-SM Clock Wrap-Around Bug (commit `d2837be`):** On `lucy-2048` (`512×384` rays), `hardware_pipeline_reorder_box` reported p99 cycles of **4.07 billion**! Why? `VK_KHR_shader_clock` reads the **subgroup (SM) clock**, and each SM has its own independent cycle counter. When `TraceRay` / SER repacked a ray onto another SM mid-trace, `clockEnd - clockStart` underflowed an unsigned 32-bit integer! Fix: `ITracer::countsCycles()` returns `false` for all RT-pipeline tracers, reports `null` in JSON, and a test fails on any cycle count $> 2^{30}$.
* **The Missing Ray-Tracing Barrier Stage (commit `d2837be`):** `shaderToShaderBarrier` originally only named `COMPUTE_SHADER_BIT`, leaving `vkCmdTraceRaysKHR` unsynchronized between ray generation and shading. Fixed via `Context::storageShaderStages()`, which adds `RAY_TRACING_SHADER_BIT_KHR` when pipelines are enabled.

### 6.3 Measurement Protocol Rules (Non-Negotiable for Thesis Numbers)
1. **Validation OFF** during benchmarks (validation slows CPU submission and GPU work).
2. **Timed `.spv` ONLY** for milliseconds; counting `.spv` runs separately afterward over 8 orbit views (never timed).
3. **GPU timestamps (`gpu::GpuTimer`) ONLY** for reported times (Tracy is for live inspection only).
4. **5 repeats × 240-frame $360^\circ$ orbit** → report **median of repeat medians**. If `spread_between_repeats_percent > 3%`, `run_benchmarks.py` automatically retries (and flags unusable rows—remember two `lucy-8192` fixed-view runs hit 45–72% spread under thermal throttling and must be discarded!).
5. **Full provenance in every JSON:** git commit + dirty flag, GPU, driver, clocks after *each* repeat, temperature, power draw/limit, charger state, Windows power plan.
6. **Report raw `trace ms`, never divide `(tracer - null)` ratios:** GPUs hide memory latency behind traversal math concurrently, so `trace - null` is only a hint, not exact isolated search cost.
7. **Never hand-type thesis tables:** Always generate `table.md` / `table.csv` via [`Renderer/scripts/run_benchmarks.py`](Renderer/scripts/run_benchmarks.py) from committed clean runs (laptop plugged in, nothing else running).

> **Check yourself (Chapter 6):**
> 1. *Why did `TestAgreement` catch a bug on the very first run, and why do we ALSO need known-answer + CPU cube-by-cube tests?*
> 2. *What is the difference between `0` and `null` in a benchmark JSON's `ray_work` summary?*
>
> <details><summary>Answers</summary>
> 1. Agreement catches differences *between* tracers (like the `Aabb` layout bug), but if all tracers shared the same broken `brick2012.slang`, they would all agree on the wrong answer! Known-answer and the independent double-precision CPU oracle prove the shared brick math itself is geometrically true.<br>
> 2. `0` means the tracer measured zero (e.g., `0` mipmap cells when mipmap is off). `null` means the tracer *cannot* measure that metric (e.g., `structure_steps` for hardware BVH, or `cycles` for RT pipelines)—never confusing "unmeasurable" with "free"!
> </details>

---

## Chapter 7 — The Observatory & Vulkan Plumbing

**Folders:** [`Renderer/src/resolve/`](Renderer/src/resolve/), [`Renderer/src/app/`](Renderer/src/app/), [`Renderer/src/gpu/`](Renderer/src/gpu/)

### 7.1 One `FramePipeline` Runs Everything
[`Renderer/src/app/FramePipeline.cpp`](Renderer/src/app/FramePipeline.cpp) owns the exact GPU frame sequence:
```text
begin(cmd)  ──►  cameraRays (skipped if frozen)  ──►  barrier  ──►  tracer.trace / traceCounting  ──►  barrier  ──►  [shade]
```
* **Window mode (`Interactive.cpp`)** runs all stages + blits output to the swapchain + draws Dear ImGui + overlays.
* **Screenshot mode (`Screenshot.cpp`)** runs all stages + paints the color legend onto the image + writes PNG + reproducible CLI `.txt`.
* **Benchmark mode (`Benchmark.cpp`)** skips `shade()` and records GPU timestamps into JSON.
* **`--self-test`** exercises every window control once, copies the window's CLI screenshot command, re-renders headlessly, and exits with code 3 if even **one pixel** differs!

### 7.2 Your 13 Diagnostic Views (How to Read Every Pixel)

| Key | View | What it teaches you |
|---|---|---|
| `1` | Lit (stored normal) | Final visual quality using 16-bit octahedral normals. |
| `2` | Distance | Depth map (`t`) with auto-ranged legend. |
| `3` | Brick ID | Random color per brick—shows brick grid granularity ($8^3$ vs $16^3$ vs $32^3$). |
| `4` | Stored normal | RGB visualization of decoded normal vectors. |
| `5` | Voxel cube face | Lit using the 6 cube faces (`±X, ±Y, ±Z`)—exposes individual voxels! |
| `6` | Primary cells visited | Where brick DDA spends iterations (long walks at grazing angles). |
| `7` | Primitives (bricks) tested | Where rays pass through multiple bricks (silhouettes, folds). |
| `8` | RLE runs tested | Where pointer cells / multi-layer columns occur. |
| `9` | Hit cell kind | **Green** = height (1 voxel), **Blue** = 1 run, **Red** = several runs (2012 Fig. 7!). |
| `0` | Search structure steps | Grid cells / octree nodes / BVH nodes visited (unavailable for hardware). |
| `-` | Mipmap cells read | Total mipmap lookups per ray (`*_mip` encodings only). |
| `=` | Largest mipmap skip | Blue $2^2$, Green $4^2$, Yellow $8^2$, Orange $16^2$, Red $32^2$ square skipped! |
| `C` | GPU clock cycles | Where real SM clock cycles go (compute tracers + `RayQuery` only; hidden on RT pipelines!). |

### 7.3 The Ray Log (`RayLog.h`)
When you right-click a pixel (or click the **arrow next to "most"** in *Work per ray*), the CPU writes that pixel's `rayIndex` into entry 0 of `THESIS_BINDING_RAY_LOG` (128 KiB buffer = 4,095 steps × 32 B). During the counting dispatch, ONLY that one thread appends events (`STRUCTURE_STEP`, `PRIMITIVE`, `MIPMAP`, `CELL`, `RUN`, `VOXEL_HIT`, `CLOSER_HIT`, `RESULT`).  
Because `THESIS_LOG_STRUCTURE_STEP` is generic, the window doesn't know what a BVH or octree is—it asks `ITracer::describeStructureStep()` for text and `ITracer::diagram()` for 3D boxes to draw!

### 7.4 The 5-Bullet Map of `src/gpu/` (All the Vulkan You Need to Know)
You do **not** need to memorize Vulkan API structs. Just know what each class in [`Renderer/src/gpu/`](Renderer/src/gpu/) wraps:
1. **`Context`:** Uses `vk-bootstrap` to pick the discrete RT GPU (RTX 4070 Laptop), enables `RayQuery`, `RayTracingPipeline`, `InvocationReorderNV`, `ShaderClock`, and creates the `VMA` memory allocator.
2. **`Buffer` & `Image`:** RAII wrappers over `VMA` (`DeviceLocal` fast VRAM vs. CPU-visible staging uploads/downloads).
3. **`ComputeKernel` & `RayTracingPipeline`:** Loads `.spv` + `.json` reflection, validates every binding/push-constant at startup, and binds buffers via **push descriptors** (`VK_KHR_push_descriptor`, avoiding manual descriptor-pool management).
4. **`Barriers`:** `shaderToShaderBarrier()` inserts a Vulkan 1.3 `VkMemoryBarrier2` synchronizing `storageShaderStages()` (both compute and ray tracing stages).
5. **`GpuTimer` & `AccelerationStructure`:** Wraps `vkCmdWriteTimestamp2` queries (pure GPU ns → ms) and `vkCmdBuildAccelerationStructuresKHR` (BLAS/TLAS builds).

---

## Chapter 8 — Master Reference: Explaining Every Result Like a Researcher

### 8.1 Side-by-Side: Reichl et al. (2012) vs. Your Thesis

| Aspect | Reichl et al. (2012) | Your Project (`Renderer/`) |
|---|---|---|
| **GPU & Era** | GTX 680 (2012, no RT cores) | RTX 4070 Laptop (Ada Lovelace, RT cores + SER) |
| **Voxelization** | 3-axis GPU depth peeling (orthographic) | 3-axis CPU double-precision sampling (`--rule sampled`, exact same math) + `conservative` |
| **Brick data** | 2D primary grid + RLE runs + 2D min/max mipmap | Exact same data model, in 2 explicit bit layouts (`inline`, `split`) + `bitmask` baseline |
| **Brick size** | $32^3$ only (best on 2012 software octree) | $8^3, 16^3, 32^3$ (discovered **$8^3$ beats $32^3$ on RT cores!**) |
| **Hybrid triangles** | Deletes sparse & large-triangle bricks → rasterizes | **Voxels only** (keeps 100% of bricks; explains ~2× full-model memory vs. Table 1) |
| **LoD / Streaming** | Multi-level octree LoD + out-of-core LRU cache | In-core finest resolution (open question for supervisor) |
| **Outer search** | Stackless software octree | Hardware BVH (`RayQuery`, RT pipeline, SER) vs. software Grid, Octree (with stack), SAH BVH |

### 8.2 Six Headline Insights From Your Existing Data (Ready to Cite in Your Meeting)

1. **Hardware RT wins across the board—and the gap widens with model size and hit rate:**  
   On `lucy-8192` close ($32^3$, `split`): `hardware` **1.131 ms** vs. `software_octree` **1.876 ms**, `software_bvh` **2.372 ms**, `software_grid` **3.920 ms** (`null` = **0.429 ms**).
2. **RT cores reverse the 2012 brick-size conclusion ($8^3$ beats $32^3$):**  
   On `lucy-8192` close (`hardware`, `inline`): $32^3$ = **1.205 ms** (3.4 MiB BVH, 16.3 cells/hit) → $16^3$ = **0.923 ms** (13.3 MiB BVH, 8.1 cells/hit) → $8^3$ = **0.874 ms** (52.0 MiB BVH, 4.1 cells/hit, **28% faster!**). Fixed-function RT silicon absorbs the 1.46M-box BVH almost for free while smaller bricks slash column walks and runs.
3. **`split` vs. `inline` flips cleanly at the 32 MB L2 cache boundary:**  
   * `lucy-2048` (~23 MiB, fits in L2): `inline` (**0.807 ms**) beats `split` (**0.885 ms**) because `split` pays a row-scan loop on every hit.  
   * `lucy-8192` (~305–377 MiB, 10× L2): `split` (**1.131 ms**, 305 MiB) beats `inline` (**1.205 ms**, 377 MiB) — both smaller AND faster because 16-bit cells halve traversal memory traffic.
4. **The Min/Max Mipmap Paradox (slower close-up, faster far away):**  
   On `lucy-8192` ($32^3$, `hardware`, `inline`): mipmap cuts cells **16.3 → 2.0**, yet slows `close` (**1.205 → 1.392 ms**, +15.5%) while speeding up `standard`/far (**1.015 → 0.767 ms**, −24.4%). Hypothesis: close-up, 8.8 extra mipmap fetches from a separate 64 MB buffer + loop complexity + SIMT divergence (`mipmap_skips` warp use `0.29–0.40`) outweigh 14 cheap sequential cell reads; far away, skipping empty regions wins. *(Next step: prove with Nsight Compute!)*
5. **Ray ordering (`8×4 tiles` vs. `rows`) moves trace times by up to 25–30%** without changing a single ray or counter, purely via warp coherence and cache reuse.
6. **SER recovers most of the RT-pipeline gap on coherent rays—and awaits incoherent rays:**  
   On `lucy-8192` close ($32^3$, `split`): `hardware_pipeline` **1.578 ms** → `reorder_hit` **1.312 ms** (−17%, compacting hits before `split`'s normal loop) → `reorder_box` **1.183 ms** (−25%, cutting brick tests `1.92 → 1.50` and grouping rays per brick) vs. `hardware` `RayQuery` **1.085 ms**. Under **incoherent secondary rays** (AO / diffuse bounces), `reorder_box` has the chance to beat even `RayQuery`!

### 8.3 Complete Directory Reference

| Folder | Layer | What Lives Here |
|---|---|---|
| `Renderer/src/core/` | CPU | `GpuTypes.h` (`Ray`, `Hit`, `Aabb`, `RayWork`, `RayLogEntry`), `Scene`, `Camera`, `HitComparison`, `Registry`, `Statistics`, `BoxField`. |
| `Renderer/src/mesh/` | CPU | `.ply` (`miniply`), `.obj`, `.gltf`/`.glb` mesh loaders. |
| `Renderer/src/voxel/` | CPU | `Voxelizer` (`sampled`/`conservative`), `VoxelFile`, `VoxelModel`, `OctNormal`, `Rebrick`, `MeshImport`. |
| `Renderer/src/encoding/` | CPU | `IEncoding` socket + `MemoryReport`. |
| `Renderer/src/encodings/` | CPU | `brick2012/` (4 variants + `ColumnBrick` + axis analysis) and `bitmask/` baseline. |
| `Renderer/shared/` | Shared | `#define`-only C++/Slang headers (`Bindings.h`, `Brick2012.h`, `Hit.h`, `RayLog.h`, `RayOrder.h`, `ColorScale.h`, `ViewColors.h`). |
| `Renderer/shaders/` | GPU | Shared Slang brick test (`brick2012*.slang`), `closest.slang`, `work.slang`, `aabb.slang`, `normals.slang`, and `primitives/<kind>/primitive.slang`. |
| `Renderer/src/gpu/` | GPU | Thin Vulkan wrapper (`Context`, `Buffer`, `Image`, `ComputeKernel`, `RayTracingPipeline`, `Barriers`, `GpuTimer`, `AccelerationStructure`, `Swapchain`). |
| `Renderer/src/tracing/` | GPU | `ITracer` socket, `RayBatch`, `GpuScene`, `BoxBvh`, `GridFrame`, `RayLogBuffer`, `TraceKernels`, `TracePipelines`, `StructureDiagram`. |
| `Renderer/src/tracers/` | GPU | The 8 tracer plugins (`hardware`, `hardware_pipeline` [×3], `software_grid`, `software_octree`, `software_bvh`, `null`). |
| `Renderer/src/workloads/` | GPU | Ray generators (`CameraRays` + `camera_rays.slang`; future AO/shadow/bounce rays plug in here!). |
| `Renderer/src/resolve/` | GPU | `HitShading` (`shade.slang`, `shade_work.slang`), `ColorScale`, `ViewLegend`, `LegendPainter`, `ViewSupport`. |
| `Renderer/src/metrics/` | CPU | `MetricSink`, `JsonSink`, `TracySink`, `RayWorkSummary` (means, p99, histograms, warp use), `SystemInfo`. |
| `Renderer/src/app/` | Glue/View | `FramePipeline`, `Benchmark`, `Screenshot`, `Interactive`, `Window`, `Presenter`, `Gui`, `ControlPanel*`, `StructureView`, `Overlay`, `RayLesson`, `CameraBookmarks`, `RecentFiles`. |
| `Renderer/src/tools/model/` | CPU | `thesis_model.exe` CLI (`voxelize`, `report`). |
| `Renderer/tests/` | Tests | Catch2 unit + `[gpu]` suites (`TestAgreement`, `TestBrickTracing`, `CubeByCubeTracer`, `TestEncodings`, `TestNormals`, `TestRayOrder`, `TestSearchStructures`, `TestShaderLayouts`, `TestWorkSummary`, `TestViewLegend`, `TestVoxel`). |
| `Renderer/scripts/` | Scripts | `run_benchmarks.py` (+ JSON plans `ablation_step3.json`, `ray_order.json`), `check_architecture.py`. |
