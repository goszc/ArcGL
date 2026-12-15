<#
.SYNOPSIS
  Collects sanitized local diagnostic info and wraps tools\arcgl_diag.py.
.DESCRIPTION
  Always writes a sanitized environment/log summary to
  reports\local\diagnostics\<timestamp>\system_sanitized.json (or -OutputDir).
  The summary never includes account files, launch tokens, session token values
  or raw credential files: it reads only OS/hardware inventory, whitelisted lab
  instance.cfg keys, mod file names, process names and filtered log lines, and
  applies redaction for user paths, tokens, emails and IP addresses.

  If extra arguments are supplied (and -LocalOnly is not set), they are forwarded
  unchanged to tools\arcgl_diag.py (the loopback loopback diagnostics client), e.g.:
    .\diagnose.ps1 status
    .\diagnose.ps1 --help
    .\diagnose.ps1 -LocalOnly
  With no extra arguments only the local sanitized report is collected.
.PARAMETER OutputDir
  Output directory for system_sanitized.json (default reports\local\diagnostics\<timestamp>).
.PARAMETER LocalOnly
  Only collect the sanitized local report; do not invoke tools\arcgl_diag.py.
.PARAMETER ToolArgs
  Remaining arguments forwarded verbatim to tools\arcgl_diag.py.
#>
param(
    [string]$OutputDir = '',
    [switch]$LocalOnly,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ToolArgs = @()
)

$ErrorActionPreference = 'Stop'
$workspace = [System.IO.Path]::GetFullPath($PSScriptRoot)
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)

function Protect-SanitizedText {
    param([AllowNull()][string]$Text)
    if ($null -eq $Text) { return $null }
    $s = $Text
    $paths = @(
        @($env:USERPROFILE, '<USERPROFILE>'),
        @($env:APPDATA, '<APPDATA>'),
        @($env:LOCALAPPDATA, '<LOCALAPPDATA>')
    )
    foreach ($pair in $paths) {
        if ($pair[0]) {
            $s = [regex]::Replace($s, [regex]::Escape([string]$pair[0]), [string]$pair[1], [System.Text.RegularExpressions.RegexOptions]::IgnoreCase)
        }
    }
    if ($env:USERNAME) {
        $s = [regex]::Replace($s, '(?i)\b' + [regex]::Escape($env:USERNAME) + '\b', '<USER>')
    }
    $s = [regex]::Replace($s, '(?i)([A-Z]:[\\/]+Users[\\/]+)[^\\/\s"''<>]+', '${1}<USER>')
    $s = [regex]::Replace($s, '(?i)(gh[pousr]_[A-Za-z0-9_]{10,}|github_pat_[A-Za-z0-9_]{10,})', '<REDACTED_TOKEN>')
    $s = [regex]::Replace($s, '(?i)\b(bearer)\s+[A-Za-z0-9._~+/=-]{8,}', '$1 <REDACTED_TOKEN>')
    $s = [regex]::Replace($s, '(?i)\b(token|secret|password|passwd|api[_-]?key|authorization)\b\s*[=:]\s*[^\s"'',;]+', '$1=<REDACTED>')
    $s = [regex]::Replace($s, '[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}', '<EMAIL>')
    $s = [regex]::Replace($s, '(?i)(\b\d{1,3}\.){3}\d{1,3}\b', '<IP>')
    return $s
}

function Get-CommandVersion {
    param(
        [string]$Exe,
        [string[]]$VersionArgs = @('--version')
    )
    $cmd = Get-Command $Exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $cmd) { return $null }
    try {
        $lines = @(& $cmd.Source @VersionArgs 2>&1)
        foreach ($line in $lines) {
            $text = ([string]$line).Trim()
            if ($text) { return (Protect-SanitizedText $text) }
        }
    } catch { return $null }
    return $null
}

# --- Output directory ------------------------------------------------------------
if (-not $OutputDir) {
    $OutputDir = Join-Path $workspace ("reports\local\diagnostics\{0}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
} elseif ([System.IO.Path]::IsPathRooted($OutputDir)) {
    $OutputDir = [System.IO.Path]::GetFullPath($OutputDir)
} else {
    $OutputDir = [System.IO.Path]::GetFullPath((Join-Path $workspace $OutputDir))
}
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

$report = [ordered]@{
    schema = 'arcgl.diagnose.v1'
    generatedAtUtc = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    sanitized = $true
    note = 'Sanitized summary only. Does not include account files, tokens, session token values, raw logs or full local paths.'
}

# --- OS / CPU / memory / GPU -----------------------------------------------------
try {
    $os = Get-CimInstance Win32_OperatingSystem -ErrorAction Stop
    $report['os'] = [ordered]@{
        caption = Protect-SanitizedText ([string]$os.Caption)
        version = [string]$os.Version
        build = [string]$os.BuildNumber
        architecture = [string]$os.OSArchitecture
    }
} catch {
    $report['os'] = [ordered]@{ available = $false; reason = 'CIM query failed: ' + (Protect-SanitizedText $_.Exception.Message) }
}
try {
    $cpu = Get-CimInstance Win32_Processor -ErrorAction Stop | Select-Object -First 1
    $report['cpu'] = [ordered]@{
        name = Protect-SanitizedText ([string]$cpu.Name).Trim()
        cores = $cpu.NumberOfCores
        logicalProcessors = $cpu.NumberOfLogicalProcessors
    }
} catch {
    $report['cpu'] = [ordered]@{ available = $false; reason = 'CIM query failed: ' + (Protect-SanitizedText $_.Exception.Message) }
}
try {
    $cs = Get-CimInstance Win32_ComputerSystem -ErrorAction Stop
    $report['memory'] = [ordered]@{
        totalPhysicalBytes = [int64]$cs.TotalPhysicalMemory
        totalPhysicalGiB = [math]::Round(([double]$cs.TotalPhysicalMemory / 1073741824.0), 2)
    }
} catch {
    $report['memory'] = [ordered]@{ available = $false; reason = 'CIM query failed: ' + (Protect-SanitizedText $_.Exception.Message) }
}
try {
    $gpuList = New-Object System.Collections.Generic.List[object]
    foreach ($g in @(Get-CimInstance Win32_VideoController -ErrorAction Stop)) {
        $gpuList.Add([ordered]@{
            name = Protect-SanitizedText ([string]$g.Name)
            driverVersion = [string]$g.DriverVersion
            driverDate = if ($g.DriverDate) { ([datetime]$g.DriverDate).ToString('yyyy-MM-dd') } else { $null }
            pnpDeviceId = Protect-SanitizedText ([string]$g.PNPDeviceID)
        })
    }
    $report['gpus'] = $gpuList.ToArray()
} catch {
    $report['gpus'] = @()
    $report['gpusReason'] = 'CIM query failed: ' + (Protect-SanitizedText $_.Exception.Message)
}

# --- Tool versions ---------------------------------------------------------------
$report['tools'] = [ordered]@{
    powershell = $PSVersionTable.PSVersion.ToString()
    cmake = Get-CommandVersion -Exe 'cmake' -VersionArgs @('--version')
    ninja = Get-CommandVersion -Exe 'ninja' -VersionArgs @('--version')
    git = Get-CommandVersion -Exe 'git' -VersionArgs @('--version')
    python = Get-CommandVersion -Exe 'python' -VersionArgs @('--version')
    java = Get-CommandVersion -Exe 'java' -VersionArgs @('-version')
}

# --- Sanitized ArcGL Lab instance metadata (whitelisted keys only) ---------------
$labDir = Join-Path $env:APPDATA 'PrismLauncher\instances\ArcGL Lab'
$labInfo = [ordered]@{ present = (Test-Path -LiteralPath $labDir -PathType Container) }
if ($labInfo.present) {
    $cfgPath = Join-Path $labDir 'instance.cfg'
    if (Test-Path -LiteralPath $cfgPath -PathType Leaf) {
        $wanted = @('name', 'MaxMemAlloc', 'MinMemAlloc', 'JavaVersion', 'OverrideJavaArgs', 'JvmArgs')
        $values = @{}
        foreach ($line in [System.IO.File]::ReadAllLines($cfgPath)) {
            $m = [regex]::Match($line, '^\s*([^=]+?)=(.*)$')
            if ($m.Success) {
                $key = $m.Groups[1].Value.Trim()
                if ($wanted -contains $key) { $values[$key] = $m.Groups[2].Value }
            }
        }
        $jvmRaw = ''
        if ($values.ContainsKey('JvmArgs')) { $jvmRaw = $values['JvmArgs'] }
        $jvmDecoded = $jvmRaw
        if ($jvmDecoded.Length -ge 2 -and $jvmDecoded.StartsWith('"') -and $jvmDecoded.EndsWith('"')) {
            $jvmDecoded = $jvmDecoded.Substring(1, $jvmDecoded.Length - 2).Replace('\"', '"').Replace('\\', '\')
        }
        $labInfo['name'] = if ($values.ContainsKey('name')) { Protect-SanitizedText $values['name'] } else { $null }
        $labInfo['maxMemAlloc'] = if ($values.ContainsKey('MaxMemAlloc')) { $values['MaxMemAlloc'] } else { $null }
        $labInfo['minMemAlloc'] = if ($values.ContainsKey('MinMemAlloc')) { $values['MinMemAlloc'] } else { $null }
        $labInfo['javaVersion'] = if ($values.ContainsKey('JavaVersion')) { Protect-SanitizedText $values['JavaVersion'] } else { $null }
        $labInfo['overrideJavaArgs'] = if ($values.ContainsKey('OverrideJavaArgs')) { $values['OverrideJavaArgs'] } else { $null }
        $labInfo['jvmArgsSanitized'] = Protect-SanitizedText $jvmDecoded
        $labInfo['hasArcglLibNameArg'] = ($jvmDecoded -match '-Dorg\.lwjgl\.opengl\.libname=')
    }
    $modsDir = Join-Path $labDir 'minecraft\mods'
    if (Test-Path -LiteralPath $modsDir -PathType Container) {
        $modNames = @(Get-ChildItem -LiteralPath $modsDir -File -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name | Sort-Object)
        $labInfo['mods'] = @($modNames | Select-Object -First 300)
        $labInfo['modCount'] = $modNames.Count
    }
    $labInfo['hasDiagnosticsSessionFile'] = (Test-Path -LiteralPath (Join-Path $labDir 'minecraft\arcgl-diagnostics-session.json') -PathType Leaf)
}
$report['arcglLab'] = $labInfo
$report['runningProcesses'] = @(
    Get-Process -ErrorAction SilentlyContinue |
        Where-Object { $_.ProcessName -match '^(prismlauncher|javaw?|Minecraft)' } |
        Group-Object ProcessName |
        ForEach-Object { [ordered]@{ name = $_.Name; count = $_.Count } }
)

# --- Filtered log excerpts (never copied wholesale) ------------------------------
function Get-FilteredLogLines {
    param(
        [string]$Path,
        [int]$TailLines = 2000,
        [int]$MaxLines = 60,
        [string]$Pattern = '(?i)arcgl|GL_VENDOR|GL_RENDERER|GL_VERSION|verified|safe_mode|workaround|error|warn|fail'
    )
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return @() }
    try {
        $lines = @(Get-Content -LiteralPath $Path -Tail $TailLines -ErrorAction Stop)
    } catch { return @() }
    $out = New-Object System.Collections.Generic.List[string]
    foreach ($line in $lines) {
        if ($line -match $Pattern) {
            $out.Add((Protect-SanitizedText ([string]$line)))
            if ($out.Count -ge $MaxLines) { break }
        }
    }
    return $out.ToArray()
}

$arcglLogs = New-Object System.Collections.Generic.List[object]
$logCandidates = @(
    'build\Release\arcgl.log',
    'build\Debug\arcgl.log',
    'build\diag\arcgl.log'
)
foreach ($rel in $logCandidates) {
    $p = Join-Path $workspace $rel
    if (Test-Path -LiteralPath $p -PathType Leaf) {
        $f = Get-Item -LiteralPath $p
        $arcglLogs.Add([ordered]@{
            relativePath = $rel
            lastWriteUtc = $f.LastWriteTimeUtc.ToString('yyyy-MM-ddTHH:mm:ssZ')
            lines = @(Get-FilteredLogLines -Path $p -Pattern '(?i)arcgl|GL_VENDOR|GL_RENDERER|GL_VERSION|vendor|renderer|verified|safe_mode|profile|workaround|error|warn')
        })
    }
}
$report['arcglLogs'] = $arcglLogs.ToArray()

$mcLog = Join-Path $labDir 'minecraft\logs\latest.log'
$report['minecraftLogExcerpt'] = [ordered]@{
    present = (Test-Path -LiteralPath $mcLog -PathType Leaf)
    lines = @(Get-FilteredLogLines -Path $mcLog -TailLines 3000 -MaxLines 60 -Pattern '(?i)arcgl|GL_VENDOR|GL_RENDERER|GL_VERSION|LWJGL|voxy|fabric.*(error|fail)|mixin.*(error|fail)|crash|OpenGL|java version|minecraft 26')
}

$crashDir = Join-Path $labDir 'minecraft\crash-reports'
$report['crashReportNames'] = @()
if (Test-Path -LiteralPath $crashDir -PathType Container) {
    $report['crashReportNames'] = @(Get-ChildItem -LiteralPath $crashDir -File -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name | Sort-Object | Select-Object -First 50)
}

$reportPath = Join-Path $OutputDir 'system_sanitized.json'
[System.IO.File]::WriteAllText($reportPath, ($report | ConvertTo-Json -Depth 10) + "`r`n", $utf8NoBom)
Write-Output "Sanitized local diagnostics written: $reportPath"

# --- Live diagnostics tool wrapper ------------------------------------------------
$diagTool = Join-Path $workspace 'tools\arcgl_diag.py'
$hasToolArgs = $false
if ($ToolArgs) {
    foreach ($a in $ToolArgs) { if ($null -ne $a) { $hasToolArgs = $true; break } }
}

if ($LocalOnly) {
    Write-Output "Local-only mode: tools\arcgl_diag.py was not invoked."
    exit 0
}
if (-not $hasToolArgs) {
    if (Test-Path -LiteralPath $diagTool -PathType Leaf) {
        Write-Output "No live diagnostics command supplied. Examples: .\diagnose.ps1 status ; .\diagnose.ps1 --help ; .\diagnose.ps1 -LocalOnly"
    } else {
        [Console]::Error.WriteLine("diagnose.ps1: tools\arcgl_diag.py not found at $diagTool; live diagnostics unavailable (local report only).")
    }
    exit 0
}
if (-not (Test-Path -LiteralPath $diagTool -PathType Leaf)) {
    [Console]::Error.WriteLine("diagnose.ps1: tools\arcgl_diag.py not found at $diagTool.")
    exit 2
}

$pyExe = $null
$pyPrefix = New-Object System.Collections.Generic.List[string]
if ($env:ARCGL_PYTHON) {
    $candidate = $env:ARCGL_PYTHON
    if (Test-Path -LiteralPath $candidate -PathType Leaf) {
        $pyExe = $candidate
    } else {
        $cmd = Get-Command $candidate -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($cmd) { $pyExe = $cmd.Source }
    }
    if (-not $pyExe) {
        [Console]::Error.WriteLine("diagnose.ps1: ARCGL_PYTHON points to a missing executable: $candidate")
        exit 2
    }
} else {
    $cmd = Get-Command python -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd) {
        $pyExe = $cmd.Source
    } else {
        $cmd = Get-Command py -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($cmd) {
            $pyExe = $cmd.Source
            $pyPrefix.Add('-3')
        }
    }
}
if (-not $pyExe) {
    [Console]::Error.WriteLine("diagnose.ps1: Python 3 was not found on PATH. Install Python or set ARCGL_PYTHON to python.exe.")
    exit 2
}

$allArgs = New-Object System.Collections.Generic.List[string]
foreach ($p in $pyPrefix) { $allArgs.Add($p) }
$allArgs.Add($diagTool)
foreach ($a in $ToolArgs) {
    if ($null -ne $a) { $allArgs.Add($a) }
}
$argArray = $allArgs.ToArray()
& $pyExe @argArray
$code = $LASTEXITCODE
if ($null -eq $code) { $code = 0 }
exit $code
