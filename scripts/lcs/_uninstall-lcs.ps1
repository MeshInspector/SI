<#
Removes one Local Cache Service (LCS) from this computer for good.

The MSI of the service removes the Windows service and its files in Program Files. It leaves behind the cache
of the cases with the database of the service, the logs, and - when the service wrapper died before its child -
a process that still holds the port. This script uninstalls the MSI and then removes all of that, so that the
next install starts from nothing. It also removes a service set up by the install scripts this folder used to
hold, which cloned the PROD binaries into %ProgramData%\SmileInspector\LCS-<ENV>.

Not for an ordinary uninstall: that is "Apps & features", and it keeps the cache on purpose.

Called by uninstall-lcs-<env>.bat, elevated. With -WhatIf it only tells what it would do.
#>
[CmdletBinding( SupportsShouldProcess = $true )]
param(
    [Parameter( Mandatory = $true )]
    [ValidateSet( 'prod', 'dev', 'qa', 'ru' )]
    [string]$Environment
)

$ErrorActionPreference = 'Continue'

$smileData = Join-Path $env:ProgramData 'SmileInspector'
$smilePrograms = Join-Path $env:ProgramFiles 'SmileInspector'
$systemProfile = Join-Path $env:SystemRoot 'System32\config\systemprofile'

# As the MSI of each environment sets it up (LocalCacheServiceInstaller_v<version>[_dev|_qa|_ru].msi).
# DataRoot: folder in %ProgramData% that holds data and logs of the service since 1.0.0.42. PROD shares it with
# the logs of the wrapper of older versions; the other environments have one of their own, removed when empty
$environments = @{
    prod = @{
        Tag = 'PROD'; ServiceId = 'SmileInspectorCache'; Port = 33233
        ProductName = 'SmileInspector LCS Service'; EnvFolder = 'LCS'; CacheFolder = 'SmileInspectorFiles'
        DataRoot = 'SmileInspector'; OldWrapper = $null
    }
    dev = @{
        Tag = 'DEV'; ServiceId = 'SmileInspectorCacheDev'; Port = 33235
        ProductName = 'SmileInspector LCS Service (DEV)'; EnvFolder = 'LCS-DEV'; CacheFolder = 'SmileInspectorFilesDEV'
        DataRoot = 'SmileInspectorDev'; OldWrapper = 'lcs-service-dev.exe'
    }
    qa = @{
        Tag = 'QA'; ServiceId = 'SmileInspectorCacheQA'; Port = 33234
        ProductName = 'SmileInspector LCS Service (QA)'; EnvFolder = 'LCS-QA'; CacheFolder = 'SmileInspectorFilesQA'
        DataRoot = 'SmileInspectorQa'; OldWrapper = 'lcs-service-qa.exe'
    }
    ru = @{
        Tag = 'RU'; ServiceId = 'SmileInspectorCacheRU'; Port = 33236
        ProductName = 'SmileInspector LCS Service (RU)'; EnvFolder = 'LCS-RU'; CacheFolder = 'SmileInspectorFilesRu'
        DataRoot = 'SmileInspectorRu'; OldWrapper = $null
    }
}
$lcs = $environments[$Environment]
$installDir = Join-Path $smilePrograms $lcs.ProductName
# before 1.0.0.42: logs of the MSI; working folder of a service set up by the old install scripts
$envDir = Join-Path $smileData $lcs.EnvFolder
$dataRoot = Join-Path $env:ProgramData $lcs.DataRoot

# True for a folder inside the folders of LCS in %ProgramData%: nothing read from a config is removed outside them
function Test-InsideLcsData( [string]$folder )
{
    if ( -not $folder ) { return $false }
    $full = [IO.Path]::GetFullPath( $folder ).TrimEnd( '' )
    foreach ( $root in @( $smileData, $dataRoot ) )
    {
        if ( $full.StartsWith( $root.TrimEnd( '' ) + '', [StringComparison]::OrdinalIgnoreCase ) ) { return $true }
    }
    return $false
}

# The folders the installed service is told to use: its logs and, since 1.0.0.42, its data (LCS_DATA_DIR).
# Read before the MSI is removed, which takes the config with it
function Get-ConfiguredFolders
{
    $folders = @()
    $config = Join-Path $installDir 'lcs-service.xml'
    if ( -not ( Test-Path -LiteralPath $config ) ) { return $folders }
    try
    {
        $service = ( [xml]( Get-Content -LiteralPath $config -Raw ) ).service
        if ( $service.logpath ) { $folders += [Environment]::ExpandEnvironmentVariables( [string]$service.logpath ) }
        foreach ( $variable in @( $service.env ) )
        {
            if ( $variable -and $variable.name -eq 'LCS_DATA_DIR' -and $variable.value )
            {
                $folders += [Environment]::ExpandEnvironmentVariables( [string]$variable.value )
            }
        }
    }
    catch
    {
        Write-Host "Could not read $config : $( $_.Exception.Message )"
    }
    return @( $folders | Where-Object { Test-InsideLcsData $_ } )
}

function Get-InstalledProduct
{
    $roots = @(
        'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*' )
    return @( Get-ItemProperty -Path $roots -ErrorAction SilentlyContinue |
        Where-Object { $_.DisplayName -eq $lcs.ProductName -and $_.PSChildName -match '^\{[0-9A-Fa-f-]{36}\}$' } )
}

function Test-ServiceRegistered
{
    return [bool]( Get-Service -Name $lcs.ServiceId -ErrorAction SilentlyContinue )
}

function Uninstall-Product
{
    # @(): one product comes back as bare object, which has no Count in Windows PowerShell
    $products = @( Get-InstalledProduct )
    if ( -not $products.Count )
    {
        Write-Host "MSI '$( $lcs.ProductName )' is not installed."
        return
    }
    foreach ( $product in $products )
    {
        $what = "$( $lcs.ProductName ) $( $product.DisplayVersion ) $( $product.PSChildName )"
        if ( -not $PSCmdlet.ShouldProcess( $what, 'Uninstall MSI' ) ) { continue }
        Write-Host "Uninstalling MSI $what ..."
        $process = Start-Process -FilePath 'msiexec.exe' -Wait -PassThru `
            -ArgumentList @( '/x', $product.PSChildName, '/qn', '/norestart' )
        # 3010: done, restart asked for; 1605: not installed any more
        Write-Host "msiexec exit code: $( $process.ExitCode )"
    }
}

# What the MSI left, or a service the old install scripts registered through their own copy of the wrapper
function Remove-Service
{
    if ( -not ( Test-ServiceRegistered ) )
    {
        Write-Host "Service $( $lcs.ServiceId ) is not registered."
        return
    }
    Write-Host "Stopping $( $lcs.ServiceId ) ..."
    Stop-Service -Name $lcs.ServiceId -Force -ErrorAction SilentlyContinue
    if ( -not $WhatIfPreference )
    {
        try { ( Get-Service -Name $lcs.ServiceId ).WaitForStatus( 'Stopped', [TimeSpan]::FromSeconds( 15 ) ) }
        catch { Write-Host "WARNING: $( $lcs.ServiceId ) did not stop within 15 s. Continuing anyway." }
    }

    $oldWrapper = if ( $lcs.OldWrapper ) { Join-Path $envDir $lcs.OldWrapper } else { $null }
    if ( $oldWrapper -and ( Test-Path -LiteralPath $oldWrapper ) -and
         $PSCmdlet.ShouldProcess( $lcs.ServiceId, "Unregister through $oldWrapper" ) )
    {
        & $oldWrapper uninstall | Out-Host
    }
    if ( ( Test-ServiceRegistered ) -and $PSCmdlet.ShouldProcess( $lcs.ServiceId, 'sc delete' ) )
    {
        & sc.exe delete $lcs.ServiceId | Out-Host
    }
}

# A process run from the folders of this service, one started with its port, and whoever listens on that port:
# the child of a wrapper that died before it keeps the port, and a service that looks stopped keeps answering
function Stop-LeftProcesses
{
    $roots = @( $installDir, $envDir ) | ForEach-Object { $_.TrimEnd( '\' ) + '\' }
    $ids = @()
    foreach ( $process in Get-CimInstance Win32_Process )
    {
        if ( $process.ProcessId -eq $PID ) { continue }
        $path = [string]$process.ExecutablePath
        $fromHere = $false
        foreach ( $root in $roots )
        {
            if ( $path.StartsWith( $root, [StringComparison]::OrdinalIgnoreCase ) ) { $fromHere = $true }
        }
        if ( $fromHere -or ( [string]$process.CommandLine ) -like "*ktor.deployment.port=$( $lcs.Port )*" )
        {
            $ids += $process.ProcessId
        }
    }
    Get-NetTCPConnection -LocalPort $lcs.Port -State Listen -ErrorAction SilentlyContinue |
        ForEach-Object { $ids += $_.OwningProcess }
    $ids = @( $ids | Sort-Object -Unique )
    if ( -not $ids.Count )
    {
        Write-Host 'No LCS process is left.'
        return
    }
    foreach ( $id in $ids ) { Stop-Process -Id $id -Force -ErrorAction SilentlyContinue }
    if ( -not $WhatIfPreference ) { Write-Host "Processes stopped: $( $ids -join ', ' )" }
}

function Remove-Folder( [string]$folder )
{
    if ( -not ( Test-Path -LiteralPath $folder ) )
    {
        Write-Host "Absent already: $folder"
        return
    }
    Write-Host "Deleting: $folder"
    Remove-Item -LiteralPath $folder -Recurse -Force -ErrorAction SilentlyContinue
    if ( -not $WhatIfPreference -and ( Test-Path -LiteralPath $folder ) )
    {
        Write-Host 'Still there (a handle not released yet?), once more in 2 s...'
        Start-Sleep -Seconds 2
        Remove-Item -LiteralPath $folder -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# ---- what is to be removed -----------------------------------------
$folders = @( $installDir )
$folders += Get-ConfiguredFolders
$folders += $envDir
# where 1.0.0.42 keeps them, for a service whose MSI - and config with it - is gone already
$folders += Join-Path $dataRoot 'data'
$folders += Join-Path $dataRoot 'logs'
# before 1.0.0.42 a service kept its data in the profile of its account, LocalSystem; a run from a console
# keeps it in the profile of the user
$folders += Join-Path $systemProfile $lcs.CacheFolder
$folders += Join-Path $env:USERPROFILE $lcs.CacheFolder
$folders = @( $folders | Where-Object { $_ } | Sort-Object -Unique )

Write-Host ''
Write-Host "=== Removing $( $lcs.Tag ) LCS ==="
Write-Host "MSI:      $( $lcs.ProductName )"
Write-Host "Service:  $( $lcs.ServiceId )"
Write-Host "Port:     $( $lcs.Port )"
Write-Host 'Folders:'
$folders | ForEach-Object { Write-Host "  $_" }
Write-Host ''

Uninstall-Product
Remove-Service
Stop-LeftProcesses
foreach ( $folder in $folders ) { Remove-Folder $folder }
# root of an environment other than PROD holds nothing but data and logs of its LCS
if ( $dataRoot -ne $smileData -and ( Test-Path -LiteralPath $dataRoot ) -and
     -not @( Get-ChildItem -LiteralPath $dataRoot -Force ).Count )
{
    Write-Host "Deleting empty: $dataRoot"
    Remove-Item -LiteralPath $dataRoot -Force -ErrorAction SilentlyContinue
}

if ( $WhatIfPreference )
{
    Write-Host ''
    Write-Host 'WhatIf: nothing was changed.'
    exit 0
}

# ---- verify --------------------------------------------------------
Write-Host ''
Write-Host '--- Verification ---'
$failed = $false
function Confirm-Removed( [bool]$removed, [string]$what )
{
    if ( $removed ) { Write-Host "[PASS] $what" }
    else { Write-Host "[FAIL] $what"; $script:failed = $true }
}
Confirm-Removed ( -not @( Get-InstalledProduct ).Count ) "MSI '$( $lcs.ProductName )' is not installed"
Confirm-Removed ( -not ( Test-ServiceRegistered ) ) "Service $( $lcs.ServiceId ) is not registered"
foreach ( $folder in $folders ) { Confirm-Removed ( -not ( Test-Path -LiteralPath $folder ) ) "No folder $folder" }
$listening = Get-NetTCPConnection -LocalPort $lcs.Port -State Listen -ErrorAction SilentlyContinue
Confirm-Removed ( -not $listening ) "Port $( $lcs.Port ) is free"

Write-Host ''
Write-Host '================================================================'
if ( $failed )
{
    Write-Host "$( $lcs.Tag ) LCS removal INCOMPLETE - see the [FAIL] lines above."
    Write-Host 'Run it again; if it keeps failing, a process may still hold a handle - restart and run again.'
    Write-Host '================================================================'
    exit 1
}
Write-Host "$( $lcs.Tag ) LCS is removed for good. The next install starts from nothing."
Write-Host '================================================================'
exit 0
