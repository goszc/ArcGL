<#
.SYNOPSIS
  Collects the local ArcGL system/software inventory and writes a sanitized copy.
.DESCRIPTION
  Raw output stays in reports/local and is git-ignored. The sanitized copy contains
  only hardware, driver, tool and isolated-instance metadata; it contains no account
  data, tokens, usernames, machine names or absolute user paths.
#>
[CmdletBinding()]
param(
    [string]$OutputDir = '',
    [string]$GlInfoJson = '',
    [switch]$SkipFull
)

$ErrorActionPreference = 'Stop'
if (-not $OutputDir) { $OutputDir = Join-Path $PSScriptRoot '..\reports' }
$OutputDir = [System.IO.Path]::GetFullPath($OutputDir)
$localDir = Join-Path $OutputDir 'local'
New-Item -ItemType Directory -Force -Path $OutputDir, $localDir | Out-Null

function Get-CommandVersion([string]$Name, [string[]]$Arguments = @('--version')) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if (-not $cmd) { return $null }
    try {
        $text = (& $cmd.Source @Arguments 2>&1 | Out-String).Trim()
        return [ordered]@{ version = $text }
    } catch {
        return [ordered]@{ version = 'unknown' }
    }
}

function Get-FileVersion([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    $v = (Get-Item -LiteralPath $Path).VersionInfo
    return [pscustomobject]@{
        fileVersion = $v.FileVersion
        productVersion = $v.ProductVersion
    }
}

function Get-PeArchitecture([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    try {
        $fs = [System.IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
        try {
            $br = New-Object System.IO.BinaryReader($fs)
            $fs.Position = 0x3C
            $peOffset = $br.ReadInt32()
            $fs.Position = $peOffset + 4
            $machine = $br.ReadUInt16()
            switch ($machine) {
                0x8664 { return 'x64' }
                0x14c { return 'x86' }
                0xAA64 { return 'arm64' }
                default { return ('0x{0:X4}' -f $machine) }
            }
        } finally { $fs.Dispose() }
    } catch { return $null }
}

# --- OS / machine ---------------------------------------------------------
$os = Get-CimInstance Win32_OperatingSystem
$cs = Get-CimInstance Win32_ComputerSystem
$cpuList = @(Get-CimInstance Win32_Processor)
$cpu = [ordered]@{
    name = ($cpuList | ForEach-Object { $_.Name.Trim() }) -join '; '
    manufacturer = ($cpuList | Select-Object -First 1).Manufacturer
    physicalCores = [int](($cpuList | Measure-Object NumberOfCores -Sum).Sum)
    logicalProcessors = [int](($cpuList | Measure-Object NumberOfLogicalProcessors -Sum).Sum)
    maxClockMHz = [int](($cpuList | Measure-Object MaxClockSpeed -Maximum).Maximum)
    virtualizationFirmwareEnabled = [bool]($cpuList | Select-Object -First 1).VirtualizationFirmwareEnabled
}
$memory = [ordered]@{
    totalPhysicalGB = [math]::Round($cs.TotalPhysicalMemory / 1GB, 2)
    visiblePhysicalGB = [math]::Round($os.TotalVisibleMemorySize / 1MB, 2)
    freePhysicalGB = [math]::Round($os.FreePhysicalMemory / 1MB, 2)
    modules = @(Get-CimInstance Win32_PhysicalMemory | ForEach-Object {
        [ordered]@{ capacityGB = [math]::Round($_.Capacity / 1GB, 0); speedMTs = $_.Speed; configuredClockMHz = $_.ConfiguredClockSpeed; manufacturer = $_.Manufacturer; partNumber = $_.PartNumber }
    })
}

# --- GPU / display --------------------------------------------------------
$gpus = @()
foreach ($vc in @(Get-CimInstance Win32_VideoController)) {
    $reg = $null
    $pnp = $vc.PNPDeviceID
    if ($pnp -match 'PCI\\(VEN_[0-9A-F]{4}&DEV_[0-9A-F]{4})') {
        $id = $Matches[1]
        $classKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'
        foreach ($sub in Get-ChildItem $classKey -ErrorAction SilentlyContinue) {
            $p = Get-ItemProperty $sub.PSPath -ErrorAction SilentlyContinue
            if ($p.MatchingDeviceId -and ($p.MatchingDeviceId -replace '\\','&') -match [regex]::Escape($id)) {
                $reg = $p; break
            }
        }
    }
    $vram = $null
    if ($reg -and $reg.'HardwareInformation.qwMemorySize') { $vram = [int64]$reg.'HardwareInformation.qwMemorySize' }
    elseif ($vc.AdapterRAM -and $vc.AdapterRAM -gt 0) { $vram = [int64]$vc.AdapterRAM }
    $pnpSanitized = $null
    if ($vc.PNPDeviceID) {
        if ($vc.PNPDeviceID -match '^(PCI\\VEN_[0-9A-Fa-f]{4}&DEV_[0-9A-Fa-f]{4}(?:&SUBSYS_[0-9A-Fa-f]{8})?(?:&REV_[0-9A-Fa-f]{2})?)') {
            $pnpSanitized = $Matches[1]
        } else {
            $pnpSanitized = ($vc.PNPDeviceID -replace '\\[^\\]*$', '')
        }
    }
    $gpus += [ordered]@{
        name = $vc.Name
        pnpDeviceId = $pnpSanitized
        vendor = if ($vc.Name -match 'Intel') { 'Intel' } elseif ($vc.Name -match 'NVIDIA') { 'NVIDIA' } elseif ($vc.Name -match 'AMD|Radeon') { 'AMD' } else { 'unknown' }
        driverVersion = $vc.DriverVersion
        driverDate = if ($vc.DriverDate) { $vc.DriverDate.ToString('yyyy-MM-dd') } else { $null }
        status = $vc.Status
        vramBytesFromRegistry = $vram
        vramGBFromRegistry = if ($vram) { [math]::Round($vram / 1GB, 2) } else { $null }
        pciLink = [ordered]@{ currentGeneration = $null; currentWidth = $null; maxGeneration = $null; maxWidth = $null; note = 'Not exposed reliably by Win32_* or the display class registry on this system.' }
        rebar = [ordered]@{ supported = $null; enabled = $null; note = 'Not reliably detectable through standard Win32 API/registry here; requires vendor utility or UEFI/PCI configuration access.' }
    }
}
$display = [ordered]@{
    currentResolution = if ($gpus.Count -gt 0) { "$($gpus[0].currentHorizontalResolution)x$($gpus[0].currentVerticalResolution)" } else { $null }
    refreshRateHz = if ($gpus.Count -gt 0) { $gpus[0].currentRefreshRate } else { $null }
    gpus = $gpus
}

# --- OpenGL from probe (optional) ----------------------------------------
$gl = $null
if ($GlInfoJson -and (Test-Path -LiteralPath $GlInfoJson)) {
    $gl = Get-Content -LiteralPath $GlInfoJson -Raw | ConvertFrom-Json
} else {
    $candidate = Join-Path $PSScriptRoot '..\reports\local\gl_info.json'
    if (Test-Path -LiteralPath $candidate) { $gl = Get-Content -LiteralPath $candidate -Raw | ConvertFrom-Json }
}

# --- Toolchain ------------------------------------------------------------
$vswhere = @(
    "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe",
    "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe"
) | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
$msvc = [ordered]@{ installed = $false; installations = @() }
if ($vswhere) {
    try {
        $vs = (& $vswhere -all -products * -format json 2>$null | ConvertFrom-Json)
        if ($vs) {
            $msvc.installed = $true
            $msvc.installations = @($vs | ForEach-Object { [ordered]@{ displayName = $_.displayName; installationVersion = $_.installationVersion; path = $_.installationPath } })
        }
    } catch { }
}
$kitsRoots = @("${env:ProgramFiles(x86)}\Windows Kits\10\Include", "$env:ProgramFiles\Windows Kits\10\Include") | Where-Object { Test-Path -LiteralPath $_ }
$sdkVersions = @()
foreach ($kr in $kitsRoots) { $sdkVersions += @(Get-ChildItem -LiteralPath $kr -Directory -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name) }
$gcc = Get-CommandVersion 'gcc'
$gpp = Get-CommandVersion 'g++'
$tools = [ordered]@{
    msvc = $msvc
    windowsSdk = [ordered]@{ installed = ($sdkVersions.Count -gt 0); versions = @($sdkVersions | Sort-Object -Unique) }
    cmake = Get-CommandVersion 'cmake'
    ninja = Get-CommandVersion 'ninja'
    git = Get-CommandVersion 'git'
    python = Get-CommandVersion 'python'
    gccDiagnosticOnly = $gcc
    gppDiagnosticOnly = $gpp
    clang = Get-CommandVersion 'clang'
}

# --- Prism Launcher / Minecraft ------------------------------------------
$prism = [ordered]@{ installed = $false; instances = @(); java = @(); shaderpacks = @(); notes = @() }
$prismExeCandidates = @(
    "$env:LOCALAPPDATA\Programs\PrismLauncher\prismlauncher.exe",
    "${env:ProgramFiles}\PrismLauncher\prismlauncher.exe"
) | Where-Object { Test-Path -LiteralPath $_ }
$prismData = Join-Path $env:APPDATA 'PrismLauncher'
if ($prismExeCandidates -and (Test-Path -LiteralPath $prismData)) {
    $prism.installed = $true
    $exe = $prismExeCandidates | Select-Object -First 1
    $prism.launcher = [ordered]@{ version = (Get-FileVersion $exe) }
    $prism.localLauncherPath = $exe
    $instancesDir = Join-Path $prismData 'instances'
    foreach ($dir in @(Get-ChildItem -LiteralPath $instancesDir -Directory -ErrorAction SilentlyContinue)) {
        $mc = Join-Path $dir.FullName 'minecraft'
        if (-not (Test-Path -LiteralPath $mc)) { $mc = Join-Path $dir.FullName '.minecraft' }
        $cfg = @{}
        $cfgPath = Join-Path $dir.FullName 'instance.cfg'
        if (Test-Path -LiteralPath $cfgPath) {
            foreach ($line in Get-Content -LiteralPath $cfgPath) {
                if ($line -match '^([^=]+)=(.*)$') { $cfg[$Matches[1]] = $Matches[2] }
            }
        }
        $pack = $null
        $mmc = Join-Path $dir.FullName 'mmc-pack.json'
        if (Test-Path -LiteralPath $mmc) {
            $p = Get-Content -LiteralPath $mmc -Raw | ConvertFrom-Json
            $pack = @($p.components | ForEach-Object { [ordered]@{ uid = $_.uid; version = $_.version } })
        }
        $mods = @()
        $modsDir = Join-Path $mc 'mods'
        if (Test-Path -LiteralPath $modsDir) {
            $mods = @(Get-ChildItem -LiteralPath $modsDir -Filter '*.jar' -File -ErrorAction SilentlyContinue | Sort-Object Name | ForEach-Object { [ordered]@{ file = $_.Name; bytes = $_.Length } })
        }
        $saves = @()
        $savesDir = Join-Path $mc 'saves'
        if (Test-Path -LiteralPath $savesDir) {
            $saves = @(Get-ChildItem -LiteralPath $savesDir -Directory -ErrorAction SilentlyContinue | ForEach-Object {
                $size = (Get-ChildItem -LiteralPath $_.FullName -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum
                [ordered]@{ name = $_.Name; sizeMB = [math]::Round($size / 1MB, 1) }
            })
        }
        $shaders = @(Get-ChildItem -LiteralPath (Join-Path $mc 'shaderpacks') -Filter '*.zip' -File -ErrorAction SilentlyContinue | Sort-Object Name | ForEach-Object { $_.Name })
        $prism.instances += [ordered]@{
            id = $dir.Name
            managedPack = $cfg['ManagedPackName']
            managedPackVersion = $cfg['ManagedPackVersionName']
            javaPathIsOverride = $cfg['OverrideJavaLocation'] -eq 'true'
            javaVersion = $cfg['JavaVersion']
            javaVendor = $cfg['JavaVendor']
            maxMemoryMB = $cfg['MaxMemAlloc']
            components = $pack
            mods = $mods
            saves = $saves
            shaderpacks = $shaders
        }
    }
    $javaRoot = Join-Path $prismData 'java'
    foreach ($j in @(Get-ChildItem -LiteralPath $javaRoot -Directory -ErrorAction SilentlyContinue)) {
        $jx = Get-ChildItem -LiteralPath $j.FullName -Recurse -File -Filter 'java.exe' -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($jx) {
            $verLine = 'unknown'
            try { $verLine = ((& $jx.FullName -version 2>&1 | Select-Object -First 1) -join '').Trim() } catch { }
            $prism.java += [ordered]@{ component = $j.Name; versionLine = $verLine; architecture = (Get-PeArchitecture $jx.FullName); localPath = $jx.FullName }
        } else {
            $prism.java += [ordered]@{ component = $j.Name; versionLine = 'not-found'; architecture = $null }
        }
    }
} else {
    $prism.notes += 'Prism Launcher data directory or executable not found.'
}

# --- Profilers / observability -------------------------------------------
$obs = [ordered]@{
    presentMonService = (Get-Service -Name 'PresentMonService' -ErrorAction SilentlyContinue | Select-Object -First 1 | ForEach-Object { $_.Status.ToString() })
    presentMonCli = @(Get-ChildItem -LiteralPath "${env:ProgramFiles(x86)}\RivaTuner Statistics Server\Plugins\Client\PresentMonDataProvider" -Filter 'PresentMon-*-x64*.exe' -ErrorAction SilentlyContinue | Sort-Object Name | ForEach-Object { $_.Name })
    wpr = if (Get-Command 'wpr.exe' -ErrorAction SilentlyContinue) { 'wpr.exe' } else { $null }
    gpuZ = [bool](@("${env:ProgramFiles(x86)}\GPU-Z", "${env:ProgramFiles}\GPU-Z") | Where-Object { Test-Path -LiteralPath $_ })
    msiAfterburner = Test-Path -LiteralPath "${env:ProgramFiles(x86)}\MSI Afterburner\MSIAfterburner.exe"
    rtss = Test-Path -LiteralPath "${env:ProgramFiles(x86)}\RivaTuner Statistics Server\RTSS.exe"
    intelGpa = @(Get-ChildItem -LiteralPath (Join-Path $env:ProgramFiles 'Intel') -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'GPA|Graphics Performance' } | Sort-Object Name | ForEach-Object { $_.Name })
}

$inventory = [ordered]@{
    schema = 'arcgl.system_inventory.v1'
    collectedAtUtc = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    os = [ordered]@{
        caption = $os.Caption
        version = $os.Version
        build = [int]$os.BuildNumber
        architecture = $os.OSArchitecture
        locale = $os.Locale
    }
    system = [ordered]@{
        manufacturer = $cs.Manufacturer
        model = $cs.Model
        machine = $env:COMPUTERNAME
        user = $env:USERNAME
    }
    cpu = $cpu
    memory = $memory
    display = $display
    toolchain = $tools
    prism = $prism
    gl = $gl
    observability = $obs
    sources = [ordered]@{
        discovery = 'scripts/discover_system.ps1'
        openGlProbe = 'build/<config>/arcgl_probe.exe --json'
    }
}

$fullPath = Join-Path $localDir 'system_inventory_full.json'
if (-not $SkipFull) { $inventory | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $fullPath -Encoding UTF8 }

# --- Sanitize -------------------------------------------------------------
function Test-SensitiveKeyName([string]$Name) {
    if ([string]::IsNullOrEmpty($Name)) { return $false }
    if ($Name -match '^(?i)(machine|machinename|computername|hostname|user|username|account|email|token|password|secret)$') { return $true }
    # Strip every filesystem path property (path, paths, localPath, localLauncherPath, javaPath, sourcePath, ...).
    if ($Name -match '(?i)^(paths?|.*path)$') { return $true }
    return $false
}

function Protect-InventoryString([string]$Text) {
    if ($null -eq $Text -or $Text.Length -eq 0) { return $Text }
    $s = $Text
    # Replace the most specific values first; guard against empty environment variables.
    if ($env:USERPROFILE) { $s = $s -replace [regex]::Escape($env:USERPROFILE), '<home>' }
    if ($env:USERNAME) { $s = $s -replace [regex]::Escape($env:USERNAME), '<user>' }
    if ($env:COMPUTERNAME) { $s = $s -replace [regex]::Escape($env:COMPUTERNAME), '<machine>' }
    $s = $s -replace '(?i)\b[A-Z]:\\Users\\[^\\\s"''<>]+', '<home>'
    $s = $s -replace '(?i)\b[A-Z]:/Users/[^/\s"''<>]+', '<home>'
    $s = $s -replace '(?i)(?<![\w.-])/home/[^/\s"''<>]+', '<home>'
    $s = $s -replace '(?i)(?<![\w.-])/Users/[^/\s"''<>]+', '<home>'
    $s = $s -replace '(?i)\b[A-Z]:\\[^\s"''<>]+', '<path>'
    $s = $s -replace '(?i)\b[A-Z]:/[^\s"''<>]+', '<path>'
    return $s
}

function ConvertTo-SanitizedValue {
    param(
        [AllowNull()] $Value,
        [int]$Depth = 0,
        [string]$KeyName = ''
    )
    if ($null -eq $Value) { return $null }
    if ($Depth -gt 32) { return $null }
    if ($Value -is [string]) {
        $text = Protect-InventoryString $Value
        if ($KeyName -eq 'version') {
            $text = (($text -split '\r?\n') | Select-Object -First 1)
        }
        return $text
    }
    if ($Value -is [System.Collections.IDictionary]) {
        $out = [ordered]@{}
        foreach ($k in @($Value.Keys)) {
            $keyName = [string]$k
            if (Test-SensitiveKeyName $keyName) { continue }
            $out[$keyName] = ConvertTo-SanitizedValue -Value $Value[$k] -Depth ($Depth + 1) -KeyName $keyName
        }
        return $out
    }
    if ($Value -is [System.Management.Automation.PSCustomObject]) {
        $out = [ordered]@{}
        foreach ($prop in @($Value.PSObject.Properties)) {
            $keyName = [string]$prop.Name
            if (Test-SensitiveKeyName $keyName) { continue }
            $out[$keyName] = ConvertTo-SanitizedValue -Value $prop.Value -Depth ($Depth + 1) -KeyName $keyName
        }
        return $out
    }
    if ($Value -is [System.Collections.IEnumerable] -and $Value -isnot [string]) {
        $items = New-Object System.Collections.ArrayList
        foreach ($item in $Value) {
            $converted = ConvertTo-SanitizedValue -Value $item -Depth ($Depth + 1)
            [void]$items.Add($converted)
        }
        return (,$items.ToArray())
    }
    return $Value
}

$sanitized = ConvertTo-SanitizedValue -Value $inventory
$sanitizedPath = Join-Path $OutputDir 'system_inventory.json'
$sanitized | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $sanitizedPath -Encoding UTF8
Write-Output "Wrote local inventory: $fullPath"
Write-Output "Wrote sanitized inventory: $sanitizedPath"
