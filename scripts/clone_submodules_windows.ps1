# Shallow-clones only the submodules the Windows build needs and retries the whole set,
# so a transient outage of one third-party host does not fail the build.
# MeshLib's own list skips everything vcpkg already provides.
#
# Usage: clone_submodules_windows.ps1   (with CHECKOUT_TOKEN in the environment on CI)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

if ($PSVersionTable.PSVersion -lt [version]'7.3') {
    throw "PowerShell 7.3+ is required to stop on a failed git call, got $($PSVersionTable.PSVersion)"
}

$RepositoryRoot = Split-Path $PSScriptRoot
$MeshLibPath = Join-Path $RepositoryRoot 'thirdparty\MeshLib'

$AttemptCount = 3
$CooldownSeconds = 60

function Get-GitHubAuthorizationHeader {
    $basicCredentials = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes("x-access-token:$env:CHECKOUT_TOKEN"))
    return "AUTHORIZATION: basic $basicCredentials"
}

function Initialize-Submodules {
    git -C $RepositoryRoot submodule update --init --depth 1
    & (Join-Path $MeshLibPath 'scripts\clone_submodules_windows.ps1')
    # source\common.props puts it ahead of the vcpkg copy, which MeshLib's list relies on
    git -C $MeshLibPath submodule update --init --depth 1 thirdparty/parallel-hashmap
}

function Add-GitConfigToEnvironment([string]$Key, [string]$Value) {
    $index = [int]$env:GIT_CONFIG_COUNT
    Set-Item "env:GIT_CONFIG_KEY_$index" $Key
    Set-Item "env:GIT_CONFIG_VALUE_$index" $Value
    $env:GIT_CONFIG_COUNT = [string]($index + 1)
}

# Inherited by every nested git call, including the ones in the MeshLib scripts
$env:GIT_CONFIG_COUNT = '0'
if ($env:CHECKOUT_TOKEN) {
    Add-GitConfigToEnvironment 'http.https://github.com/.extraheader' (Get-GitHubAuthorizationHeader)
}

for ($attempt = 1; $attempt -le $AttemptCount; $attempt++) {
    try {
        Initialize-Submodules
        break
    }
    catch {
        if ($attempt -eq $AttemptCount) { throw }
        Write-Warning "Cloning submodules failed (attempt $attempt of $AttemptCount): $_"
        if ($attempt -eq 1) {
            # gitlab.com rejects clones under load for hours; the submodule is pinned by SHA, so the mirror cannot differ
            Write-Warning "Taking eigen from its GitHub mirror for the remaining attempts"
            Add-GitConfigToEnvironment 'url.https://github.com/eigenteam/eigen-git-mirror.git.insteadOf' 'https://gitlab.com/libeigen/eigen.git'
        }
        Start-Sleep -Seconds $CooldownSeconds
    }
}
