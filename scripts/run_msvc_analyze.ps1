# One-off full MSVC Code Analysis (/analyze) of SmileInspector's own projects.
#
# Nothing in the repository is changed: the analysis settings go into a props file generated under
# build\analyze\ and are injected through MSBuild's ForceImportBeforeCppTargets. They apply only to
# projects outside thirdparty\, so MeshLib is built as usual (and not rebuilt if already built).
# Our projects are compiled into a separate intermediate folder (build\analyze\temp\), so the normal
# build in build\temp\ is not invalidated; the linked binaries still land in the usual OutDir.
#
#   -Configuration  Release (default) or Debug
#   -RuleSet        a ruleset name from VS's "Rule Sets" folder or a full path;
#                   NativeRecommendedRules.ruleset by default (includes the SDL security rules)
#   -Jobs           projects built in parallel (MSBuild -m:N); 0 = one per core. /analyze is
#                   memory hungry and every project already runs /MP8, so lower this if RAM runs out
#   -Incremental    keep the results of the previous run and re-analyze only what changed
#
# Output in build\analyze\report\:
#   analyze-warnings.log   every warning of the build, as MSBuild printed it
#   findings.csv           analysis warnings (C6xxx, C26xxx, C28xxx, C33xxx) of our code, deduplicated
#   sarif\                 per-file SARIF logs written by the compiler
#   analyze.binlog         full MSBuild binary log, for when something goes wrong
param(
    [ValidateSet("Release", "Debug")][string]$Configuration = "Release",
    [string]$RuleSet = "NativeRecommendedRules.ruleset",
    [int]$Jobs = 0,
    [switch]$Incremental
)

$ErrorActionPreference = "Stop"

$repo = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$analyzeDir = Join-Path $repo "build\analyze"
$tempDir = Join-Path $analyzeDir "temp\"
$reportDir = Join-Path $analyzeDir "report"
$propsFile = Join-Path $analyzeDir "msvc_analyze.props"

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
# Imported by Microsoft.Cpp.targets after the project's own settings, so it overrides them.
# Item metadata is evaluated after all properties, so the PCH path in common.props
# ($(TempOutDir)Precompiled\...) follows the overridden TempOutDir as well.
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
$warningsLog = Join-Path $reportDir "analyze-warnings.log"
$binlog = Join-Path $reportDir "analyze.binlog"
$parallel = if ($Jobs -gt 0) { "-m:$Jobs" } else { "-m" }

Write-Host "MSBuild : $msbuild"
Write-Host "Ruleset : $ruleSetPath"
Write-Host "Output  : $analyzeDir"
Write-Host ""

$timer = [System.Diagnostics.Stopwatch]::StartNew()
& $msbuild (Join-Path $repo "source\SmileInspector.sln") $parallel -nr:false `
    "-p:Configuration=$Configuration" "-p:Platform=x64" `
    "-p:ForceImportBeforeCppTargets=$propsFile" `
    "-flp1:logfile=$warningsLog;warningsonly;encoding=utf-8" `
    "-bl:$binlog" `
    "-clp:Summary;ErrorsOnly"
$exitCode = $LASTEXITCODE
$timer.Stop()

# --- Report ---------------------------------------------------------------------------------------
$sarifDir = Join-Path $reportDir "sarif"
New-Item -ItemType Directory -Force $sarifDir | Out-Null
Get-ChildItem $tempDir -Recurse -Include "*.sarif", "*.nativecodeanalysis.xml" -ErrorAction SilentlyContinue |
    ForEach-Object {
        $project = $_.FullName.Substring($tempDir.Length).Split([IO.Path]::DirectorySeparatorChar)[0]
        Copy-Item $_.FullName (Join-Path $sarifDir "$project.$($_.Name)")
    }

$pattern = '^\s*(?:\d+>)?(?<file>.+?)\((?<line>\d+)(?:,\d+)?\): warning (?<code>C(?:6|26|28|33)\d{3}): (?<msg>.*?)(?: \[(?<proj>[^\]]+)\])?\s*$'
$findings = @{}
if (Test-Path $warningsLog) {
    foreach ($line in Get-Content $warningsLog -Encoding UTF8) {
        if ($line -notmatch $pattern) { continue }
        $file = $Matches.file.Trim()
        if ($file.ToLowerInvariant().Contains("\thirdparty\")) { continue }
        $key = "$file|$($Matches.line)|$($Matches.code)"
        if ($findings.ContainsKey($key)) { continue }
        $findings[$key] = [pscustomobject]@{
            Code    = $Matches.code
            File    = $file.Replace("$repo\", "")
            Line    = [int]$Matches.line
            Message = $Matches.msg
            Project = if ($Matches.proj) { [IO.Path]::GetFileNameWithoutExtension($Matches.proj) } else { "" }
        }
    }
}
$list = $findings.Values | Sort-Object Code, File, Line
$csv = Join-Path $reportDir "findings.csv"
$list | Export-Csv -NoTypeInformation -Encoding UTF8 $csv

Write-Host ""
Write-Host ("Duration : {0:hh\:mm\:ss}" -f $timer.Elapsed)
Write-Host "MSBuild  : exit code $exitCode"
Write-Host "Findings : $($list.Count) unique analysis warnings in our code -> $csv"
if ($list.Count -gt 0) {
    $list | Group-Object Code | Sort-Object Count -Descending |
        Select-Object Count, Name, @{ n = "Example"; e = { $_.Group[0].Message } } |
        Format-Table -AutoSize -Wrap | Out-String -Width 160 | Write-Host
}
exit $exitCode
