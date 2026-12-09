# Benchmark Data Audit

This report audits every saved benchmark suite and model report in `Renderer/results/` as of 2026-12-07. The script `thesis/scripts/build_data.py` generated this report directly from the JSON files. Use this audit to see which results are clean and which measurements you must run again before submission.

## Suite Hygiene Summary

A thesis number must come from a clean git commit with validation off, a settled warm-up, and repeat spread at or below 3.0%. The table below shows the status of each saved benchmark suite. Only one suite (`20261117-182607_ablation_step3`) came from a clean git commit, and it still contains two flagged rows.

| Suite | Files | Commit | Dirty files | Spread > 3% | Unsettled warm-up | Clock range | Status |
|---|---:|---|---:|---:|---:|---|---|
| `20261117-182607_ablation_step3` | 156 | `1767088` | 0 | 2 | 1 | 2505--2520 MHz | PARTIAL (flagged rows) |
| `20261120-233107_ray_order` | 80 | `12d992c (dirty)` | 80 | 0 | 0 | 2415--2520 MHz | PRELIMINARY (dirty commit) |
| `20261126-143139_leaf_boxes` | 39 | `aac7f57 (dirty)` | 39 | 0 | 0 | 2475--2520 MHz | PRELIMINARY (dirty commit) |
| `20261122-1033_mipmap_warp_use` | 20 | `0e2453b (dirty)` | 20 | 3 | 1 | 2475--2520 MHz | PRELIMINARY (dirty commit) |
| `20261121_ser_standalone` | 10 | `ffe00d9 (dirty)` | 10 | 0 | 0 | 2520--2535 MHz | PRELIMINARY (dirty commit) |

## Model Reports

The model reports measure exact memory usage and round-trip correctness for all five encodings. Both saved model reports ran on a dirty git tree (`db30bb4`) and covered brick size 32 only. Run `thesis_model.exe report` again on a clean release commit for brick sizes 8, 16, and 32.

- Lucy 2048: `20261121-124953_model_lucy-2048.json`, 3,539,806 voxels, commit `db30bb4` (dirty=True), round-trip pass=True.
- Lucy 8192: `20261121-125025_model_lucy-8192.json`, 56,727,672 voxels, commit `db30bb4` (dirty=True), round-trip pass=True.

## Flagged Rows in Existing Suites

The rows below broke either the 3.0% repeat spread limit or the warm-up stability rule. Do not cite these rows in the final thesis text. Run them again under the final clean benchmark plan.

- `20261117-182607_ablation_step3`: lucy-2048 `brick2012_inline` b=32 l=32 standard rows `software_bvh` had spread 5.09%.
- `20261117-182607_ablation_step3`: lucy-8192 `brick2012_inline_mip` b=32 l=32 close rows `software_grid` had spread 4.21%.
- `20261117-182607_ablation_step3`: lucy-8192 `brick2012_inline` b=16 l=16 close rows `software_grid` did not settle warm-up (30.0 s).
- `20261122-1033_mipmap_warp_use`: lucy-8192 `brick2012_inline` b=32 l=32 fixed rows `software_grid` had spread 45.19%.
- `20261122-1033_mipmap_warp_use`: lucy-8192 `brick2012_inline_mip` b=32 l=32 fixed rows `software_grid` had spread 52.36%.
- `20261122-1033_mipmap_warp_use`: lucy-8192 `brick2012_inline` b=32 l=32 fixed rows `software_octree` had spread 72.25%.
- `20261122-1033_mipmap_warp_use`: lucy-8192 `brick2012_inline_mip` b=32 l=32 fixed rows `software_grid` did not settle warm-up (30.0 s).

## Coverage Against Research Questions

The list below maps each thesis research question to current evidence and missing runs. Complete each missing run on one clean git commit before you freeze the final thesis numbers.

1. RQ1 (Hardware BVH versus software structures): Preliminary evidence exists on Lucy 2048 and Lucy 8192 across standard and close orbits. Missing: one clean-commit run that includes all tracers together, plus a second mesh model (for example Dragon or David).
2. RQ2 (Ray queries versus RT pipeline and SER): Preliminary evidence exists on `leaf_boxes` (standard orbit, rows) and two standalone dirty runs. Missing: clean-commit runs on close and near orbits with `tiles` ray order, plus incoherent secondary rays if the supervisor approves that scope.
3. RQ3 (2012 inline versus split versus bitmask): Exact memory exists for brick size 32, and timing exists for `inline` versus `split`. Missing: timed runs of `bitmask` against `brick2012_split` and `brick2012_inline`, and model reports for brick sizes 8 and 16.
4. RQ4 (Min/max mipmap empty-space skipping): Clean timing exists on rows order, and dirty fixed-view runs capture warp utilization. Missing: clean-commit mipmap comparison under `tiles` ray order and on the `near` orbit.
5. RQ5 (Brick size versus sub-brick leaf size): Strong preliminary finding exists on Lucy 8192 standard orbit (`b32/l8` reaches 0.670 ms on hardware ray query). Missing: clean-commit `leaf_boxes` runs on `close` orbit, `tiles` ray order, and `brick2012_split`.
6. RQ6 (Ray ordering rows versus 8x4 tiles): Preliminary evidence exists on dirty commit `12d992c` without RT pipeline tracers. Missing: clean-commit comparison that includes `hardware_pipeline` and SER variants.

## How To Collect the Clean Final Dataset

Follow these steps on the RTX 4070 Laptop GPU with the power cable connected and no other GPU apps open:

1. Commit all code changes in `Renderer/` so `git status` is clean.
2. Build the Release binary with `cmake --build --preset release` in `Renderer/`.
3. Run `ctest --preset release` in `Renderer/` and make sure that every test passes.
4. Run `python scripts/run_benchmarks.py ../thesis/scripts/final_thesis_plan.json` from `Renderer/`.
5. Run `python thesis/scripts/build_data.py --strict` from the repository root to regenerate every LaTeX table and figure.
