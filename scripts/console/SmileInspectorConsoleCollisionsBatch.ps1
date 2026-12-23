# Batch staging-collision report (-collisions): every *.zip in CasesDir, once per requested staging variant.
# For each archive the console writes <OutDir>\<staging>\<zip-stem>-collisions.json, then this script prints a
# one-line-per-case summary table. Cases are never saved, so a re-applied strategy is not persisted.
#
# Example:
#   powershell -File SmileInspectorConsoleCollisionsBatch.ps1 -CasesDir C:\Cases\SI-922 `
#       -Exe ..\..\build\Release_x64\SmileInspectorConsole.exe
#
# Exit code: 0 if every run succeeded, 1 if any archive run returned non-zero.

param(
    [Parameter(Mandatory = $true)][string]$CasesDir,
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$OutDir = (Join-Path $PSScriptRoot "collisions_report"),
    [string]$ConfigDir = "",
    [string[]]$Stagings = @("keep", "simple-average", "simple-max")
)

$ErrorActionPreference = "Continue"

if (-not (Test-Path $CasesDir)) { Write-Error "CasesDir not found: $CasesDir"; exit 1 }
if (-not (Test-Path $Exe)) { Write-Error "Console executable not found: $Exe"; exit 1 }
if ([string]::IsNullOrEmpty($ConfigDir)) { $ConfigDir = Split-Path -Parent (Resolve-Path $Exe) }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$cases = Get-ChildItem -Path $CasesDir -Filter *.zip | Where-Object { $_.Name -notlike ".*" }
if ($cases.Count -eq 0) { Write-Host "No .zip cases in $CasesDir"; exit 0 }

$failed = 0
foreach ($staging in $Stagings) {
    $stagingOut = Join-Path $OutDir $staging
    New-Item -ItemType Directory -Force -Path $stagingOut | Out-Null
    foreach ($case in $cases) {
        Write-Host "[$staging] $($case.Name)"
        & $Exe -collisions --no-sign-in --case $case.FullName --export-folder $stagingOut --staging $staging --config-dir $ConfigDir
        if ($LASTEXITCODE -ne 0) {
            Write-Host "  FAILED exit=$LASTEXITCODE"
            $failed++
        }
    }
}

Write-Host ""
Write-Host "=== summary ==="
foreach ($staging in $Stagings) {
    $stagingOut = Join-Path $OutDir $staging
    foreach ($f in Get-ChildItem -Path $stagingOut -Filter *-collisions.json -ErrorAction SilentlyContinue) {
        $report = Get-Content $f.FullName -Raw | ConvertFrom-Json
        $stages = ($report.Jaws | ForEach-Object { $_.StageCount }) -join "/"
        "{0,-16} {1,-24} stages={2,-8} collisions={3,-5} maxDepth={4:N3} pairs={5} stagesHit={6}" -f `
            $staging, $report.Case, $stages, $report.Summary.CollisionCount, $report.Summary.MaxDepth, `
            $report.Summary.CollidingPairCount, $report.Summary.StagesWithCollisionCount
    }
}

if ($failed -gt 0) { exit 1 }
exit 0
