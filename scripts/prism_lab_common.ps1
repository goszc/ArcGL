<#
.SYNOPSIS
  Shared helpers for ArcGL's isolated Prism "ArcGL Lab" install/uninstall scripts.
.DESCRIPTION
  Dot-sourced by install-test.ps1 and uninstall-test.ps1. PowerShell 5.1 compatible.
  Operates only on the normal Prism Launcher data directory's `ArcGL Lab` instance
  (%APPDATA%\PrismLauncher\instances\ArcGL Lab). Backups are stored locally under
  reports\local\backups\<timestamp>\ (override with ARCGL_BACKUP_ROOT for isolated tests).
#>

$script:ArcglLabName = 'ArcGL Lab'
$script:ArcglJvmLibProp = '-Dorg.lwjgl.opengl.libname='
$script:ArcglBackupSchema = 'arcgl.install_backup.v1'

function Get-ArcglWorkspace {
    return [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
}

function Resolve-ArcglPath {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$BaseDir
    )
    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path $BaseDir $Path))
}

function Get-ArcglLabContext {
    $workspace = Get-ArcglWorkspace
    $appData = [System.IO.Path]::GetFullPath($env:APPDATA)
    $prismDir = [System.IO.Path]::GetFullPath((Join-Path $appData 'PrismLauncher'))
    $instancesDir = [System.IO.Path]::GetFullPath((Join-Path $prismDir 'instances'))
    $labDir = [System.IO.Path]::GetFullPath((Join-Path $instancesDir $script:ArcglLabName))
    if ($env:ARCGL_BACKUP_ROOT) {
        $backupRoot = [System.IO.Path]::GetFullPath($env:ARCGL_BACKUP_ROOT)
    } else {
        $backupRoot = [System.IO.Path]::GetFullPath((Join-Path $workspace 'reports\local\backups'))
    }
    $ctx = @{
        Workspace     = $workspace
        AppData       = $appData
        PrismDataDir  = $prismDir
        InstancesDir  = $instancesDir
        LabName       = $script:ArcglLabName
        LabDir        = $labDir
        InstanceCfg   = (Join-Path $labDir 'instance.cfg')
        ModsDir       = (Join-Path (Join-Path $labDir 'minecraft') 'mods')
        BackupRoot    = $backupRoot
        JvmLibProp    = $script:ArcglJvmLibProp
    }
    return $ctx
}

function Assert-ArcglLabDirSafe {
    param(
        [Parameter(Mandatory = $true)][string]$LabDir,
        [Parameter(Mandatory = $true)][object]$Context
    )
    $expected = [System.IO.Path]::GetFullPath((Join-Path $Context.InstancesDir $Context.LabName)).TrimEnd('\')
    $actual = [System.IO.Path]::GetFullPath($LabDir).TrimEnd('\')
    if (-not [string]::Equals($actual, $expected, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to operate on a non-lab instance path: $actual (expected $expected)"
    }
    $leaf = Split-Path -Leaf $actual
    $parentName = Split-Path -Leaf (Split-Path -Parent $actual)
    if ($leaf -ne $Context.LabName -or $parentName -ne 'instances') {
        throw "Refusing unsafe lab path: $actual"
    }
    if ($actual.Length -lt 20) {
        throw "Refusing suspiciously short lab path: $actual"
    }
    if ([string]::Equals($actual, $Context.Workspace.TrimEnd('\'), [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to use the workspace as the lab path: $actual"
    }
    if (Test-Path -LiteralPath $actual) {
        $item = Get-Item -LiteralPath $actual -Force
        if (($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw "Refusing reparse-point lab path: $actual"
        }
    }
}

function ConvertFrom-QSettingsValue {
    param([string]$Raw)
    if ($null -eq $Raw) { return '' }
    $value = $Raw.Trim()
    if ($value.Length -ge 2 -and $value.StartsWith('"') -and $value.EndsWith('"')) {
        $inner = $value.Substring(1, $value.Length - 2)
        $sb = New-Object System.Text.StringBuilder
        for ($i = 0; $i -lt $inner.Length; $i++) {
            $c = $inner[$i]
            if ($c -eq '\' -and ($i + 1) -lt $inner.Length) {
                $next = $inner[$i + 1]
                if ($next -eq '"' -or $next -eq '\') {
                    [void]$sb.Append($next)
                    $i++
                    continue
                }
            }
            [void]$sb.Append($c)
        }
        return $sb.ToString()
    }
    return $value
}

function ConvertTo-QSettingsValue {
    param([string]$Value)
    if ($null -eq $Value -or $Value.Length -eq 0) { return '' }
    $escaped = $Value.Replace('\', '\\').Replace('"', '\"')
    return '"' + $escaped + '"'
}

function Split-CommandLineTokens {
    param([string]$Value)
    $tokens = New-Object System.Collections.Generic.List[string]
    if ($null -eq $Value) { return }
    $sb = New-Object System.Text.StringBuilder
    $inQuotes = $false
    $hasToken = $false
    for ($i = 0; $i -lt $Value.Length; $i++) {
        $c = $Value[$i]
        if ($c -eq '"') {
            $inQuotes = -not $inQuotes
            $hasToken = $true
            continue
        }
        if (-not $inQuotes -and [char]::IsWhiteSpace($c)) {
            if ($hasToken) {
                $tokens.Add($sb.ToString())
                [void]$sb.Clear()
                $hasToken = $false
            }
            continue
        }
        if ($c -eq '\' -and ($i + 1) -lt $Value.Length -and $Value[$i + 1] -eq '"') {
            [void]$sb.Append('"')
            $i++
            $hasToken = $true
            continue
        }
        [void]$sb.Append($c)
        $hasToken = $true
    }
    if ($hasToken) { $tokens.Add($sb.ToString()) }
    return $tokens.ToArray()
}

function Join-CommandLineTokens {
    param([string[]]$Tokens)
    $out = New-Object System.Collections.Generic.List[string]
    foreach ($token in @($Tokens)) {
        if ($null -eq $token -or $token.Length -eq 0) { continue }
        if ($token -match '\s' -or $token.Contains('"')) {
            $escaped = $token.Replace('\', '\\').Replace('"', '\"')
            $out.Add('"' + $escaped + '"')
        } else {
            $out.Add($token)
        }
    }
    return ($out -join ' ')
}

function Get-InstanceCfgJvmArgsValue {
    param([Parameter(Mandatory = $true)][string]$Text)
    $inGeneral = $false
    $sawGeneral = $false
    foreach ($line in [regex]::Split($Text, "\r\n|\n|\r")) {
        $trimmed = $line.Trim()
        if ($trimmed -match '^\[(.+)\]$') {
            $section = $Matches[1]
            if ($section -eq 'General') {
                $inGeneral = $true
                $sawGeneral = $true
            } elseif ($sawGeneral) {
                $inGeneral = $false
                break
            }
            continue
        }
        if ($sawGeneral -and -not $inGeneral) { break }
        $m = [regex]::Match($line, '^\s*([^=]+?)=(.*)$')
        if ($m.Success -and $m.Groups[1].Value.Trim() -ceq 'JvmArgs') {
            return (ConvertFrom-QSettingsValue $m.Groups[2].Value)
        }
    }
    return ''
}

function Test-InstanceCfgHasArcglArg {
    param([Parameter(Mandatory = $true)][string]$Text)
    $value = Get-InstanceCfgJvmArgsValue -Text $Text
    foreach ($token in @(Split-CommandLineTokens $value)) {
        if ($token -like '-Dorg.lwjgl.opengl.libname=*') { return $true }
    }
    return $false
}

function Get-InstanceCfgGeneralValue {
    param(
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Text,
        [Parameter(Mandatory = $true)][string]$Key
    )
    $inGeneral = $false
    $sawGeneral = $false
    foreach ($line in [regex]::Split($Text, "\r\n|\n|\r")) {
        $trimmed = $line.Trim()
        if ($trimmed -match '^\[(.+)\]$') {
            if ($Matches[1] -eq 'General') { $inGeneral = $true; $sawGeneral = $true }
            elseif ($sawGeneral) { break }
            continue
        }
        $m = [regex]::Match($line, '^\s*([^=]+?)=(.*)$')
        if ($m.Success -and $m.Groups[1].Value.Trim() -ceq $Key) {
            return $m.Groups[2].Value.Trim()
        }
    }
    return $null
}

function Set-InstanceCfgGeneralValue {
    param(
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Text,
        [Parameter(Mandatory = $true)][string]$Key,
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Value
    )
    $eol = "`r`n"
    if ($Text.Contains("`r`n")) { $eol = "`r`n" }
    elseif ($Text.Contains("`n")) { $eol = "`n" }
    $trailingNewline = $Text.EndsWith("`n")
    $lines = New-Object System.Collections.Generic.List[string]
    if ($Text.Length -gt 0) {
        foreach ($line in [regex]::Split($Text, "\r\n|\n|\r")) { $lines.Add($line) }
        if ($trailingNewline -and $lines.Count -gt 0 -and $lines[$lines.Count - 1] -eq '') {
            $lines.RemoveAt($lines.Count - 1)
        }
    }
    $generalStart = -1
    for ($i = 0; $i -lt $lines.Count; $i++) {
        if ($lines[$i].Trim() -eq '[General]') { $generalStart = $i; break }
    }
    if ($generalStart -lt 0) {
        $lines.Insert(0, '[General]')
        $generalStart = 0
    }
    $generalEnd = $lines.Count
    for ($i = $generalStart + 1; $i -lt $lines.Count; $i++) {
        if ($lines[$i].Trim() -match '^\[.+\]$') { $generalEnd = $i; break }
    }
    $found = -1
    for ($i = $generalStart + 1; $i -lt $generalEnd; $i++) {
        $m = [regex]::Match($lines[$i], '^\s*([^=]+?)=(.*)$')
        if ($m.Success -and $m.Groups[1].Value.Trim() -ceq $Key) { $found = $i; break }
    }
    $newLine = $Key + '=' + $Value
    if ($found -ge 0) { $lines[$found] = $newLine } else { $lines.Insert($generalEnd, $newLine) }
    $result = $lines -join $eol
    if ($trailingNewline) { $result += $eol }
    return $result
}

function ConvertTo-ArcglLibArgPath {
    param([Parameter(Mandatory = $true)][string]$DllPath)
    return ([System.IO.Path]::GetFullPath($DllPath)).Replace('\', '/')
}

<#
  Updates [General] JvmArgs in an instance.cfg text, preserving all other lines and
  other JVM arguments, and optionally forces OverrideJavaArgs=true. When
  -LibNameDllPath is omitted/empty, the ArcGL libname argument is removed.
#>
function Update-InstanceCfgText {
    param(
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Text,
        [string]$LibNameDllPath = '',
        [switch]$SetOverrideJavaArgs
    )
    $eol = "`r`n"
    if ($Text.Contains("`r`n")) { $eol = "`r`n" }
    elseif ($Text.Contains("`n")) { $eol = "`n" }
    $trailingNewline = $Text.EndsWith("`n")
    $lines = New-Object System.Collections.Generic.List[string]
    if ($Text.Length -gt 0) {
        foreach ($line in [regex]::Split($Text, "\r\n|\n|\r")) { $lines.Add($line) }
        if ($trailingNewline -and $lines.Count -gt 0 -and $lines[$lines.Count - 1] -eq '') {
            $lines.RemoveAt($lines.Count - 1)
        }
    }

    $generalStart = -1
    for ($i = 0; $i -lt $lines.Count; $i++) {
        if ($lines[$i].Trim() -eq '[General]') { $generalStart = $i; break }
    }
    if ($generalStart -lt 0) {
        $lines.Insert(0, '[General]')
        $generalStart = 0
    }
    $generalEnd = $lines.Count
    for ($i = $generalStart + 1; $i -lt $lines.Count; $i++) {
        if ($lines[$i].Trim() -match '^\[.+\]$') { $generalEnd = $i; break }
    }

    $jvmIndex = -1
    $overrideIndex = -1
    $jvmRaw = ''
    for ($i = $generalStart + 1; $i -lt $generalEnd; $i++) {
        $m = [regex]::Match($lines[$i], '^\s*([^=]+?)=(.*)$')
        if (-not $m.Success) { continue }
        $key = $m.Groups[1].Value.Trim()
        if ($key -ceq 'JvmArgs') {
            $jvmIndex = $i
            $jvmRaw = $m.Groups[2].Value
        } elseif ($key -ceq 'OverrideJavaArgs') {
            $overrideIndex = $i
        }
    }

    $currentValue = ConvertFrom-QSettingsValue $jvmRaw
    $newTokens = New-Object System.Collections.Generic.List[string]
    foreach ($token in @(Split-CommandLineTokens $currentValue)) {
        if ($token -like '-Dorg.lwjgl.opengl.libname=*') { continue }
        $newTokens.Add($token)
    }
    if ($LibNameDllPath) {
        $newTokens.Add($script:ArcglJvmLibProp + (ConvertTo-ArcglLibArgPath $LibNameDllPath))
    }
    $newValue = Join-CommandLineTokens ($newTokens.ToArray())
    $newJvmLine = 'JvmArgs=' + (ConvertTo-QSettingsValue $newValue)
    if ($jvmIndex -ge 0) {
        $lines[$jvmIndex] = $newJvmLine
    } else {
        $lines.Insert($generalEnd, $newJvmLine)
        $generalEnd++
    }
    if ($SetOverrideJavaArgs) {
        if ($overrideIndex -ge 0) {
            $lines[$overrideIndex] = 'OverrideJavaArgs=true'
        } else {
            $lines.Insert($generalEnd, 'OverrideJavaArgs=true')
        }
    }

    $result = $lines -join $eol
    if ($trailingNewline) { $result += $eol }
    return $result
}

function Get-ArcglLabBackups {
    param([Parameter(Mandatory = $true)][object]$Context)
    $items = New-Object System.Collections.Generic.List[object]
    if (-not (Test-Path -LiteralPath $Context.BackupRoot)) { return }
    $expectedLab = [System.IO.Path]::GetFullPath($Context.LabDir).TrimEnd('\')
    $dirs = @(Get-ChildItem -LiteralPath $Context.BackupRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending)
    foreach ($dir in $dirs) {
        $cfg = Join-Path $dir.FullName 'instance.cfg'
        $manifestPath = Join-Path $dir.FullName 'manifest.json'
        if (-not (Test-Path -LiteralPath $cfg)) { continue }
        if (-not (Test-Path -LiteralPath $manifestPath)) { continue }
        $manifest = $null
        try {
            $manifest = [System.IO.File]::ReadAllText($manifestPath) | ConvertFrom-Json
        } catch {
            continue
        }
        if ($null -eq $manifest -or -not $manifest.labDir) { continue }
        $manifestLab = ''
        try { $manifestLab = [System.IO.Path]::GetFullPath([string]$manifest.labDir).TrimEnd('\') } catch { continue }
        if (-not [string]::Equals($manifestLab, $expectedLab, [System.StringComparison]::OrdinalIgnoreCase)) { continue }
        $cfgText = [System.IO.File]::ReadAllText($cfg)
        $isPristine = -not (Test-InstanceCfgHasArcglArg -Text $cfgText)
        $items.Add([pscustomobject]@{
            Directory     = $dir.FullName
            Name          = $dir.Name
            InstanceCfg   = $cfg
            ManifestPath  = $manifestPath
            Manifest      = $manifest
            IsPristine    = $isPristine
        })
    }
    return $items.ToArray()
}

function Find-ArcglPristineBackup {
    param([Parameter(Mandatory = $true)][object]$Context)
    $backups = @(Get-ArcglLabBackups -Context $Context)
    foreach ($b in $backups) {
        if ($b.IsPristine) { return $b }
    }
    return $null
}

function New-ArcglBackupDirectory {
    param([Parameter(Mandatory = $true)][object]$Context)
    if (-not (Test-Path -LiteralPath $Context.BackupRoot)) {
        New-Item -ItemType Directory -Force -Path $Context.BackupRoot | Out-Null
    }
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $name = $stamp
    $suffix = 2
    while (Test-Path -LiteralPath (Join-Path $Context.BackupRoot $name)) {
        $name = "$stamp-$suffix"
        $suffix++
    }
    $dir = Join-Path $Context.BackupRoot $name
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    return $dir
}

function Write-ArcglJsonFile {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][object]$Value
    )
    $json = $Value | ConvertTo-Json -Depth 8
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($Path, $json + "`r`n", $utf8)
}

function Write-ArcglTextFile {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Text
    )
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($Path, $Text, $utf8)
}

function Get-ArcglFileSha256 {
    param([Parameter(Mandatory = $true)][string]$Path)
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}

function Get-ArcglLabModJars {
    param([Parameter(Mandatory = $true)][object]$Context)
    $found = New-Object System.Collections.Generic.List[System.IO.FileInfo]
    if (-not (Test-Path -LiteralPath $Context.ModsDir)) { return }
    $modsFull = [System.IO.Path]::GetFullPath($Context.ModsDir).TrimEnd('\')
    foreach ($f in @(Get-ChildItem -LiteralPath $modsFull -File -Filter 'arcgl-diagnostics-*.jar' -ErrorAction SilentlyContinue)) {
        $parent = [System.IO.Path]::GetFullPath($f.DirectoryName).TrimEnd('\')
        if (-not [string]::Equals($parent, $modsFull, [System.StringComparison]::OrdinalIgnoreCase)) {
            throw "Refusing to touch jar outside lab mods directory: $($f.FullName)"
        }
        $found.Add($f)
    }
    return $found.ToArray()
}
