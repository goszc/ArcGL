<#
.SYNOPSIS
  Wrapper for tools\compare_results.py (benchmark result comparator).
.DESCRIPTION
  All arguments are forwarded unchanged to tools\compare_results.py. Example:
    .\compare.ps1 reports\local\baseline.json reports\local\candidate.json --noise-threshold 3 --output-json reports\local\compare.json
  Run `.\compare.ps1 --help` for options. Requires Python 3 on PATH (or
  ARCGL_PYTHON pointing to python.exe).
#>
param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ToolArgs = @()
)

$ErrorActionPreference = 'Stop'
$workspace = [System.IO.Path]::GetFullPath($PSScriptRoot)
$tool = Join-Path $workspace 'tools\compare_results.py'

if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) {
    [Console]::Error.WriteLine("compare.ps1: tools\compare_results.py not found at $tool.")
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
        [Console]::Error.WriteLine("compare.ps1: ARCGL_PYTHON points to a missing executable: $candidate")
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
    [Console]::Error.WriteLine("compare.ps1: Python 3 was not found on PATH. Install Python or set ARCGL_PYTHON to python.exe.")
    exit 2
}

$allArgs = New-Object System.Collections.Generic.List[string]
foreach ($p in $pyPrefix) { $allArgs.Add($p) }
$allArgs.Add($tool)
if ($ToolArgs) {
    foreach ($a in $ToolArgs) {
        if ($null -ne $a) { $allArgs.Add($a) }
    }
}
$argArray = $allArgs.ToArray()
& $pyExe @argArray
$code = $LASTEXITCODE
if ($null -eq $code) { $code = 0 }
exit $code
