<#
.SYNOPSIS
  Creates an isolated Prism Launcher data root under prism-data/ and a lab instance.
.DESCRIPTION
  Copies read-only runtime data (assets, libraries, Java) and one instance from the
  user's Prism Launcher data directory into the workspace. The original data
  directory is never written. accounts.json is deliberately not copied. The lab
  instance uses --offline launches for unattended tests.
#>
[CmdletBinding()]
param(
    [string]$SourcePrism = (Join-Path $env:APPDATA 'PrismLauncher'),
    [string]$SandboxRoot = '',
    [string]$SourceInstance = 'Everything Voxy',
    [string]$LabInstance = 'ArcGL Lab',
    [int]$MaxMemoryMB = 4096,
    [switch]$RecreateLab
)

$ErrorActionPreference = 'Stop'
if (-not $SandboxRoot) { $SandboxRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\prism-data')) }
$SandboxRoot = [System.IO.Path]::GetFullPath($SandboxRoot)
$workspace = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
if (-not $SandboxRoot.StartsWith($workspace, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to prepare a sandbox outside the ArcGL workspace: $SandboxRoot"
}
if (-not (Test-Path -LiteralPath (Join-Path $SourcePrism 'instances'))) {
    throw "Prism source data not found at: $SourcePrism"
}
$srcInstance = Join-Path $SourcePrism ("instances\$SourceInstance")
if (-not (Test-Path -LiteralPath $srcInstance)) {
    throw "Source instance not found: $SourceInstance"
}

function Copy-Tree([string]$From, [string]$To) {
    New-Item -ItemType Directory -Force -Path $To | Out-Null
    $args = @($From, $To, '/E', '/COPY:DAT', '/DCOPY:DAT', '/R:1', '/W:1', '/NFL', '/NDL', '/NJH', '/NJS', '/NP')
    & robocopy @args | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE) copying $From to $To" }
}

New-Item -ItemType Directory -Force -Path $SandboxRoot | Out-Null
foreach ($sub in @('assets', 'libraries', 'java', 'icons')) {
    $from = Join-Path $SourcePrism $sub
    $to = Join-Path $SandboxRoot $sub
    if (Test-Path -LiteralPath $from) {
        if (-not (Test-Path -LiteralPath $to)) {
            Write-Output "Copying $sub ..."
            Copy-Tree $from $to
        }
    }
}
New-Item -ItemType Directory -Force -Path (Join-Path $SandboxRoot 'instances') | Out-Null

# Copy launcher config without accounts/tokens.
$cfgSource = Join-Path $SourcePrism 'prismlauncher.cfg'
if (Test-Path -LiteralPath $cfgSource) {
    $cfgText = Get-Content -LiteralPath $cfgSource -Raw
    $cfgText = [regex]::Replace($cfgText, '(?m)^SelectedInstance=.*$', "SelectedInstance=$LabInstance")
    $cfgText = [regex]::Replace($cfgText, '(?m)^LastUsedInstDirForNewInstance=.*$', "LastUsedInstDirForNewInstance=$SandboxRoot\instances")
    Set-Content -LiteralPath (Join-Path $SandboxRoot 'prismlauncher.cfg') -Value $cfgText -Encoding UTF8
}

$labDir = Join-Path $SandboxRoot ("instances\$LabInstance")
$mcDir = Join-Path $labDir 'minecraft'
if ((Test-Path -LiteralPath $labDir) -and $RecreateLab) {
    if (-not ($labDir.StartsWith($workspace, [System.StringComparison]::OrdinalIgnoreCase))) { throw 'Unsafe lab path' }
    Write-Output "Recreating isolated lab instance at $labDir"
    Remove-Item -LiteralPath $labDir -Recurse -Force
}
if (-not (Test-Path -LiteralPath $labDir)) {
    Write-Output "Copying isolated instance '$SourceInstance' -> '$LabInstance' ..."
    Copy-Tree $srcInstance $labDir
}
if (-not (Test-Path -LiteralPath $mcDir)) {
    $alt = Join-Path $labDir '.minecraft'
    if (Test-Path -LiteralPath $alt) { $mcDir = $alt } else { throw "Instance layout not recognized under $labDir" }
}

$cfgPath = Join-Path $labDir 'instance.cfg'
$lines = Get-Content -LiteralPath $cfgPath
$map = [ordered]@{}
foreach ($line in $lines) {
    if ($line -match '^([^=]+)=(.*)$') { $map[$Matches[1]] = $Matches[2] }
}
$map['name'] = $LabInstance
$map['uuid'] = [guid]::NewGuid().ToString('N')
$javaPath = Join-Path $SandboxRoot 'java\java-runtime-epsilon\bin\javaw.exe'
if (Test-Path -LiteralPath $javaPath) { $map['JavaPath'] = $javaPath.Replace('\', '/') }
$map['JavaArchitecture'] = '64'
$map['OverrideJavaLocation'] = 'true'
$map['OverrideMemory'] = 'true'
$map['MaxMemAlloc'] = "$MaxMemoryMB"
$map['MinMemAlloc'] = '512'
$map['OverrideJavaArgs'] = 'true'
if (-not $map.Contains('JvmArgs')) { $map['JvmArgs'] = '' }
$map['MinecraftWinWidth'] = '1280'
$map['MinecraftWinHeight'] = '720'
$map['LaunchMaximized'] = 'false'
$map['ShowConsole'] = 'false'
$map['AutoCloseConsole'] = 'false'
$map['QuitAfterGameStop'] = 'false'
$map['PreLaunchCommand'] = ''
$map['PostExitCommand'] = ''
$map['WrapperCommand'] = ''

# Preserve unknown keys; write deterministic map order.
$out = New-Object System.Collections.Generic.List[string]
$out.Add('[General]')
foreach ($k in $map.Keys) { $out.Add("$k=$($map[$k])") }
Set-Content -LiteralPath $cfgPath -Value $out -Encoding UTF8

# Clean lab logs from the source copy so each validation starts with fresh evidence.
$labLogs = Join-Path $mcDir 'logs'
if (Test-Path -LiteralPath $labLogs) {
    if ($labLogs.StartsWith($workspace, [System.StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $labLogs -Recurse -Force
    }
}
New-Item -ItemType Directory -Force -Path (Join-Path $mcDir 'logs') | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $mcDir 'screenshots') | Out-Null

# Record a non-secret manifest of the isolated sandbox.
$manifest = [ordered]@{
    schema = 'arcgl.prism_sandbox.v1'
    createdAtUtc = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    sourceInstance = $SourceInstance
    labInstance = $LabInstance
    sandboxRoot = $SandboxRoot
    javaPath = $javaPath
    originalDataModified = $false
    accountsCopied = $false
}
$manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $SandboxRoot 'arcgl_sandbox.json') -Encoding UTF8
Write-Output "Sandbox ready: $SandboxRoot"
Write-Output "Lab instance: $LabInstance ($labDir)"
