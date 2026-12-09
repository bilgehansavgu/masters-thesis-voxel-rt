param(
    [switch]$Strict,
    [switch]$SkipPdf
)

$ErrorActionPreference = "Stop"
$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
Push-Location $RepoRoot
try {
    $dataArgs = @("thesis/scripts/build_data.py")
    if ($Strict) {
        $dataArgs += "--strict"
    }
    python @dataArgs
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    $proseFiles = @(
        "thesis/README.md",
        "thesis/OUTLINE.md",
        "thesis/RESULTS_AUDIT.md"
    ) + (Get-ChildItem "thesis/chapters/*.tex" | ForEach-Object { $_.FullName })

    python thesis/scripts/check_simple_english.py @proseFiles
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    if ($SkipPdf) {
        Write-Host "Data generation and Simple English checks passed. PDF build skipped."
        exit 0
    }

    $latexmk = Get-Command latexmk -ErrorAction SilentlyContinue
    $pdflatex = Get-Command pdflatex -ErrorAction SilentlyContinue
    if ($latexmk) {
        Push-Location "thesis"
        try {
            latexmk -pdf -interaction=nonstopmode -halt-on-error main.tex
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        } finally {
            Pop-Location
        }
    } elseif ($pdflatex) {
        Push-Location "thesis"
        try {
            pdflatex -interaction=nonstopmode -halt-on-error main.tex
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            bibtex main
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            pdflatex -interaction=nonstopmode -halt-on-error main.tex
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            pdflatex -interaction=nonstopmode -halt-on-error main.tex
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        } finally {
            Pop-Location
        }
    } else {
        Write-Warning "No local LaTeX compiler (latexmk or pdflatex) was found on PATH. Upload thesis/ to Overleaf or install TeX Live."
    }
} finally {
    Pop-Location
}
