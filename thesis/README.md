# Thesis Writing Workspace

This folder holds the LaTeX source, chapter drafts, bibliography, generated data tables, vector plots, and audit scripts for the master thesis. Every number in `tables/` and `figures/` comes from saved JSON files in `Renderer/results/`. Do not edit generated files in `tables/` or `figures/` by hand.

## Folder Layout

The folder keeps source prose separate from generated benchmark artifacts:

- `main.tex`: Master LaTeX document that loads the preamble, chapters, and bibliography.
- `preamble.tex`: Shared packages, colorblind-safe PGFPlots colors, and helper macros (`\todo{}`, `\preliminarynote{}`).
- `bibliography.bib`: Verified BibTeX citations for the 2012 paper, voxel structures, GPU ray tracing, and Vulkan specifications.
- `chapters/`: One `.tex` file per chapter plus the abstract and reproducibility appendix.
- `tables/`: Auto-generated LaTeX `booktabs` tables written by `scripts/build_data.py`.
- `figures/`: Auto-generated PGFPlots `.tex` vector charts and `preview/*.svg` browser previews.
- `figures/screenshots/`: Place reproducible PNG screenshots captured with `thesis_renderer.exe --screenshot` here.
- `scripts/build_data.py`: Reads `Renderer/results/` JSON files and generates `RESULTS_AUDIT.md`, `tables/*.tex`, `figures/*.tex`, and `figures/preview/*.svg`.
- `scripts/check_simple_english.py`: Checks Markdown and LaTeX prose against the Simple English rules.
- `scripts/final_thesis_plan.json`: Clean benchmark plan ready for `Renderer/scripts/run_benchmarks.py`.
- `OUTLINE.md`: Chapter-by-chapter thesis blueprint with the thesis spine, research questions, and writing schedule.
- `RESULTS_AUDIT.md`: Automated hygiene audit of every benchmark suite currently in `Renderer/results/`.

## Regenerate Tables and Figures

Run this command from the repository root (`c:\Users\bilge\Belgeler\TUM\Thesis`) whenever you add new benchmark results:

```powershell
python thesis/scripts/build_data.py
```

When you prepare final submission numbers, add `--strict`. The script exits with code 2 if any dataset has a dirty commit, a spread above 3%, or an unsettled warm-up:

```powershell
python thesis/scripts/build_data.py --strict
```

Open any file inside `thesis/figures/preview/` in VS Code or a web browser to inspect the generated charts immediately without a local LaTeX install.

## Check Simple English Rules

Run the automated prose checker from the repository root after you edit any Markdown file or LaTeX chapter:

```powershell
python thesis/scripts/check_simple_english.py thesis/README.md thesis/OUTLINE.md thesis/RESULTS_AUDIT.md thesis/chapters/*.tex
```

Fix every reported violation before you commit your draft.

## Compile the LaTeX Document

This machine does not have `pdflatex` or `latexmk` on `PATH` yet. You have two clean paths to compile `thesis/main.tex` into a PDF:

1. Upload the `thesis/` folder to Overleaf (or connect it to your git repository) and set `main.tex` as the main document.
2. Install TeX Live or MiKTeX locally, then run `.\thesis\build.ps1` from the repository root.

If your TUM chair supplies an official LaTeX class file, replace `\documentclass{scrbook}` in `thesis/main.tex` with the chair class. Keep all files in `chapters/`, `tables/`, `figures/`, and `bibliography.bib` unchanged.

## Capture Reproducible Renderer Screenshots

Save every qualitative figure with `thesis_renderer.exe --screenshot` so the renderer also writes a matching `.txt` command file. Run these example commands from `Renderer/`:

```powershell
# View 9: hit cell kinds (Reproduces Reichl et al. 2012 Fig. 7)
build/src/app/Release/thesis_renderer.exe --model ../Models/lucy-8192.voxels --encoding brick2012_split --brick-size 32 --tracer hardware --view 9 --screenshot ../thesis/figures/screenshots/lucy_hit_cell_kinds.png --camera 35 30 0.35

# View 3: primitive IDs for b32/l32 versus b32/l8
build/src/app/Release/thesis_renderer.exe --model ../Models/lucy-8192.voxels --encoding brick2012_inline --brick-size 32 --leaf-size 8 --tracer hardware --view 3 --screenshot ../thesis/figures/screenshots/lucy_leaf_boxes_b32_l8.png --camera 35 30 0.35

# View =: largest skipped mipmap square
build/src/app/Release/thesis_renderer.exe --model ../Models/lucy-8192.voxels --encoding brick2012_inline_mip --brick-size 32 --tracer hardware --view = --screenshot ../thesis/figures/screenshots/lucy_mipmap_skips.png --camera 35 30 1.0
```

Keep each generated `.txt` command file next to its `.png` inside `thesis/figures/screenshots/` so you can reproduce every figure on demand.
