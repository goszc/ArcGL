<#
.SYNOPSIS
  Configures, builds and tests ArcGL with CMake + Ninja (MSVC by default).
.DESCRIPTION
  Default mode requires MSVC 2022 Build Tools (x64) + Windows SDK and locates
  vcvars64.bat via vswhere. It configures build\<Configuration>, builds with
  Ninja and runs CTest. Hardware GL tests skip with exit code 77 when no
  suitable GPU/driver is present (e.g. GitHub Actions runners).

  -DiagnosticMinGW builds a local diagnostic-only GCC/MinGW binary in build\diag
  using -DARCGL_ALLOW_NON_MSVC_DIAGNOSTIC=ON. Those artifacts are NOT release
  validated and must not be published.
.PARAMETER Configuration
  CMake build type: Debug or Release (default Release).
.PARAMETER DiagnosticMinGW
  Use the non-MSVC diagnostic GCC/MinGW toolchain instead of requiring MSVC.
.PARAMETER BuildDir
  Optional build directory (absolute or relative to the repository root).
  Default: build\<Configuration> for MSVC, build\diag for -DiagnosticMinGW.
.PARAMETER SkipTests
  Skip CTest (for example during CodeQL manual build tracing).
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [switch]$DiagnosticMinGW,
    [string]$BuildDir = '',
    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'
$workspace = [System.IO.Path]::GetFullPath($PSScriptRoot)

function Import-VsDevEnvironment {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
        throw "MSVC Build Tools not found (vswhere.exe missing at $vswhere). Install Visual Studio 2022 Build Tools with 'Desktop development with C++' and the Windows 11 SDK, or use -DiagnosticMinGW for a local diagnostic-only build."
    }
    $installationPath = @(& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null)
    if ($LASTEXITCODE -ne 0 -or $installationPath.Count -eq 0 -or -not $installationPath[0].Trim()) {
        throw "No Visual Studio installation with MSVC x64 C++ tools was found by vswhere. Install VS 2022 Build Tools (Desktop development with C++) or use -DiagnosticMinGW for a local diagnostic-only build."
    }
    $vsRoot = $installationPath[0].Trim()
    $vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'
    if (-not (Test-Path -LiteralPath $vcvars -PathType Leaf)) {
        throw "vcvars64.bat not found under $vsRoot. Install the MSVC x64 build tools or use -DiagnosticMinGW."
    }
    $tempDir = [System.IO.Path]::GetTempPath()
    $token = [guid]::NewGuid().ToString('N')
    $bat = Join-Path $tempDir ("arcgl_vcvars_{0}.bat" -f $token)
    $out = Join-Path $tempDir ("arcgl_vcvars_{0}.out" -f $token)
    $err = Join-Path $tempDir ("arcgl_vcvars_{0}.err" -f $token)
    try {
        $batText = "@echo off`r`ncall `"$vcvars`" >nul`r`nif errorlevel 1 exit /b 1`r`nset`r`n"
        [System.IO.File]::WriteAllText($bat, $batText, [System.Text.Encoding]::ASCII)
        $proc = Start-Process -FilePath 'cmd.exe' -ArgumentList @('/d', '/c', "`"$bat`"") -NoNewWindow -Wait -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
        if ($proc.ExitCode -ne 0) {
            $detail = ''
            if (Test-Path -LiteralPath $err) { $detail = ([System.IO.File]::ReadAllText($err)).Trim() }
            throw "vcvars64.bat failed with exit code $($proc.ExitCode). $detail"
        }
        foreach ($line in [System.IO.File]::ReadAllLines($out)) {
            $m = [regex]::Match($line, '^([^=]+)=(.*)$')
            if ($m.Success) {
                [System.Environment]::SetEnvironmentVariable($m.Groups[1].Value, $m.Groups[2].Value, 'Process')
            }
        }
    } finally {
        Remove-Item -LiteralPath $bat, $out, $err -Force -ErrorAction SilentlyContinue
    }
    $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
    if (-not $cl) {
        throw "MSVC environment was imported from $vcvars but cl.exe is still not on PATH."
    }
}

try {
    if (-not $BuildDir) {
        if ($DiagnosticMinGW) {
            $BuildDir = Join-Path $workspace 'build\diag'
        } else {
            $BuildDir = Join-Path $workspace ("build\{0}" -f $Configuration)
        }
    } else {
        if ([System.IO.Path]::IsPathRooted($BuildDir)) {
            $BuildDir = [System.IO.Path]::GetFullPath($BuildDir)
        } else {
            $BuildDir = [System.IO.Path]::GetFullPath((Join-Path $workspace $BuildDir))
        }
    }
    $BuildDir = [System.IO.Path]::GetFullPath($BuildDir)

    $cmakeCommand = Get-Command cmake -ErrorAction SilentlyContinue
    if (-not $cmakeCommand) {
        throw "cmake was not found on PATH. Install CMake (>= 3.25) and Ninja."
    }
    $cmakeExe = $cmakeCommand.Source
    $ctestCommand = Get-Command ctest -ErrorAction SilentlyContinue
    if (-not $ctestCommand) {
        throw "ctest was not found on PATH. It normally ships with CMake."
    }
    $ctestExe = $ctestCommand.Source
    $ninjaCommand = Get-Command ninja -ErrorAction SilentlyContinue
    if (-not $ninjaCommand) {
        throw "ninja was not found on PATH. Install Ninja and ensure it is on PATH."
    }

    $allowDiagnostic = if ($DiagnosticMinGW) { 'ON' } else { 'OFF' }
    if ($DiagnosticMinGW) {
        Write-Output "Configuring ArcGL diagnostic-only MinGW/GCC build (NOT release-validated)"
        $cacheFile = Join-Path $BuildDir 'CMakeCache.txt'
        if (-not (Test-Path -LiteralPath $cacheFile -PathType Leaf)) {
            $gpp = Get-Command g++ -ErrorAction SilentlyContinue
            if (-not $gpp) {
                throw "DiagnosticMinGW requires g++ on PATH (e.g. WinLibs MinGW GCC)."
            }
        }
    } else {
        Write-Output "Preparing MSVC x64 environment..."
        Import-VsDevEnvironment
        Write-Output "Configuring ArcGL $Configuration build with MSVC + Ninja"
    }

    $configureArgs = @(
        '-S', $workspace,
        '-B', $BuildDir,
        '-G', 'Ninja',
        "-DCMAKE_BUILD_TYPE=$Configuration",
        "-DARCGL_ALLOW_NON_MSVC_DIAGNOSTIC=$allowDiagnostic"
    )
    if ($DiagnosticMinGW) {
        $cacheFile = Join-Path $BuildDir 'CMakeCache.txt'
        if (-not (Test-Path -LiteralPath $cacheFile -PathType Leaf)) {
            $gpp = (Get-Command g++).Source
            $configureArgs += "-DCMAKE_CXX_COMPILER=$gpp"
        }
    }
    Write-Output ("cmake " + ($configureArgs -join ' '))
    & $cmakeExe @configureArgs
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed with exit code $LASTEXITCODE"
    }

    Write-Output "Building..."
    & $cmakeExe --build $BuildDir --parallel
    if ($LASTEXITCODE -ne 0) {
        throw "CMake build failed with exit code $LASTEXITCODE"
    }

    if (-not $SkipTests) {
        Write-Output "Running CTest (hardware GL tests skip with exit code 77 when no hardware context is available)..."
        & $ctestExe --test-dir $BuildDir --output-on-failure -C $Configuration --timeout 600
        if ($LASTEXITCODE -ne 0) {
            throw "CTest failed with exit code $LASTEXITCODE"
        }
    } else {
        Write-Output "Skipping CTest (-SkipTests)."
    }

    Write-Output ("Build OK: {0}" -f $BuildDir)
    $dll = Join-Path $BuildDir 'arcgl_gl.dll'
    if (Test-Path -LiteralPath $dll -PathType Leaf) {
        Write-Output ("ArcGL DLL: {0}" -f $dll)
    }
    exit 0
} catch {
    [Console]::Error.WriteLine("build.ps1: " + $_.Exception.Message)
    exit 1
}
