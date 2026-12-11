# Formats .h/.cpp under source\ with the repo's .clang-format.
#   -Changed  only files this branch touches (the usual mode; see the comment below)
#   -WhatIf   list what would change, touch nothing
#   -Base     revision -Changed compares against, origin/main by default
#   -Stats    measure the formatting debt of the whole tree, change nothing
#   -Check    like -Changed -WhatIf, but exits 1 when something would change (for CI)
param([switch]$WhatIf, [switch]$Changed, [string]$Base = "origin/main", [switch]$Stats, [switch]$Check)

if ($Check) { $Changed = $true; $WhatIf = $true }

# vswhere ships with every VS Installer, so this survives the next version bump:
# the hardcoded "Microsoft Visual Studio\2022\Community" broke on VS2026, which is
# "\18\Community" and moved clang-format into VC\Tools\Llvm\x64\bin.
function Find-ClangFormat
{
    $fromPath = Get-Command clang-format -ErrorAction SilentlyContinue
    if ($fromPath) { return $fromPath.Source }

    $programFilesX86 = ${env:ProgramFiles(x86)}
    if (-not $programFilesX86) { $programFilesX86 = "C:\Program Files (x86)" }
    $vswhere = Join-Path $programFilesX86 "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { return $null }

    $installPath = & $vswhere -latest -prerelease -products * -property installationPath
    if (-not $installPath) { return $null }

    foreach ($rel in "VC\Tools\Llvm\x64\bin\clang-format.exe", "VC\Tools\Llvm\bin\clang-format.exe")
    {
        $candidate = Join-Path $installPath $rel
        if (Test-Path $candidate) { return $candidate }
    }
    return $null
}

$clangFormat = Find-ClangFormat
if (-not $clangFormat)
{
    Write-Error "clang-format not found. Install the 'C++ Clang tools for Windows' VS component or put clang-format on PATH."
    exit 1
}
Write-Host "clang-format: $clangFormat"
& $clangFormat --version

$sourceDir = (Resolve-Path (Join-Path $PSScriptRoot "..\source")).Path

if ($Stats)
{
    # Measured on LF copies with a trailing newline, so the code-style number is not drowned
    # by the two mechanical rules: plain --dry-run flags every line of every CRLF file.
    # Baseline 2026-08-06: 941 files, 184 code style (19.6%), 569 CRLF, 229 no newline at EOF.
    $work = Join-Path ([IO.Path]::GetTempPath()) ("clang-format-stats-" + [Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    $all = @(Get-ChildItem $sourceDir -Include *.h, *.cpp -File -Recurse)
    $crlf = 0
    $noEof = 0
    $back = @{}
    foreach ($file in $all)
    {
        $bytes = [IO.File]::ReadAllBytes($file.FullName)
        if ($bytes -contains 13) { $crlf++ }
        if ($bytes.Length -gt 0 -and $bytes[-1] -ne 10) { $noEof++ }

        $relative = $file.FullName.Substring($sourceDir.Length + 1)
        $text = [IO.File]::ReadAllText($file.FullName) -replace "`r`n", "`n"
        if (-not $text.EndsWith("`n")) { $text += "`n" }
        # Mirror the directory structure: a flat copy would put every file next to the root and
        # .clang-format-ignore, whose patterns are paths, would stop matching -- generated headers
        # would then be counted as debt they are not.
        $copy = Join-Path $work $relative
        New-Item -ItemType Directory -Force -Path (Split-Path $copy) | Out-Null
        [IO.File]::WriteAllText($copy, $text)
        $back[$copy] = $relative
    }
    foreach ($config in ".clang-format", ".clang-format-ignore")
    {
        $path = Join-Path $sourceDir $config
        if (Test-Path $path) { Copy-Item $path (Join-Path $work $config) -Force }
    }

    $style = "file"
    $copies = @(Get-ChildItem $work -File -Recurse -Include *.h, *.cpp)
    $offenders = New-Object System.Collections.Generic.HashSet[string]
    for ($i = 0; $i -lt $copies.Count; $i += 50)
    {
        $slice = $copies[$i..([Math]::Min($i + 49, $copies.Count - 1))]
        foreach ($line in (& $clangFormat --style=$style --dry-run $slice.FullName 2>&1))
        {
            if ($line.ToString() -match '^(.+?):\d+:\d+: warning: code should be clang-formatted')
            {
                [void]$offenders.Add($matches[1])
            }
        }
    }
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue

    $percent = { param($n) [Math]::Round(100.0 * $n / $all.Count, 1) }
    Write-Host "total .h/.cpp   : $($all.Count)"
    Write-Host "code style      : $($offenders.Count) ($(& $percent $offenders.Count)%)"
    Write-Host "CRLF on disk    : $crlf ($(& $percent $crlf)%)"
    Write-Host "no newline @EOF : $noEof ($(& $percent $noEof)%)"
    $offenders | ForEach-Object { $back[$_] } | Sort-Object
    exit 0
}

if ($Changed)
{
    # The whole tree is deliberately left unformatted, so -Changed covers the agreed rule:
    # a file gets formatted when a commit already touches it. Committed, staged, unstaged
    # and brand-new files all count; deleted ones are filtered out by --diff-filter=d.
    $repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
    & git -C $repoRoot rev-parse --verify --quiet "$Base" > $null
    if ($LASTEXITCODE -ne 0)
    {
        Write-Error "Base revision '$Base' not found. Pass -Base with an existing revision."
        exit 1
    }
    $names = @()
    $names += & git -C $repoRoot diff --name-only --diff-filter=d "$Base...HEAD" -- "*.h" "*.cpp"
    $names += & git -C $repoRoot diff --name-only --diff-filter=d -- "*.h" "*.cpp"
    $names += & git -C $repoRoot diff --cached --name-only --diff-filter=d -- "*.h" "*.cpp"
    $names += & git -C $repoRoot ls-files --others --exclude-standard -- "*.h" "*.cpp"
    $files = @($names | Sort-Object -Unique |
        ForEach-Object { Join-Path $repoRoot $_ } |
        Where-Object { $_.StartsWith($sourceDir) -and (Test-Path $_) } |
        Get-Item)
    Write-Host "changed since ${Base}: $($files.Count)"
}
else
{
    # Recurse: plugins keep sources in subfolders (SmileInspectorPlugins\CBCT, Geometry\Nightguard, ...),
    # which the previous per-directory wildcard silently skipped, as it did half of the projects.
    $files = @(Get-ChildItem $sourceDir -Include *.h, *.cpp -File -Recurse)
    Write-Host "files: $($files.Count)"
}

if ($files.Count -eq 0)
{
    Write-Host "nothing to do"
    exit 0
}

if ($WhatIf)
{
    # .clang-format asks for three things at once (LineEnding, InsertNewlineAtEOF and the
    # style proper), and a plain --dry-run does not say which of them a file breaks.
    $style = "file:" + (Join-Path $sourceDir ".clang-format")
    $dirty = @()
    foreach ($file in $files)
    {
        $output = & $clangFormat --style=file --dry-run $file.FullName 2>&1
        if (-not $output) { continue }

        $bytes = [IO.File]::ReadAllBytes($file.FullName)
        $reasons = @()
        if ($bytes -contains 13) { $reasons += "CRLF" }
        if ($bytes.Length -gt 0 -and $bytes[-1] -ne 10) { $reasons += "no newline at EOF" }

        # Whatever is left once the two mechanical rules are taken out: measured on a copy
        # with those already fixed, through a file rather than a pipe, which would recode
        # the non-ASCII comments and report a difference that is not there.
        $probe = Join-Path ([IO.Path]::GetTempPath()) ("clang-format-probe-" + [Guid]::NewGuid().ToString("N") + $file.Extension)
        $text = [IO.File]::ReadAllText($file.FullName) -replace "`r`n", "`n"
        if (-not $text.EndsWith("`n")) { $text += "`n" }
        [IO.File]::WriteAllText($probe, $text)
        if (& $clangFormat --style=$style --dry-run $probe 2>&1) { $reasons += "code style" }
        Remove-Item $probe -Force -ErrorAction SilentlyContinue

        $dirty += [pscustomobject]@{
            Path    = $file.FullName.Substring($sourceDir.Length)
            Reasons = $reasons -join ", "
        }
    }
    Write-Host "would be reformatted: $($dirty.Count)"
    $dirty | ForEach-Object { "{0} -- {1}" -f $_.Path, $_.Reasons }
    if ($Check -and $dirty.Count -gt 0)
    {
        Write-Host "run: scripts\apply_clang_format.ps1 -Changed"
        exit 1
    }
    exit 0
}

# In batches: all 941 paths at once overflow the 32767-character Windows command line
# ("The filename or extension is too long"), and clang-format then silently formats nothing.
$batchSize = 50
for ($i = 0; $i -lt $files.Count; $i += $batchSize)
{
    $batch = $files[$i..([Math]::Min($i + $batchSize - 1, $files.Count - 1))]
    & $clangFormat --style=file -i $batch.FullName
}
Write-Host "done"
