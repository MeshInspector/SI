# MSVC Code Analysis (/analyze) of our projects - everything outside thirdparty\. The settings are injected through
# ForceImportBeforeCppTargets; our projects compile into build\analyze\temp\, apart from the normal build.
#
#   -Configuration  Release (default) or Debug
#   -RuleSet        ruleset name or path, NativeRecommendedRules.ruleset by default
#   -Jobs           MSBuild -m:N, 0 = one per core; lower it if RAM runs out
#   -Incremental    keep the previous run and re-analyze only what changed
#   -ReportOnly     make the report again from the SARIF logs of the last run, without building
#
# Output in build\analyze\report\: findings.csv (our findings, deduplicated, from the SARIF logs of every unit),
# sarif\, analyze-warnings.log, analyze.binlog.
param(
    [ValidateSet("Release", "Debug")][string]$Configuration = "Release",
    [string]$RuleSet = "NativeRecommendedRules.ruleset",
    [int]$Jobs = 0,
    [switch]$Incremental,
    [switch]$ReportOnly
)

$ErrorActionPreference = "Stop"

$repo = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$analyzeDir = Join-Path $repo "build\analyze"
$tempDir = Join-Path $analyzeDir "temp\"
$reportDir = Join-Path $analyzeDir "report"
$propsFile = Join-Path $analyzeDir "msvc_analyze.props"

$warningsLog = Join-Path $reportDir "analyze-warnings.log"
$exitCode = 0
$timer = [System.Diagnostics.Stopwatch]::new()
if ($ReportOnly) {
    if (-not (Test-Path $tempDir)) { throw "No analysis to report in $tempDir" }
} else {
    # --- Visual Studio, MSBuild and the ruleset ---------------------------------------------------
    $programFilesX86 = ${env:ProgramFiles(x86)}
    if (-not $programFilesX86) { $programFilesX86 = "C:\Program Files (x86)" }
    $vswhere = Join-Path $programFilesX86 "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found: is Visual Studio installed?" }
    $vsPath = & $vswhere -latest -prerelease -products * -requires Microsoft.Component.MSBuild -property installationPath
    if (-not $vsPath) { throw "No Visual Studio with MSBuild found" }
    $msbuild = Join-Path $vsPath "MSBuild\Current\Bin\MSBuild.exe"
    if (-not (Test-Path $msbuild)) { throw "MSBuild.exe not found under $vsPath" }

    if (Test-Path $RuleSet) {
        $ruleSetPath = (Resolve-Path $RuleSet).Path
    } else {
        $ruleSetPath = Join-Path $vsPath "Team Tools\Static Analysis Tools\Rule Sets\$RuleSet"
        if (-not (Test-Path $ruleSetPath)) { throw "Ruleset not found: $ruleSetPath" }
    }

    # --- Folders ------------------------------------------------------------------------------------
    if (-not $Incremental -and (Test-Path $analyzeDir)) {
        Write-Host "Removing the previous analysis in $analyzeDir"
        Remove-Item -Recurse -Force $analyzeDir
    }
    New-Item -ItemType Directory -Force $tempDir, $reportDir | Out-Null

    # --- The props injected into every C++ project ---------------------------------------------------
    $thirdParty = Join-Path $repo "thirdparty"
    $vcpkgInstalled = if ($env:VCPKG_ROOT) { Join-Path $env:VCPKG_ROOT "installed" } else { "" }
    $excludePaths = (@($thirdParty, $vcpkgInstalled) | Where-Object { $_ }) -join ";"
    $ruleSetXml = [System.Security.SecurityElement]::Escape($ruleSetPath)
    $tempDirXml = [System.Security.SecurityElement]::Escape($tempDir)
    $excludeXml = [System.Security.SecurityElement]::Escape($excludePaths)

    @"
<?xml version="1.0" encoding="utf-8"?>
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <PropertyGroup>
    <_SIAnalyzeOwn Condition="!`$(MSBuildProjectFullPath.ToLowerInvariant().Contains('\thirdparty\'))">true</_SIAnalyzeOwn>
  </PropertyGroup>
  <PropertyGroup Condition="'`$(_SIAnalyzeOwn)' == 'true'">
    <TempOutDir>$tempDirXml</TempOutDir>
    <IntDir>`$(TempOutDir)`$(ProjectName)\`$(Platform)\`$(Configuration)\</IntDir>
    <CAExcludePath>$excludeXml;`$(CAExcludePath)</CAExcludePath>
  </PropertyGroup>
  <ItemDefinitionGroup Condition="'`$(_SIAnalyzeOwn)' == 'true'">
    <ClCompile>
      <EnablePREfast>true</EnablePREfast>
      <PREfastLog>`$(IntDir)%(Filename).nativecodeanalysis.sarif</PREfastLog>
      <!-- /analyze:WX- : the projects build with /WX, analysis warnings must not stop the build -->
      <AdditionalOptions>%(AdditionalOptions) /analyze:WX- /analyze:external- /external:anglebrackets /analyze:log:format:sarif /analyze:ruleset &quot;$ruleSetXml&quot;</AdditionalOptions>
    </ClCompile>
  </ItemDefinitionGroup>
</Project>
"@ | Set-Content -Encoding UTF8 $propsFile

    # --- Build ----------------------------------------------------------------------------------------
    $binlog = Join-Path $reportDir "analyze.binlog"
    $parallel = if ($Jobs -gt 0) { "-m:$Jobs" } else { "-m" }

    Write-Host "MSBuild : $msbuild"
    Write-Host "Ruleset : $ruleSetPath"
    Write-Host "Output  : $analyzeDir"
    Write-Host ""

    $timer.Start()
    & $msbuild (Join-Path $repo "source\SmileInspector.sln") $parallel -nr:false `
        "-p:Configuration=$Configuration" "-p:Platform=x64" `
        "-p:ForceImportBeforeCppTargets=$propsFile" `
        "-flp1:logfile=$warningsLog;warningsonly;encoding=utf-8" `
        "-bl:$binlog" `
        "-clp:Summary;ErrorsOnly"
    $exitCode = $LASTEXITCODE
    $timer.Stop()
}

# --- Report ---------------------------------------------------------------------------------------
$tracked = @{}
foreach ($file in (git -C $repo ls-files)) { $tracked[$file.ToLowerInvariant()] = $file }

function Get-LocalPath($run, $location) {
    if (-not $location) { return $null }
    $uri = if ($location.PSObject.Properties['uri']) { $location.uri }
           elseif ($null -ne $location.index) { $run.artifacts[$location.index].location.uri }
    if (-not $uri) { return $null }
    return [IO.Path]::GetFullPath(([Uri]$uri).LocalPath)
}

function Get-RepoPath([string]$path) {
    if (-not $path -or -not $path.StartsWith("$repo\", [StringComparison]::OrdinalIgnoreCase)) { return $null }
    $relative = $path.Substring($repo.Length + 1).Replace('\', '/')
    $known = $tracked[$relative.ToLowerInvariant()]
    if ($known) { return $known } else { return $relative }
}

$sarifDir = Join-Path $reportDir "sarif"
if (Test-Path $sarifDir) { Remove-Item -Recurse -Force $sarifDir }
New-Item -ItemType Directory -Force $sarifDir | Out-Null

$findings = @{}
$stale = 0
foreach ($log in Get-ChildItem $tempDir -Recurse -Filter "*.nativecodeanalysis.sarif" -ErrorAction SilentlyContinue) {
    $project = $log.FullName.Substring($tempDir.Length).Split([IO.Path]::DirectorySeparatorChar)[0]
    $run = (Get-Content $log.FullName -Raw -Encoding UTF8 | ConvertFrom-Json).runs[0]

    $target = $run.artifacts | Where-Object { $_.roles -contains "analysisTarget" } | Select-Object -First 1
    $source = if ($target) { Get-LocalPath $run $target.location }
    if ($source -and -not (Test-Path $source)) { $stale++; continue }

    Copy-Item $log.FullName (Join-Path $sarifDir "$project.$($log.Name)")
    foreach ($result in $run.results) {
        if ($result.ruleId -notmatch '^C(6|26|28|33)\d{3}$') { continue }
        $physical = $result.locations[0].physicalLocation
        $file = Get-RepoPath (Get-LocalPath $run $physical.artifactLocation)
        if (-not $file -or $file.StartsWith("thirdparty/")) { continue }
        $line = [int]$physical.region.startLine
        $key = "$($file.ToLowerInvariant())|$line|$($result.ruleId)"
        if ($findings.ContainsKey($key)) { continue }
        $findings[$key] = [pscustomobject]@{
            Code    = $result.ruleId
            File    = $file
            Line    = $line
            Message = $result.message.text
            Project = $project
        }
    }
}
if ($stale) { Write-Host "Left out $stale SARIF logs of translation units no longer on the disk" }

$list = @($findings.Values | Sort-Object Code, File, Line)
$csv = Join-Path $reportDir "findings.csv"
if ($list.Count) { $list | Export-Csv -NoTypeInformation -Encoding UTF8 $csv }
else { Set-Content -Encoding UTF8 $csv '"Code","File","Line","Message","Project"' }

Write-Host ""
if (-not $ReportOnly) {
    Write-Host ("Duration : {0:hh\:mm\:ss}" -f $timer.Elapsed)
    Write-Host "MSBuild  : exit code $exitCode"
}
Write-Host "Findings : $($list.Count) unique analysis warnings in our code -> $csv"
if ($list.Count -gt 0) {
    $list | Group-Object Code | Sort-Object Count -Descending |
        Select-Object Count, Name, @{ n = "Example"; e = { $_.Group[0].Message } } |
        Format-Table -AutoSize -Wrap | Out-String -Width 160 | Write-Host
}
exit $exitCode
