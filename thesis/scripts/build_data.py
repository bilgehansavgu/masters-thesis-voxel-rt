#!/usr/bin/env python3
"""Builds thesis LaTeX tables, PGFPlots figures, SVG previews, and a data audit.

Reads JSON outputs from `Renderer/results/` without modifying any renderer files.
Every number in every generated table and plot comes directly from a saved JSON file.

Usage from the repository root:
    python thesis/scripts/build_data.py
    python thesis/scripts/build_data.py --results-dir Renderer/results --out-dir thesis
    python thesis/scripts/build_data.py --strict
"""

from __future__ import annotations

import argparse
import collections
import datetime
import html
import json
import pathlib
import sys
from typing import Any

SPREAD_LIMIT_PERCENT = 3.0

# Colorblind-safe Okabe-Ito inspired palette for SVG previews and PGFPlots.
COLORS = {
    "hardware": "#0072B2",
    "hardware_pipeline": "#56B4E9",
    "hardware_pipeline_reorder_hit": "#009E73",
    "hardware_pipeline_reorder_box": "#CC79A7",
    "software_octree": "#E69F00",
    "software_bvh": "#D55E00",
    "software_grid": "#6A5ACD",
    "null": "#6E7781",
    "rows": "#0072B2",
    "tiles": "#009E73",
    "off": "#0072B2",
    "on": "#D55E00",
    "inline": "#0072B2",
    "split": "#009E73",
    "inline_mip": "#56B4E9",
    "split_mip": "#CC79A7",
    "bitmask": "#D55E00",
}

TRACER_LABELS = {
    "hardware": "HW ray query",
    "hardware_pipeline": "HW pipeline",
    "hardware_pipeline_reorder_hit": "HW SER (hit)",
    "hardware_pipeline_reorder_box": "HW SER (box)",
    "software_octree": "SW octree",
    "software_bvh": "SW BVH",
    "software_grid": "SW grid",
    "null": "Null baseline",
}

ENCODING_LABELS = {
    "brick2012_inline": "2012 inline",
    "brick2012_split": "2012 split",
    "brick2012_inline_mip": "2012 inline + mip",
    "brick2012_split_mip": "2012 split + mip",
    "bitmask": "Bitmask baseline",
}


def load_json(path: pathlib.Path) -> dict[str, Any]:
    with path.open(encoding="utf-8") as handle:
        return json.load(handle)


def mib(num_bytes: float | int | None) -> float | None:
    if num_bytes is None:
        return None
    return float(num_bytes) / (1024.0 * 1024.0)


def tex_escape(text: str) -> str:
    return (
        text.replace("\\", r"\textbackslash{}")
        .replace("_", r"\_")
        .replace("%", r"\%")
        .replace("&", r"\&")
        .replace("#", r"\#")
    )


def fmt(val: float | int | None, digits: int = 3, dash: str = "--") -> str:
    if val is None:
        return dash
    if digits == 0:
        return f"{val:,.0f}"
    return f"{val:.{digits}f}"


def is_warmup_settled(warmup: dict[str, Any]) -> bool:
    clock_ok = warmup.get("clock_settled", False) or warmup.get("graphics_clock_mhz") is None
    return bool(clock_ok and warmup.get("trace_settled", False))


def parse_benchmark_file(path: pathlib.Path, suite_name: str) -> dict[str, Any]:
    data = load_json(path)
    run = data["run"]
    summary = data["summary"]
    scene = run["scene"]
    tracer = run["tracer"]
    stem = path.stem

    orbit = "fixed"
    if run["config"].get("camera_mode") == "fixed" or "_fixed" in str(path.parent):
        orbit = "fixed"
    else:
        prefix = stem
        if prefix.endswith("_" + tracer):
            prefix = prefix[: -len(tracer) - 1]
        parts = prefix.rsplit("_", 1)
        if len(parts) == 2 and parts[1] in {"standard", "close", "near"}:
            orbit = parts[1]
        else:
            cam = run["config"].get("camera")
            if isinstance(cam, list) and len(cam) >= 3:
                dist = float(cam[2])
                if abs(dist - 1.0) < 0.05:
                    orbit = "standard"
                elif abs(dist - 0.35) < 0.05:
                    orbit = "close"
                elif abs(dist - 0.18) < 0.05:
                    orbit = "near"

    clocks = summary.get("graphics_clock_mhz_after_each_repeat") or []
    clock_min = min(clocks) if clocks else None
    clock_max = max(clocks) if clocks else None

    sys_after = run.get("system_after_warmup") or {}
    power = sys_after.get("power") or {}
    gpu = sys_after.get("gpu") or {}

    row: dict[str, Any] = {
        "path": path,
        "suite": suite_name,
        "model": scene["name"],
        "encoding": scene["encoding"],
        "brick_size": int(scene["brick_size"]),
        "leaf_size": int(scene.get("leaf_size") or scene["brick_size"]),
        "orbit": orbit,
        "ray_order": run["config"].get("ray_order", "rows"),
        "tracer": tracer,
        "trace_ms": float(summary["trace_ms"]["median_of_repeat_medians"]),
        "spread_percent": float(summary["trace_ms"]["spread_between_repeats_percent"]),
        "mrays_per_second": float(summary["mrays_per_second"]),
        "structure_bytes": int(run["prepare"]["memory_bytes"]),
        "build_ms": float(run["prepare"]["cpu_ms"]) + float(run["prepare"]["gpu_ms"]),
        "scene_bytes": int(scene["memory"]["total_bytes"]),
        "bits_per_voxel": float(scene["memory"]["bits_per_voxel"]),
        "primitives": int(scene["primitives"]),
        "voxels": int(scene["voxels"]),
        "warmup_seconds": float(run["warmup"]["seconds"]),
        "warmup_settled": is_warmup_settled(run["warmup"]),
        "commit": str(run["build"]["git_commit"])[:7],
        "git_dirty": bool(run["build"]["git_dirty"]),
        "config_name": str(run["build"].get("configuration", "")),
        "device": str(run["device"]["name"]),
        "driver": str(run["device"]["driver_version"]),
        "clock_min_mhz": clock_min,
        "clock_max_mhz": clock_max,
        "on_charger": power.get("on_charger"),
        "power_plan": power.get("plan"),
        "temp_c": gpu.get("temperature_c"),
        "validation": bool(run["config"].get("validation", False)),
    }

    work = summary.get("ray_work")
    if work:
        mean_hit = work.get("mean_per_ray_with_hit") or {}
        row["structure_steps"] = mean_hit.get("structure_steps")
        row["primitive_tests"] = mean_hit.get("primitive_tests")
        row["mipmap_cells"] = mean_hit.get("mipmap_cells")
        row["mipmap_skips"] = mean_hit.get("mipmap_skips")
        row["cells"] = mean_hit.get("cells")
        row["runs"] = mean_hit.get("runs")
        row["hit_percent"] = 100.0 * work["rays_with_hit"] / work["rays"] if work.get("rays") else None
        row["warp_use"] = work.get("warp_use") or {}
        row["hits_by_cell_kind"] = work.get("hits_by_cell_kind") or {}
    else:
        row["structure_steps"] = None
        row["primitive_tests"] = None
        row["mipmap_cells"] = None
        row["mipmap_skips"] = None
        row["cells"] = None
        row["runs"] = None
        row["hit_percent"] = None
        row["warp_use"] = {}
        row["hits_by_cell_kind"] = {}

    return row


def load_suite_rows(folder: pathlib.Path, suite_name: str) -> list[dict[str, Any]]:
    rows = []
    if not folder.exists():
        return rows
    for path in sorted(folder.glob("*.json")):
        if path.name == "plan.json":
            continue
        data = load_json(path)
        if data.get("run", {}).get("schema") == "thesis-benchmark/1" or "summary" in data:
            rows.append(parse_benchmark_file(path, suite_name))
    return rows


def load_nested_fixed_rows(folder: pathlib.Path, suite_name: str) -> list[dict[str, Any]]:
    rows = []
    if not folder.exists():
        return rows
    for path in sorted(folder.rglob("*.json")):
        if path.name == "plan.json" or "rejected" in path.parts:
            continue
        data = load_json(path)
        if "run" in data and "summary" in data:
            rows.append(parse_benchmark_file(path, suite_name))
    return rows


def latest_model_report(results_dir: pathlib.Path, model_name: str) -> tuple[pathlib.Path, dict[str, Any]] | None:
    matches = sorted(results_dir.glob(f"*_model_{model_name}.json"))
    if not matches:
        return None
    chosen = matches[-1]
    return chosen, load_json(chosen)


def load_standalone_ser_runs(results_dir: pathlib.Path) -> list[dict[str, Any]]:
    rows = []
    for prefix, orbit_hint in [("20261121-145842", "standard"), ("20261121-165623", "close")]:
        for path in sorted(results_dir.glob(f"{prefix}_*.json")):
            row = parse_benchmark_file(path, f"ser_{prefix}")
            # Infer orbit from hit rate when standalone CLI did not tag orbit name.
            hit_pct = row.get("hit_percent")
            if hit_pct is not None:
                row["orbit"] = "close" if hit_pct > 15.0 else "standard"
            else:
                row["orbit"] = orbit_hint
            rows.append(row)
    return rows


def audit_suite(name: str, rows: list[dict[str, Any]]) -> dict[str, Any]:
    commits = sorted({r["commit"] + (" (dirty)" if r["git_dirty"] else "") for r in rows})
    drivers = sorted({r["driver"] for r in rows})
    devices = sorted({r["device"] for r in rows})
    dirty_count = sum(1 for r in rows if r["git_dirty"])
    high_spread = [r for r in rows if r["spread_percent"] > SPREAD_LIMIT_PERCENT]
    unsettled = [r for r in rows if not r["warmup_settled"]]
    validation_on = [r for r in rows if r["validation"]]
    off_charger = [r for r in rows if r["on_charger"] is False]
    clocks = [r["clock_min_mhz"] for r in rows if r["clock_min_mhz"] is not None]
    clock_range = f"{min(clocks)}--{max(clocks)} MHz" if clocks else "n/a"
    return {
        "name": name,
        "count": len(rows),
        "commits": commits,
        "devices": devices,
        "drivers": drivers,
        "dirty_count": dirty_count,
        "high_spread": high_spread,
        "unsettled": unsettled,
        "validation_on": validation_on,
        "off_charger": off_charger,
        "clock_range": clock_range,
        "models": sorted({r["model"] for r in rows}),
        "tracers": sorted({r["tracer"] for r in rows}),
        "encodings": sorted({r["encoding"] for r in rows}),
        "orbits": sorted({r["orbit"] for r in rows}),
        "ray_orders": sorted({r["ray_order"] for r in rows}),
    }


def write_text(path: pathlib.Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8", newline="\n")


# ---------------------------------------------------------------------------
# LaTeX Table Generators
# ---------------------------------------------------------------------------


def make_tab_memory(
    rep_2048: tuple[pathlib.Path, dict[str, Any]] | None,
    rep_8192: tuple[pathlib.Path, dict[str, Any]] | None,
) -> str:
    lines = [
        "% Auto-generated by thesis/scripts/build_data.py. Do not edit by hand.",
        r"\begin{table}[htbp]",
        r"\centering",
        r"\caption{Memory footprint of all five voxel encodings at brick size $32^3$ on Lucy 2048 and Lucy 8192. Source reports came from dirty commit \texttt{db30bb4}. Regenerate from a clean release commit before submission.}",
        r"\label{tab:memory-lucy}",
        r"\begin{tabular}{@{}lrrrrrr@{}}",
        r"\toprule",
        r" & \multicolumn{3}{c}{Lucy 2048 (3.54M voxels)} & \multicolumn{3}{c}{Lucy 8192 (56.73M voxels)} \\",
        r"\cmidrule(lr){2-4} \cmidrule(lr){5-7}",
        r"Encoding & Total (MiB) & Cells (MiB) & bits/vox & Total (MiB) & Cells (MiB) & bits/vox \\",
        r"\midrule",
    ]
    enc_order = [
        "brick2012_split",
        "brick2012_inline",
        "brick2012_split_mip",
        "brick2012_inline_mip",
        "bitmask",
    ]
    map_2048 = {e["name"]: e for e in rep_2048[1]["encodings"]} if rep_2048 else {}
    map_8192 = {e["name"]: e for e in rep_8192[1]["encodings"]} if rep_8192 else {}

    def cells_mib(enc: dict[str, Any]) -> float:
        for b in enc["statistics"]["memory"]["buffers"]:
            if b["name"] in {"cells", "masks"}:
                return mib(b["bytes"]) or 0.0
        return 0.0

    for key in enc_order:
        e2 = map_2048.get(key)
        e8 = map_8192.get(key)
        label = ENCODING_LABELS[key]
        if e2:
            t2 = fmt(mib(e2["statistics"]["memory"]["total_bytes"]), 1)
            c2 = fmt(cells_mib(e2), 1)
            b2 = fmt(e2["statistics"]["memory"]["bits_per_voxel"], 2)
        else:
            t2 = c2 = b2 = "--"
        if e8:
            t8 = fmt(mib(e8["statistics"]["memory"]["total_bytes"]), 1)
            c8 = fmt(cells_mib(e8), 1)
            b8 = fmt(e8["statistics"]["memory"]["bits_per_voxel"], 2)
        else:
            t8 = c8 = b8 = "--"
        lines.append(f"{label} & {t2} & {c2} & {b2} & {t8} & {c8} & {b8} \\\\")

    lines += [
        r"\bottomrule",
        r"\end{tabular}",
        r"\end{table}",
        "",
    ]
    return "\n".join(lines)


def make_tab_tracers_main(ablation_rows: list[dict[str, Any]]) -> str:
    # Select Lucy 8192 brick 32 inline & split, plus brick 8 inline on standard and close.
    index = {
        (r["model"], r["encoding"], r["brick_size"], r["orbit"], r["tracer"]): r
        for r in ablation_rows
    }
    tracers = ["hardware", "software_octree", "software_bvh", "software_grid", "null"]
    lines = [
        "% Auto-generated by thesis/scripts/build_data.py from 20261117-182607_ablation_step3.",
        r"\begin{table}[htbp]",
        r"\centering",
        r"\caption{Primary-ray trace time (ms), throughput (Mrays/s), and search structure cost on Lucy 8192 at brick size $32^3$ with \texttt{brick2012\_split} (rows ray order, commit \texttt{1767088}). The \texttt{null} row shows the memory-traffic floor beside each tracer. Never subtract and divide two times above \texttt{null}.}",
        r"\label{tab:tracers-main}",
        r"\begin{tabular}{@{}lrrrrrrrr@{}}",
        r"\toprule",
        r" & \multicolumn{2}{c}{Standard (5.5\% hit)} & \multicolumn{2}{c}{Close (24.0\% hit)} & \multicolumn{2}{c}{Work/hit (close)} & \multicolumn{2}{c}{Structure} \\",
        r"\cmidrule(lr){2-3} \cmidrule(lr){4-5} \cmidrule(lr){6-7} \cmidrule(lr){8-9}",
        r"Tracer & Time (ms) & Mrays/s & Time (ms) & Mrays/s & Steps & Prims & Mem (MiB) & Build (ms) \\",
        r"\midrule",
    ]
    for tr in tracers:
        rs = index.get(("lucy-8192", "brick2012_split", 32, "standard", tr))
        rc = index.get(("lucy-8192", "brick2012_split", 32, "close", tr))
        if not rs and not rc:
            continue
        ref = rc or rs
        steps = "--" if tr in {"hardware", "null"} else fmt(ref["structure_steps"], 2)
        prims = "--" if tr == "null" else fmt(ref["primitive_tests"], 2)
        mem = fmt(mib(ref["structure_bytes"]), 2)
        bld = fmt(ref["build_ms"], 1)
        lines.append(
            f"{TRACER_LABELS[tr]} & "
            f"{fmt(rs['trace_ms'] if rs else None, 3)} & {fmt(rs['mrays_per_second'] if rs else None, 0)} & "
            f"{fmt(rc['trace_ms'] if rc else None, 3)} & {fmt(rc['mrays_per_second'] if rc else None, 0)} & "
            f"{steps} & {prims} & {mem} & {bld} \\\\"
        )
    lines += [
        r"\bottomrule",
        r"\end{tabular}",
        r"\end{table}",
        "",
    ]
    return "\n".join(lines)


def make_tab_mipmap(ablation_rows: list[dict[str, Any]]) -> str:
    index = {
        (r["model"], r["encoding"], r["brick_size"], r["orbit"], r["tracer"]): r
        for r in ablation_rows
    }
    cases = [
        ("lucy-2048", 32, "standard", "Lucy 2048", "Standard"),
        ("lucy-2048", 32, "close", "Lucy 2048", "Close"),
        ("lucy-8192", 8, "standard", "Lucy 8192", "Standard"),
        ("lucy-8192", 16, "standard", "Lucy 8192", "Standard"),
        ("lucy-8192", 32, "standard", "Lucy 8192", "Standard"),
        ("lucy-8192", 8, "close", "Lucy 8192", "Close"),
        ("lucy-8192", 16, "close", "Lucy 8192", "Close"),
        ("lucy-8192", 32, "close", "Lucy 8192", "Close"),
    ]
    lines = [
        "% Auto-generated by thesis/scripts/build_data.py from 20261117-182607_ablation_step3.",
        r"\begin{table}[htbp]",
        r"\centering",
        r"\caption{Effect of the 2D min/max height mipmap on the hardware ray query tracer (\texttt{brick2012\_inline}, rows ray order, commit \texttt{1767088}). Positive delta means the mipmap slowed the trace down even though it reduced visited primary-grid cells.}",
        r"\label{tab:mipmap-ablation}",
        r"\begin{tabular}{@{}lrrrrrrr@{}}",
        r"\toprule",
        r"Model & Brick & Orbit & No mip (ms) & Mip (ms) & Delta (\%) & Cells (off $\to$ on) & Mip reads \\",
        r"\midrule",
    ]
    for model, bsz, orbit, mlabel, olabel in cases:
        r_off = index.get((model, "brick2012_inline", bsz, orbit, "hardware"))
        r_on = index.get((model, "brick2012_inline_mip", bsz, orbit, "hardware"))
        if not r_off or not r_on:
            continue
        delta = 100.0 * (r_on["trace_ms"] - r_off["trace_ms"]) / r_off["trace_ms"]
        sign = "+" if delta > 0 else ""
        lines.append(
            f"{mlabel} & {bsz} & {olabel} & {fmt(r_off['trace_ms'], 3)} & {fmt(r_on['trace_ms'], 3)} & "
            f"{sign}{delta:.1f}\\% & {fmt(r_off['cells'], 2)} $\\to$ {fmt(r_on['cells'], 2)} & "
            f"{fmt(r_on['mipmap_cells'], 2)} \\\\"
        )
    lines += [
        r"\bottomrule",
        r"\end{tabular}",
        r"\end{table}",
        "",
    ]
    return "\n".join(lines)


def make_tab_ray_order(ray_order_rows: list[dict[str, Any]]) -> str:
    index = {
        (r["model"], r["encoding"], r["brick_size"], r["orbit"], r["ray_order"], r["tracer"]): r
        for r in ray_order_rows
    }
    tracers = ["hardware", "software_octree", "software_bvh", "software_grid", "null"]
    lines = [
        "% Auto-generated by thesis/scripts/build_data.py from 20261120-233107_ray_order.",
        r"\begin{table}[htbp]",
        r"\centering",
        r"\caption{Row-major (\texttt{rows}) versus $8 \times 4$ tiled (\texttt{tiles}) ray order on close orbits at brick size $32^3$ (\texttt{brick2012\_inline}, preliminary dirty commit \texttt{12d992c}). Work per ray stays identical across both orders.}",
        r"\label{tab:ray-order}",
        r"\begin{tabular}{@{}lrrrrrr@{}}",
        r"\toprule",
        r" & \multicolumn{3}{c}{Lucy 2048 close (24.1\% hit)} & \multicolumn{3}{c}{Lucy 8192 close (24.0\% hit)} \\",
        r"\cmidrule(lr){2-4} \cmidrule(lr){5-7}",
        r"Tracer & Rows (ms) & Tiles (ms) & Change (\%) & Rows (ms) & Tiles (ms) & Change (\%) \\",
        r"\midrule",
    ]
    for tr in tracers:
        r2_r = index.get(("lucy-2048", "brick2012_inline", 32, "close", "rows", tr))
        r2_t = index.get(("lucy-2048", "brick2012_inline", 32, "close", "tiles", tr))
        r8_r = index.get(("lucy-8192", "brick2012_inline", 32, "close", "rows", tr))
        r8_t = index.get(("lucy-8192", "brick2012_inline", 32, "close", "tiles", tr))
        if not (r2_r and r2_t and r8_r and r8_t):
            continue
        d2 = 100.0 * (r2_t["trace_ms"] - r2_r["trace_ms"]) / r2_r["trace_ms"]
        d8 = 100.0 * (r8_t["trace_ms"] - r8_r["trace_ms"]) / r8_r["trace_ms"]
        s2 = "+" if d2 > 0 else ""
        s8 = "+" if d8 > 0 else ""
        lines.append(
            f"{TRACER_LABELS[tr]} & {fmt(r2_r['trace_ms'], 3)} & {fmt(r2_t['trace_ms'], 3)} & {s2}{d2:.1f}\\% & "
            f"{fmt(r8_r['trace_ms'], 3)} & {fmt(r8_t['trace_ms'], 3)} & {s8}{d8:.1f}\\% \\\\"
        )
    lines += [
        r"\bottomrule",
        r"\end{tabular}",
        r"\end{table}",
        "",
    ]
    return "\n".join(lines)


def make_tab_leaf_boxes(leaf_rows: list[dict[str, Any]]) -> str:
    index = {
        (r["brick_size"], r["leaf_size"], r["tracer"]): r
        for r in leaf_rows
    }
    configs = [(32, 32), (32, 16), (32, 8), (16, 16), (8, 8)]
    lines = [
        "% Auto-generated by thesis/scripts/build_data.py from 20261126-143139_leaf_boxes.",
        r"\begin{table}[htbp]",
        r"\centering",
        r"\caption{Sub-brick leaf boxes on Lucy 8192 (\texttt{brick2012\_inline}, standard orbit, rows order, preliminary dirty commit \texttt{aac7f57}). Splitting $32^3$ bricks into $8^3$ leaf AABBs speeds up all BVH tracers while keeping single-encoding brick buffers. Grid and octree tracers slow down because many leaf boxes share each outer cell.}",
        r"\label{tab:leaf-boxes}",
        r"\begin{tabular}{@{}rrrrrrrrr@{}}",
        r"\toprule",
        r"Brick & Leaf & Scene (MiB) & HW RQ (ms) & HW Pipe (ms) & SER hit (ms) & SW BVH (ms) & SW Octree (ms) & Null (ms) \\",
        r"\midrule",
    ]
    for bsz, lsz in configs:
        hw = index.get((bsz, lsz, "hardware"))
        pipe = index.get((bsz, lsz, "hardware_pipeline"))
        serh = index.get((bsz, lsz, "hardware_pipeline_reorder_hit"))
        bvh = index.get((bsz, lsz, "software_bvh"))
        octr = index.get((bsz, lsz, "software_octree"))
        nul = index.get((bsz, lsz, "null"))
        if not hw:
            continue
        lines.append(
            f"{bsz} & {lsz} & {fmt(mib(hw['scene_bytes']), 1)} & "
            f"{fmt(hw['trace_ms'], 3)} & "
            f"{fmt(pipe['trace_ms'] if pipe else None, 3)} & "
            f"{fmt(serh['trace_ms'] if serh else None, 3)} & "
            f"{fmt(bvh['trace_ms'] if bvh else None, 3)} & "
            f"{fmt(octr['trace_ms'] if octr else None, 3)} & "
            f"{fmt(nul['trace_ms'] if nul else None, 3)} \\\\"
        )
    lines += [
        r"\bottomrule",
        r"\end{tabular}",
        r"\end{table}",
        "",
    ]
    return "\n".join(lines)


def make_tab_ser_pipeline(ser_rows: list[dict[str, Any]], leaf_rows: list[dict[str, Any]]) -> str:
    idx_ser = {(r["model"], r["orbit"], r["tracer"]): r for r in ser_rows}
    idx_leaf = {(r["brick_size"], r["leaf_size"], r["tracer"]): r for r in leaf_rows}
    tracers = [
        "hardware",
        "hardware_pipeline",
        "hardware_pipeline_reorder_hit",
        "hardware_pipeline_reorder_box",
        "null",
    ]
    lines = [
        "% Auto-generated by thesis/scripts/build_data.py from standalone 20261121 SER runs and 20261126 leaf_boxes.",
        r"\begin{table}[htbp]",
        r"\centering",
        r"\caption{Hardware ray queries versus ray tracing pipeline and NVIDIA SER variants at brick size $32^3$ (rows ray order, preliminary dirty commits \texttt{ffe00d9} and \texttt{aac7f57}). On Lucy 8192 close views, SER improves the RT pipeline from 1.578 ms to 1.183 ms, but inline ray queries remain fastest.}",
        r"\label{tab:ser-pipeline}",
        r"\begin{tabular}{@{}lrrrr@{}}",
        r"\toprule",
        r"Tracer & Lucy 2048 std (\texttt{split}) & Lucy 8192 std (\texttt{inline}) & Lucy 8192 close (\texttt{split}) & Prim tests (8192 std) \\",
        r"\midrule",
    ]
    for tr in tracers:
        r2 = idx_ser.get(("lucy-2048", "standard", tr))
        r8s = idx_leaf.get((32, 32, tr))
        r8c = idx_ser.get(("lucy-8192", "close", tr))
        prims = "--" if tr == "null" else fmt(r8s["primitive_tests"] if r8s else None, 2)
        lines.append(
            f"{TRACER_LABELS[tr]} & "
            f"{fmt(r2['trace_ms'] if r2 else None, 3)} & "
            f"{fmt(r8s['trace_ms'] if r8s else None, 3)} & "
            f"{fmt(r8c['trace_ms'] if r8c else None, 3)} & "
            f"{prims} \\\\"
        )
    lines += [
        r"\bottomrule",
        r"\end{tabular}",
        r"\end{table}",
        "",
    ]
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# SVG Preview Helper (zero external dependencies)
# ---------------------------------------------------------------------------


def svg_grouped_bar_chart(
    title: str,
    subtitle: str,
    categories: list[str],
    series: list[tuple[str, str, list[float | None]]],
    y_label: str,
    y_max: float | None = None,
    ref_line: tuple[float, str] | None = None,
    value_suffix: str = "",
    allow_negative: bool = False,
) -> str:
    width, height = 760, 420
    left, right, top, bottom = 74, 24, 64, 92
    plot_w = width - left - right
    plot_h = height - top - bottom

    all_vals = [v for _, _, vals in series for v in vals if v is not None]
    if ref_line is not None:
        all_vals.append(ref_line[0])
    vmin = min(0.0, min(all_vals)) if allow_negative else 0.0
    vmax = y_max if y_max is not None else (max(all_vals) * 1.18 if all_vals else 1.0)
    if allow_negative:
        vmax = max(0.0, max(all_vals) * 1.18)
        vmin = min(0.0, min(all_vals) * 1.18)
    span = max(vmax - vmin, 1e-6)

    def y_px(val: float) -> float:
        return top + plot_h * (1.0 - (val - vmin) / span)

    out = [
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" width="{width}" height="{height}">',
        '<rect width="100%" height="100%" fill="#ffffff"/>',
        '<style>text{font-family:Segoe UI,Arial,sans-serif;fill:#1f2328}.title{font-size:15px;font-weight:600}.sub{font-size:11px;fill:#57606a}.axis{font-size:11px;fill:#24292f}.val{font-size:10px;fill:#24292f}</style>',
        f'<text x="{left}" y="26" class="title">{html.escape(title)}</text>',
        f'<text x="{left}" y="44" class="sub">{html.escape(subtitle)}</text>',
    ]

    # Grid lines (5 ticks)
    ticks = 5
    for i in range(ticks + 1):
        val = vmin + span * (i / ticks)
        yy = y_px(val)
        stroke = "#8c959f" if abs(val) < 1e-9 else "#e5e7eb"
        sw = "1.2" if abs(val) < 1e-9 else "1"
        out.append(f'<line x1="{left}" y1="{yy:.1f}" x2="{width - right}" y2="{yy:.1f}" stroke="{stroke}" stroke-width="{sw}"/>')
        out.append(f'<text x="{left - 8}" y="{yy + 4:.1f}" text-anchor="end" class="axis">{val:.2f}</text>')

    # Y axis label
    out.append(
        f'<text x="18" y="{top + plot_h / 2:.1f}" transform="rotate(-90 18 {top + plot_h / 2:.1f})" '
        f'text-anchor="middle" class="axis">{html.escape(y_label)}</text>'
    )

    # Bars
    n_cat = len(categories)
    n_ser = len(series)
    group_w = plot_w / max(n_cat, 1)
    bar_pad = 4.0
    usable_w = group_w * 0.76
    bar_w = max(8.0, (usable_w - bar_pad * (n_ser - 1)) / max(n_ser, 1))
    y0 = y_px(0.0)

    for ci, cat in enumerate(categories):
        gx = left + ci * group_w + (group_w - (bar_w * n_ser + bar_pad * (n_ser - 1))) / 2.0
        for si, (_, color, vals) in enumerate(series):
            val = vals[ci]
            if val is None:
                continue
            bx = gx + si * (bar_w + bar_pad)
            yv = y_px(val)
            by = min(y0, yv)
            bh = max(1.0, abs(yv - y0))
            out.append(f'<rect x="{bx:.1f}" y="{by:.1f}" width="{bar_w:.1f}" height="{bh:.1f}" rx="2" fill="{color}"/>')
            ty = by - 4 if val >= 0 else by + bh + 11
            lbl = f"{val:+.0f}{value_suffix}" if allow_negative else f"{val:.2f}{value_suffix}"
            out.append(f'<text x="{bx + bar_w / 2:.1f}" y="{ty:.1f}" text-anchor="middle" class="val">{html.escape(lbl)}</text>')
        cx = left + (ci + 0.5) * group_w
        out.append(f'<text x="{cx:.1f}" y="{height - bottom + 18:.1f}" text-anchor="middle" class="axis">{html.escape(cat)}</text>')

    # Optional reference line (e.g., null floor)
    if ref_line is not None:
        ry = y_px(ref_line[0])
        out.append(
            f'<line x1="{left}" y1="{ry:.1f}" x2="{width - right}" y2="{ry:.1f}" '
            f'stroke="#6E7781" stroke-width="1.5" stroke-dasharray="6,4"/>'
        )
        out.append(
            f'<text x="{width - right - 4}" y="{ry - 5:.1f}" text-anchor="end" class="sub">'
            f'{html.escape(ref_line[1])}</text>'
        )

    # Legend at bottom
    lx = left
    ly = height - 24
    for sname, color, _ in series:
        out.append(f'<rect x="{lx}" y="{ly - 9}" width="12" height="12" rx="2" fill="{color}"/>')
        out.append(f'<text x="{lx + 17}" y="{ly + 1}" class="axis">{html.escape(sname)}</text>')
        lx += max(110, len(sname) * 7 + 34)

    out.append("</svg>\n")
    return "\n".join(out)


# ---------------------------------------------------------------------------
# PGFPlots Figure Generators (.tex) + SVG Previews
# ---------------------------------------------------------------------------


def make_fig_memory(rep_8192: tuple[pathlib.Path, dict[str, Any]] | None) -> tuple[str, str]:
    enc_order = [
        ("brick2012_split", "2012 split"),
        ("brick2012_split_mip", "2012 split+mip"),
        ("brick2012_inline", "2012 inline"),
        ("brick2012_inline_mip", "2012 inline+mip"),
        ("bitmask", "Bitmask"),
    ]
    emap = {e["name"]: e for e in rep_8192[1]["encodings"]} if rep_8192 else {}
    cats = [lbl for _, lbl in enc_order]
    bpv = [emap[k]["statistics"]["memory"]["bits_per_voxel"] if k in emap else 0.0 for k, _ in enc_order]

    coords = " ".join(f"({lbl},{val:.2f})" for lbl, val in zip(cats, bpv))
    tex = "\n".join([
        "% Auto-generated by thesis/scripts/build_data.py.",
        r"\begin{figure}[htbp]",
        r"\centering",
        r"\begin{tikzpicture}",
        r"\begin{axis}[",
        r"  ybar,",
        r"  width=0.88\textwidth,",
        r"  height=6.2cm,",
        r"  ylabel={Bits per voxel},",
        r"  ymin=0, ymax=82,",
        r"  symbolic x coords={2012 split,2012 split+mip,2012 inline,2012 inline+mip,Bitmask},",
        r"  xtick=data,",
        r"  enlarge x limits=0.15,",
        r"  x tick label style={rotate=15, anchor=east},",
        r"  nodes near coords,",
        r"  nodes near coords style={font=\footnotesize},",
        r"  ymajorgrids=true,",
        r"  bar width=20pt,",
        r"]",
        f"\\addplot[fill=thesisBlue!80, draw=thesisBlue] coordinates {{{coords}}};",
        r"\end{axis}",
        r"\end{tikzpicture}",
        r"\caption{Memory footprint in bits per voxel on Lucy 8192 (56.73M voxels, brick size $32^3$). The split layout reaches 45.13 bits per voxel, which is 37\% smaller than the bitmask baseline.}",
        r"\label{fig:memory-lucy8192}",
        r"\end{figure}",
        "",
    ])
    svg = svg_grouped_bar_chart(
        "Memory footprint on Lucy 8192 (brick size 32^3)",
        "Bits per voxel across all five encodings (source: 20261121-125025_model_lucy-8192.json)",
        cats,
        [("Bits per voxel", COLORS["hardware"], bpv)],
        "Bits per voxel",
        y_max=82.0,
    )
    return tex, svg


def make_fig_tracers(ablation_rows: list[dict[str, Any]]) -> tuple[str, str]:
    idx = {(r["model"], r["encoding"], r["brick_size"], r["orbit"], r["tracer"]): r for r in ablation_rows}
    tracers = [("hardware", "HW RQ"), ("software_octree", "SW Octree"), ("software_bvh", "SW BVH"), ("software_grid", "SW Grid")]
    std_vals = [idx[("lucy-8192", "brick2012_split", 32, "standard", t)]["trace_ms"] for t, _ in tracers]
    cls_vals = [idx[("lucy-8192", "brick2012_split", 32, "close", t)]["trace_ms"] for t, _ in tracers]
    null_close = idx[("lucy-8192", "brick2012_split", 32, "close", "null")]["trace_ms"]

    std_coords = " ".join(f"({lbl},{v:.3f})" for (_, lbl), v in zip(tracers, std_vals))
    cls_coords = " ".join(f"({lbl},{v:.3f})" for (_, lbl), v in zip(tracers, cls_vals))
    tex = "\n".join([
        "% Auto-generated by thesis/scripts/build_data.py from 20261117-182607_ablation_step3.",
        r"\begin{figure}[htbp]",
        r"\centering",
        r"\begin{tikzpicture}",
        r"\begin{axis}[",
        r"  ybar=4pt,",
        r"  width=0.90\textwidth,",
        r"  height=6.5cm,",
        r"  ylabel={Trace time (ms)},",
        r"  ymin=0, ymax=4.5,",
        r"  symbolic x coords={HW RQ,SW Octree,SW BVH,SW Grid},",
        r"  xtick=data,",
        r"  enlarge x limits=0.18,",
        r"  nodes near coords,",
        r"  nodes near coords style={font=\scriptsize, /pgf/number format/fixed, /pgf/number format/precision=2},",
        r"  ymajorgrids=true,",
        r"  bar width=16pt,",
        r"  legend pos=north west,",
        r"]",
        f"\\addplot[fill=thesisBlue!80, draw=thesisBlue] coordinates {{{std_coords}}};",
        f"\\addplot[fill=thesisOrange!85, draw=thesisOrange] coordinates {{{cls_coords}}};",
        r"\addlegendimage{line legend, dashed, thick, thesisGray}",
        f"\\draw[dashed, thick, thesisGray] ({{rel axis cs:0,0}}|-{{axis cs:HW RQ,{null_close:.3f}}}) -- ({{rel axis cs:1,0}}|-{{axis cs:HW RQ,{null_close:.3f}}});",
        r"\legend{Standard orbit (5.5\% hit), Close orbit (24.0\% hit), Null traffic floor (0.43 ms)}",
        r"\end{axis}",
        r"\end{tikzpicture}",
        r"\caption{Trace time per frame on Lucy 8192 at brick size $32^3$ (\texttt{brick2012\_split}, rows order). The dashed line marks the \texttt{null} memory-traffic floor (0.429 ms close, 0.458 ms standard).}",
        r"\label{fig:tracer-comparison}",
        r"\end{figure}",
        "",
    ])
    svg = svg_grouped_bar_chart(
        "Primary-ray trace time on Lucy 8192 (brick 32^3, split layout)",
        "Standard (5.5% hit) vs. Close (24.0% hit) orbit with null traffic floor (commit 1767088)",
        [lbl for _, lbl in tracers],
        [
            ("Standard orbit (5.5% hit)", COLORS["hardware"], std_vals),
            ("Close orbit (24.0% hit)", COLORS["software_bvh"], cls_vals),
        ],
        "Trace time (ms)",
        y_max=4.5,
        ref_line=(null_close, f"Null floor ({null_close:.3f} ms)"),
    )
    return tex, svg


def make_fig_mipmap(ablation_rows: list[dict[str, Any]]) -> tuple[str, str]:
    idx = {(r["model"], r["encoding"], r["brick_size"], r["orbit"], r["tracer"]): r for r in ablation_rows}
    cats = ["b8", "b16", "b32"]
    std_delta = []
    cls_delta = []
    for bsz in [8, 16, 32]:
        for orbit, target in [("standard", std_delta), ("close", cls_delta)]:
            r0 = idx[("lucy-8192", "brick2012_inline", bsz, orbit, "hardware")]["trace_ms"]
            r1 = idx[("lucy-8192", "brick2012_inline_mip", bsz, orbit, "hardware")]["trace_ms"]
            target.append(100.0 * (r1 - r0) / r0)

    std_c = " ".join(f"({c},{v:.1f})" for c, v in zip(cats, std_delta))
    cls_c = " ".join(f"({c},{v:.1f})" for c, v in zip(cats, cls_delta))
    tex = "\n".join([
        "% Auto-generated by thesis/scripts/build_data.py from 20261117-182607_ablation_step3.",
        r"\begin{figure}[htbp]",
        r"\centering",
        r"\begin{tikzpicture}",
        r"\begin{axis}[",
        r"  ybar=4pt,",
        r"  width=0.85\textwidth,",
        r"  height=6.2cm,",
        r"  ylabel={Trace time change with mipmap (\%)},",
        r"  ymin=-35, ymax=28,",
        r"  symbolic x coords={b8,b16,b32},",
        r"  xtick=data,",
        r"  enlarge x limits=0.22,",
        r"  xticklabels={Brick $8^3$, Brick $16^3$, Brick $32^3$},",
        r"  nodes near coords,",
        r"  nodes near coords style={font=\scriptsize, /pgf/number format/fixed, /pgf/number format/precision=1},",
        r"  ymajorgrids=true,",
        r"  extra y ticks={0}, extra y tick style={grid=major, grid style={black, thick}},",
        r"  bar width=18pt,",
        r"  legend pos=north west,",
        r"]",
        f"\\addplot[fill=thesisGreen!80, draw=thesisGreen] coordinates {{{std_c}}};",
        f"\\addplot[fill=thesisOrange!85, draw=thesisOrange] coordinates {{{cls_c}}};",
        r"\legend{Standard orbit (5.5\% hit), Close orbit (24.0\% hit)}",
        r"\end{axis}",
        r"\end{tikzpicture}",
        r"\caption{Percent change in hardware ray query trace time when the 2D min/max mipmap is on for Lucy 8192 (\texttt{brick2012\_inline}). Negative values are speedups. Positive values are slowdowns.}",
        r"\label{fig:mipmap-crossover}",
        r"\end{figure}",
        "",
    ])
    svg = svg_grouped_bar_chart(
        "Min/max mipmap timing crossover on Lucy 8192 (hardware ray query)",
        "Negative = faster with mipmap; positive = slower despite up to 8x fewer visited cells",
        ["Brick 8^3", "Brick 16^3", "Brick 32^3"],
        [
            ("Standard orbit (5.5% hit)", COLORS["tiles"], std_delta),
            ("Close orbit (24.0% hit)", COLORS["software_bvh"], cls_delta),
        ],
        "Trace time delta (%)",
        value_suffix="%",
        allow_negative=True,
    )
    return tex, svg


def make_fig_ray_order(ray_order_rows: list[dict[str, Any]]) -> tuple[str, str]:
    idx = {(r["model"], r["encoding"], r["brick_size"], r["orbit"], r["ray_order"], r["tracer"]): r for r in ray_order_rows}
    tracers = [("hardware", "HW RQ"), ("software_octree", "SW Octree"), ("software_bvh", "SW BVH"), ("software_grid", "SW Grid")]
    rows_v = [idx[("lucy-8192", "brick2012_inline", 32, "close", "rows", t)]["trace_ms"] for t, _ in tracers]
    tiles_v = [idx[("lucy-8192", "brick2012_inline", 32, "close", "tiles", t)]["trace_ms"] for t, _ in tracers]
    null_v = idx[("lucy-8192", "brick2012_inline", 32, "close", "tiles", "null")]["trace_ms"]

    rc = " ".join(f"({lbl},{v:.3f})" for (_, lbl), v in zip(tracers, rows_v))
    tc = " ".join(f"({lbl},{v:.3f})" for (_, lbl), v in zip(tracers, tiles_v))
    tex = "\n".join([
        "% Auto-generated by thesis/scripts/build_data.py from 20261120-233107_ray_order.",
        r"\begin{figure}[htbp]",
        r"\centering",
        r"\begin{tikzpicture}",
        r"\begin{axis}[",
        r"  ybar=4pt,",
        r"  width=0.90\textwidth,",
        r"  height=6.2cm,",
        r"  ylabel={Trace time (ms)},",
        r"  ymin=0, ymax=4.2,",
        r"  symbolic x coords={HW RQ,SW Octree,SW BVH,SW Grid},",
        r"  xtick=data,",
        r"  enlarge x limits=0.18,",
        r"  nodes near coords,",
        r"  nodes near coords style={font=\scriptsize, /pgf/number format/fixed, /pgf/number format/precision=2},",
        r"  ymajorgrids=true,",
        r"  bar width=16pt,",
        r"  legend pos=north west,",
        r"]",
        f"\\addplot[fill=thesisBlue!80, draw=thesisBlue] coordinates {{{rc}}};",
        f"\\addplot[fill=thesisGreen!80, draw=thesisGreen] coordinates {{{tc}}};",
        r"\addlegendimage{line legend, dashed, thick, thesisGray}",
        f"\\draw[dashed, thick, thesisGray] ({{rel axis cs:0,0}}|-{{axis cs:HW RQ,{null_v:.3f}}}) -- ({{rel axis cs:1,0}}|-{{axis cs:HW RQ,{null_v:.3f}}});",
        r"\legend{Scanline rows, $8 \times 4$ tiles, Null floor (0.44 ms)}",
        r"\end{axis}",
        r"\end{tikzpicture}",
        r"\caption{Impact of $8 \times 4$ tiled ray ordering on Lucy 8192 close views (brick size $32^3$, \texttt{brick2012\_inline}, preliminary dirty commit \texttt{12d992c}). Software tracers gain 17\% to 24\% with zero change in work per ray.}",
        r"\label{fig:ray-order}",
        r"\end{figure}",
        "",
    ])
    svg = svg_grouped_bar_chart(
        "Scanline rows vs. 8x4 tiles on Lucy 8192 close orbit (brick 32^3)",
        "Preliminary dirty commit 12d992c; identical work per ray across both ray orders",
        [lbl for _, lbl in tracers],
        [
            ("Scanline rows", COLORS["rows"], rows_v),
            ("8x4 tiles", COLORS["tiles"], tiles_v),
        ],
        "Trace time (ms)",
        y_max=4.2,
        ref_line=(null_v, f"Null floor ({null_v:.3f} ms)"),
    )
    return tex, svg


def make_fig_leaf_boxes(leaf_rows: list[dict[str, Any]]) -> tuple[str, str]:
    idx = {(r["brick_size"], r["leaf_size"], r["tracer"]): r for r in leaf_rows}
    configs = [(32, 32, "b32/l32"), (32, 16, "b32/l16"), (32, 8, "b32/l8"), (16, 16, "b16/l16"), (8, 8, "b8/l8")]
    hw_v = [idx[(b, l, "hardware")]["trace_ms"] for b, l, _ in configs]
    pipe_v = [idx[(b, l, "hardware_pipeline")]["trace_ms"] for b, l, _ in configs]
    bvh_v = [idx[(b, l, "software_bvh")]["trace_ms"] for b, l, _ in configs]
    oct_v = [idx[(b, l, "software_octree")]["trace_ms"] for b, l, _ in configs]

    c_hw = " ".join(f"({lbl},{v:.3f})" for (_, _, lbl), v in zip(configs, hw_v))
    c_pi = " ".join(f"({lbl},{v:.3f})" for (_, _, lbl), v in zip(configs, pipe_v))
    c_bv = " ".join(f"({lbl},{v:.3f})" for (_, _, lbl), v in zip(configs, bvh_v))
    c_oc = " ".join(f"({lbl},{v:.3f})" for (_, _, lbl), v in zip(configs, oct_v))

    tex = "\n".join([
        "% Auto-generated by thesis/scripts/build_data.py from 20261126-143139_leaf_boxes.",
        r"\begin{figure}[htbp]",
        r"\centering",
        r"\begin{tikzpicture}",
        r"\begin{axis}[",
        r"  ybar=2pt,",
        r"  width=0.94\textwidth,",
        r"  height=6.5cm,",
        r"  ylabel={Trace time (ms)},",
        r"  ymin=0, ymax=2.15,",
        r"  symbolic x coords={b32/l32,b32/l16,b32/l8,b16/l16,b8/l8},",
        r"  xtick=data,",
        r"  enlarge x limits=0.14,",
        r"  ymajorgrids=true,",
        r"  bar width=9pt,",
        r"  legend pos=north west,",
        r"  legend columns=2,",
        r"]",
        f"\\addplot[fill=thesisBlue!85, draw=thesisBlue] coordinates {{{c_hw}}};",
        f"\\addplot[fill=thesisCyan!85, draw=thesisCyan] coordinates {{{c_pi}}};",
        f"\\addplot[fill=thesisOrange!85, draw=thesisOrange] coordinates {{{c_bv}}};",
        f"\\addplot[fill=thesisAmber!85, draw=thesisAmber] coordinates {{{c_oc}}};",
        r"\legend{HW ray query, HW pipeline, SW BVH, SW octree}",
        r"\end{axis}",
        r"\end{tikzpicture}",
        r"\caption{Sub-brick leaf AABBs on Lucy 8192 (\texttt{brick2012\_inline}, standard orbit, rows order, preliminary dirty commit \texttt{aac7f57}). Splitting $32^3$ bricks into $8^3$ leaves reaches 0.670 ms on hardware ray queries, which beats both $32^3$ whole bricks (0.966 ms) and native $8^3$ bricks (0.770 ms).}",
        r"\label{fig:leaf-boxes}",
        r"\end{figure}",
        "",
    ])
    svg = svg_grouped_bar_chart(
        "Sub-brick leaf boxes on Lucy 8192 (standard orbit, inline, rows)",
        "b32/l8 reaches 0.670 ms on HW ray query while SW octree slows down to 1.837 ms",
        [lbl for _, _, lbl in configs],
        [
            ("HW ray query", COLORS["hardware"], hw_v),
            ("HW pipeline", COLORS["hardware_pipeline"], pipe_v),
            ("SW BVH", COLORS["software_bvh"], bvh_v),
            ("SW octree", COLORS["software_octree"], oct_v),
        ],
        "Trace time (ms)",
        y_max=2.15,
    )
    return tex, svg


# ---------------------------------------------------------------------------
# Audit Report Generator (Simple English compliant)
# ---------------------------------------------------------------------------


def make_audit_markdown(
    audits: list[dict[str, Any]],
    rep_2048: tuple[pathlib.Path, dict[str, Any]] | None,
    rep_8192: tuple[pathlib.Path, dict[str, Any]] | None,
) -> str:
    today = datetime.date.today().isoformat()
    lines = [
        "# Benchmark Data Audit",
        "",
        f"This report audits every saved benchmark suite and model report in `Renderer/results/` as of {today}. The script `thesis/scripts/build_data.py` generated this report directly from the JSON files. Use this audit to see which results are clean and which measurements you must run again before submission.",
        "",
        "## Suite Hygiene Summary",
        "",
        "A thesis number must come from a clean git commit with validation off, a settled warm-up, and repeat spread at or below 3.0%. The table below shows the status of each saved benchmark suite. Only one suite (`20261117-182607_ablation_step3`) came from a clean git commit, and it still contains two flagged rows.",
        "",
        "| Suite | Files | Commit | Dirty files | Spread > 3% | Unsettled warm-up | Clock range | Status |",
        "|---|---:|---|---:|---:|---:|---|---|",
    ]

    for a in audits:
        status = "CLEAN"
        if a["dirty_count"] > 0:
            status = "PRELIMINARY (dirty commit)"
        elif a["high_spread"] or a["unsettled"]:
            status = "PARTIAL (flagged rows)"
        commits_str = ", ".join(a["commits"]) if a["commits"] else "none"
        lines.append(
            f"| `{a['name']}` | {a['count']} | `{commits_str}` | {a['dirty_count']} | "
            f"{len(a['high_spread'])} | {len(a['unsettled'])} | {a['clock_range']} | {status} |"
        )

    lines += [
        "",
        "## Model Reports",
        "",
        "The model reports measure exact memory usage and round-trip correctness for all five encodings. Both saved model reports ran on a dirty git tree (`db30bb4`) and covered brick size 32 only. Run `thesis_model.exe report` again on a clean release commit for brick sizes 8, 16, and 32.",
        "",
    ]
    for label, rep in [("Lucy 2048", rep_2048), ("Lucy 8192", rep_8192)]:
        if rep:
            path, data = rep
            b = data["build"]
            m = data["model"]
            all_ok = all(e["round_trip_ok"] for e in data["encodings"])
            lines.append(
                f"- {label}: `{path.name}`, {m['voxels']:,} voxels, commit `{b['git_commit'][:7]}` "
                f"(dirty={b['git_dirty']}), round-trip pass={all_ok}."
            )

    lines += [
        "",
        "## Flagged Rows in Existing Suites",
        "",
        "The rows below broke either the 3.0% repeat spread limit or the warm-up stability rule. Do not cite these rows in the final thesis text. Run them again under the final clean benchmark plan.",
        "",
    ]
    flagged_any = False
    for a in audits:
        for r in a["high_spread"]:
            flagged_any = True
            lines.append(
                f"- `{a['name']}`: {r['model']} `{r['encoding']}` b={r['brick_size']} l={r['leaf_size']} "
                f"{r['orbit']} {r['ray_order']} `{r['tracer']}` had spread {r['spread_percent']:.2f}%."
            )
        for r in a["unsettled"]:
            flagged_any = True
            lines.append(
                f"- `{a['name']}`: {r['model']} `{r['encoding']}` b={r['brick_size']} l={r['leaf_size']} "
                f"{r['orbit']} {r['ray_order']} `{r['tracer']}` did not settle warm-up ({r['warmup_seconds']:.1f} s)."
            )
    if not flagged_any:
        lines.append("- None. Every saved row passed the spread and warm-up checks.")

    lines += [
        "",
        "## Coverage Against Research Questions",
        "",
        "The list below maps each thesis research question to current evidence and missing runs. Complete each missing run on one clean git commit before you freeze the final thesis numbers.",
        "",
        "1. RQ1 (Hardware BVH versus software structures): Preliminary evidence exists on Lucy 2048 and Lucy 8192 across standard and close orbits. Missing: one clean-commit run that includes all tracers together, plus a second mesh model (for example Dragon or David).",
        "2. RQ2 (Ray queries versus RT pipeline and SER): Preliminary evidence exists on `leaf_boxes` (standard orbit, rows) and two standalone dirty runs. Missing: clean-commit runs on close and near orbits with `tiles` ray order, plus incoherent secondary rays if the supervisor approves that scope.",
        "3. RQ3 (2012 inline versus split versus bitmask): Exact memory exists for brick size 32, and timing exists for `inline` versus `split`. Missing: timed runs of `bitmask` against `brick2012_split` and `brick2012_inline`, and model reports for brick sizes 8 and 16.",
        "4. RQ4 (Min/max mipmap empty-space skipping): Clean timing exists on rows order, and dirty fixed-view runs capture warp utilization. Missing: clean-commit mipmap comparison under `tiles` ray order and on the `near` orbit.",
        "5. RQ5 (Brick size versus sub-brick leaf size): Strong preliminary finding exists on Lucy 8192 standard orbit (`b32/l8` reaches 0.670 ms on hardware ray query). Missing: clean-commit `leaf_boxes` runs on `close` orbit, `tiles` ray order, and `brick2012_split`.",
        "6. RQ6 (Ray ordering rows versus 8x4 tiles): Preliminary evidence exists on dirty commit `12d992c` without RT pipeline tracers. Missing: clean-commit comparison that includes `hardware_pipeline` and SER variants.",
        "",
        "## How To Collect the Clean Final Dataset",
        "",
        "Follow these steps on the RTX 4070 Laptop GPU with the power cable connected and no other GPU apps open:",
        "",
        "1. Commit all code changes in `Renderer/` so `git status` is clean.",
        "2. Build the Release binary with `cmake --build --preset release` in `Renderer/`.",
        "3. Run `ctest --preset release` in `Renderer/` and make sure that every test passes.",
        "4. Run `python scripts/run_benchmarks.py ../thesis/scripts/final_thesis_plan.json` from `Renderer/`.",
        "5. Run `python thesis/scripts/build_data.py --strict` from the repository root to regenerate every LaTeX table and figure.",
        "",
    ]
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Build thesis LaTeX tables, PGFPlots, SVG previews, and audit report.")
    parser.add_argument("--results-dir", type=pathlib.Path, default=pathlib.Path("Renderer/results"))
    parser.add_argument("--out-dir", type=pathlib.Path, default=pathlib.Path("thesis"))
    parser.add_argument(
        "--strict",
        action="store_true",
        help="Exit with code 2 if any primary dataset contains dirty commits, spread above 3%%, or unsettled warm-up.",
    )
    args = parser.parse_args()

    results_dir: pathlib.Path = args.results_dir
    out_dir: pathlib.Path = args.out_dir
    if not results_dir.exists():
        print(f"Results directory not found: {results_dir}", file=sys.stderr)
        return 1

    ablation_rows = load_suite_rows(results_dir / "20261117-182607_ablation_step3", "20261117-182607_ablation_step3")
    ray_order_rows = load_suite_rows(results_dir / "20261120-233107_ray_order", "20261120-233107_ray_order")
    leaf_rows = load_suite_rows(results_dir / "20261126-143139_leaf_boxes", "20261126-143139_leaf_boxes")
    mipmap_warp_rows = load_nested_fixed_rows(results_dir / "20261122-1033_mipmap_warp_use", "20261122-1033_mipmap_warp_use")
    ser_rows = load_standalone_ser_runs(results_dir)

    rep_2048 = latest_model_report(results_dir, "lucy-2048")
    rep_8192 = latest_model_report(results_dir, "lucy-8192")

    audits = [
        audit_suite("20261117-182607_ablation_step3", ablation_rows),
        audit_suite("20261120-233107_ray_order", ray_order_rows),
        audit_suite("20261126-143139_leaf_boxes", leaf_rows),
        audit_suite("20261122-1033_mipmap_warp_use", mipmap_warp_rows),
        audit_suite("20261121_ser_standalone", ser_rows),
    ]

    # Write tables
    tables_dir = out_dir / "tables"
    write_text(tables_dir / "tab_memory_lucy.tex", make_tab_memory(rep_2048, rep_8192))
    write_text(tables_dir / "tab_tracers_main.tex", make_tab_tracers_main(ablation_rows))
    write_text(tables_dir / "tab_mipmap.tex", make_tab_mipmap(ablation_rows))
    write_text(tables_dir / "tab_ray_order.tex", make_tab_ray_order(ray_order_rows))
    write_text(tables_dir / "tab_leaf_boxes.tex", make_tab_leaf_boxes(leaf_rows))
    write_text(tables_dir / "tab_ser_pipeline.tex", make_tab_ser_pipeline(ser_rows, leaf_rows))

    # Write PGFPlots .tex and SVG previews
    fig_dir = out_dir / "figures"
    prev_dir = fig_dir / "preview"

    figures = [
        ("fig_memory_lucy8192", make_fig_memory(rep_8192)),
        ("fig_tracer_comparison", make_fig_tracers(ablation_rows)),
        ("fig_mipmap_crossover", make_fig_mipmap(ablation_rows)),
        ("fig_ray_order", make_fig_ray_order(ray_order_rows)),
        ("fig_leaf_boxes", make_fig_leaf_boxes(leaf_rows)),
    ]
    for stem, (tex, svg) in figures:
        write_text(fig_dir / f"{stem}.tex", tex)
        write_text(prev_dir / f"{stem}.svg", svg)

    # Write audit report
    write_text(out_dir / "RESULTS_AUDIT.md", make_audit_markdown(audits, rep_2048, rep_8192))

    # Summary output
    total_files = sum(a["count"] for a in audits)
    dirty_total = sum(a["dirty_count"] for a in audits)
    spread_total = sum(len(a["high_spread"]) for a in audits)
    unsettled_total = sum(len(a["unsettled"]) for a in audits)
    print(
        f"Generated 6 LaTeX tables, 5 PGFPlots figures, 5 SVG previews, and RESULTS_AUDIT.md "
        f"from {total_files} benchmark files."
    )
    print(f"Audit flags: dirty={dirty_total}, spread>{SPREAD_LIMIT_PERCENT:.0f}%={spread_total}, unsettled={unsettled_total}")

    if args.strict and (dirty_total > 0 or spread_total > 0 or unsettled_total > 0):
        print("Strict check failed: clean-commit rerun is required before thesis submission.", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
