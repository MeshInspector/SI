# Ensure the required vcpkg version is checked out at the vcpkg root.
#
# The self-hosted Windows runners bake in some vcpkg revision, but each VS
# toolchain needs its own pinned vcpkg version (matrix.vcpkg_version). When the
# runner's checked-out vcpkg differs, move it aside under a version-suffixed name
# (e.g. C:\vcpkg -> C:\vcpkg-2026.06.01) so a later job that needs it can swap
# it back, then put the required version in place: reuse a previously preserved
# checkout if one exists, otherwise clone fresh, check out the tag and bootstrap.
param(
    # Required vcpkg version, e.g. 2026.10.16.
    [Parameter(Mandatory = $true)]
    [string] $Desired,
    # vcpkg root resolved from PATH by collect-runner-toolset-info; falls back to
    # the conventional location when empty.
    [string] $Root
)

$ErrorActionPreference = 'Stop'

if (-not $Root) { $Root = 'C:\vcpkg' }

# vcpkg on self-hosted runners is owned by another user -- opt into
# safe.directory per-invocation, matching collect-runner-toolset-info.
function Get-VcpkgVersion($dir) {
    if (-not (Test-Path "$dir\.git")) { return '' }
    # --exact-match, not --abbrev=0: the latter reports the nearest tag for any
    # descendant, so a checkout past the tag (the GitHub-hosted image state)
    # would masquerade as that release, while install.bat needs an exact tag.
    (git -c safe.directory=* -C $dir describe --tags --exact-match 2>$null)
}

function Get-VcpkgCommit($dir) {
    if (-not (Test-Path "$dir\.git")) { return '' }
    (git -c safe.directory=* -C $dir rev-parse --short HEAD 2>$null)
}

$current = Get-VcpkgVersion $Root
Write-Host "vcpkg root: $Root (installed: '$current', required: '$Desired')"
if ($current -eq $Desired) {
    Write-Host "vcpkg already at $Desired -- nothing to do."
    exit 0
}

# Preserve the current checkout under its version so a later job can reuse it.
# An untagged tree is kept under its short commit instead: renaming is instant,
# recursively deleting a vcpkg tree is not.
if (Test-Path $Root) {
    $label = if ($current) { $current } else { Get-VcpkgCommit $Root }
    $preserved = "$Root-$label"
    if ($label -and -not (Test-Path $preserved)) {
        Write-Host "Preserving current vcpkg: $Root -> $preserved"
        Move-Item -LiteralPath $Root -Destination $preserved
    } else {
        Write-Host "Discarding current vcpkg at $Root"
        Remove-Item -LiteralPath $Root -Recurse -Force
    }
}

$cached = "$Root-$Desired"
if (Test-Path $cached) {
    # A previous job already cloned + bootstrapped this version; swap it in.
    Write-Host "Reusing preserved vcpkg: $cached -> $Root"
    Move-Item -LiteralPath $cached -Destination $Root
} else {
    Write-Host "Cloning vcpkg $Desired into $Root"
    git clone https://github.com/microsoft/vcpkg.git $Root
    if ($LASTEXITCODE -ne 0) { throw "git clone failed" }
    git -C $Root checkout $Desired
    if ($LASTEXITCODE -ne 0) { throw "git checkout $Desired failed" }
    & "$Root\bootstrap-vcpkg.bat"
    if ($LASTEXITCODE -ne 0) { throw "bootstrap-vcpkg.bat failed" }
}

# Don't let a stale non-zero $LASTEXITCODE from the git/describe probes above
# fail the step -- failures already raise via the Stop preference / throw.
exit 0
