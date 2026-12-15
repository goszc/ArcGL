<#
.SYNOPSIS
  Rolls back ArcGL from Prism Launcher's `ArcGL Lab` test instance only.
.DESCRIPTION
  Operates ONLY on the normal Prism Launcher data directory's `ArcGL Lab` instance
  (%APPDATA%\PrismLauncher\instances\ArcGL Lab). Original instances (including
  `Everything Voxy`) are never modified.

  The script:
    1. Restores `ArcGL Lab\instance.cfg` from the newest pristine backup under
       reports\local\backups\<timestamp>\ (or strips only the ArcGL JVM argument
       if no pristine backup exists).
    2. Removes Fabric diagnostics mod jar(s) from
       `ArcGL Lab\minecraft\mods\arcgl-diagnostics-*.jar`.
    3. Removes the deployed `arcgl.cfg` next to the DLL (restoring a previous
       config if the installer backed one up, and skipping files modified after
       installation).
    4. With -RemoveLab, deletes the `ArcGL Lab` instance directory after strict
       path safety checks; backups are retained.

  Use -DryRun to print what would be done without modifying files.
.PARAMETER DllPath
  Optional path to the built arcgl_gl.dll whose sibling arcgl.cfg should be
  removed even when no install manifest is available.
.PARAMETER RemoveLab
  Also delete the ArcGL Lab instance directory (never original instances).
.PARAMETER DryRun
  Print planned operations without modifying or deleting files.
#>
[CmdletBinding()]
param(
    [string]$DllPath = '',
    [switch]$RemoveLab,
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'scripts\prism_lab_common.ps1')

$ctx = Get-ArcglLabContext
Assert-ArcglLabDirSafe -LabDir $ctx.LabDir -Context $ctx

$labExists = Test-Path -LiteralPath $ctx.LabDir -PathType Container
$backups = @(Get-ArcglLabBackups -Context $ctx)
$pristineBackup = $null
foreach ($b in $backups) {
    if ($b.IsPristine) { $pristineBackup = $b; break }
}

# Pick the deployment manifest with the latest install timestamp for config/jar cleanup.
$deployment = $null
$deploymentBackupDir = $null
foreach ($b in $backups) {
    if ($null -eq $b.Manifest -or $null -eq $b.Manifest.deployed) { continue }
    $installedAt = [string]$b.Manifest.deployed.installedAtUtc
    if ($null -eq $deployment -or [string]::CompareOrdinal($installedAt, [string]$deployment.installedAtUtc) -gt 0) {
        $deployment = $b.Manifest.deployed
        $deploymentBackupDir = $b.Directory
    }
}

Write-Output "ArcGL Lab uninstall"
Write-Output "  Lab instance : $($ctx.LabDir)"

# --- 1. instance.cfg restore -----------------------------------------------------
$cfgPath = $ctx.InstanceCfg
$cfgAction = 'none'
$cfgUpdatedText = $null
if (-not $labExists) {
    Write-Output "  Instance cfg : lab instance directory not found; skipping restore"
} elseif (-not (Test-Path -LiteralPath $cfgPath -PathType Leaf)) {
    Write-Output "  Instance cfg : $cfgPath not found; skipping restore"
} else {
    $currentText = [System.IO.File]::ReadAllText($cfgPath)
    if ($null -ne $pristineBackup) {
        $cfgAction = 'restore'
        Write-Output "  Instance cfg : restore from $($pristineBackup.InstanceCfg)"
    } elseif (Test-InstanceCfgHasArcglArg -Text $currentText) {
        $cfgAction = 'strip'
        $cfgUpdatedText = Update-InstanceCfgText -Text $currentText
        $origOverride = $null
        if ($null -ne $deployment) {
            $manifest = $null
            if ($deploymentBackupDir) {
                $mp = Join-Path $deploymentBackupDir 'manifest.json'
                if (Test-Path -LiteralPath $mp -PathType Leaf) {
                    try { $manifest = [System.IO.File]::ReadAllText($mp) | ConvertFrom-Json } catch { $manifest = $null }
                }
            }
            if ($null -ne $manifest -and $null -ne $manifest.originalOverrideJavaArgs) {
                $origOverride = [string]$manifest.originalOverrideJavaArgs
            }
        }
        if ($null -ne $origOverride) {
            $cfgUpdatedText = Set-InstanceCfgGeneralValue -Text $cfgUpdatedText -Key 'OverrideJavaArgs' -Value $origOverride
        }
        Write-Output "  Instance cfg : strip ArcGL JVM argument from $cfgPath (no pristine backup found)"
    } else {
        Write-Output "  Instance cfg : no ArcGL JVM argument present; leaving $cfgPath unchanged"
    }
}

# --- 2. Mod jars -----------------------------------------------------------------
$modJars = @()
if ($labExists) {
    $modJars = @(Get-ArcglLabModJars -Context $ctx)
}
if ($modJars.Count -gt 0) {
    foreach ($jar in $modJars) { Write-Output "  Mod jar      : remove $($jar.FullName)" }
} else {
    Write-Output "  Mod jar      : none found in $($ctx.ModsDir)"
}

# --- 3. Deployed config next to DLL ----------------------------------------------
$configActions = New-Object System.Collections.Generic.List[string]
$configRemovals = New-Object System.Collections.Generic.List[object]
$handledConfigs = @{}
if ($null -ne $deployment -and $deployment.configPath) {
    $cfgTarget = ''
    try { $cfgTarget = [System.IO.Path]::GetFullPath([string]$deployment.configPath) } catch { $cfgTarget = '' }
    if ($cfgTarget -and (Test-Path -LiteralPath $cfgTarget -PathType Leaf)) {
        $handledConfigs[$cfgTarget.ToLowerInvariant()] = $true
        $prevBackup = ''
        if ($deployment.previousConfigBackup -and $deploymentBackupDir) {
            $prevBackup = Join-Path $deploymentBackupDir ([string]$deployment.previousConfigBackup)
        }
        if ($prevBackup -and (Test-Path -LiteralPath $prevBackup -PathType Leaf)) {
            $configActions.Add("restore previous config $prevBackup -> $cfgTarget")
            $configRemovals.Add([pscustomobject]@{ Kind = 'restore'; Source = $prevBackup; Target = $cfgTarget })
        } else {
            $currentSha = Get-ArcglFileSha256 -Path $cfgTarget
            $expectedSha = [string]$deployment.configSha256
            $createdByInstaller = [bool]$deployment.configDeployedByInstaller
            if ($createdByInstaller -and ($expectedSha -eq '' -or [string]::Equals($currentSha, $expectedSha, [System.StringComparison]::OrdinalIgnoreCase))) {
                $configActions.Add("remove $cfgTarget")
                $configRemovals.Add([pscustomobject]@{ Kind = 'remove'; Target = $cfgTarget })
            } elseif ($createdByInstaller) {
                $configActions.Add("leave modified config $cfgTarget (hash differs from installed config)")
            } else {
                $configActions.Add("leave pre-existing config $cfgTarget (not created by installer)")
            }
        }
    }
}
if ($DllPath) {
    $dllFull = Resolve-ArcglPath -Path $DllPath -BaseDir $ctx.Workspace
    $dllDir = Split-Path -Parent $dllFull
    $explicitCfg = Join-Path $dllDir 'arcgl.cfg'
    if (-not $handledConfigs.ContainsKey($explicitCfg.ToLowerInvariant())) {
        if (Test-Path -LiteralPath $explicitCfg -PathType Leaf) {
            $configActions.Add("remove $explicitCfg (-DllPath)")
            $configRemovals.Add([pscustomobject]@{ Kind = 'remove'; Target = $explicitCfg })
        } else {
            $configActions.Add("no arcgl.cfg at $explicitCfg")
        }
    }
}
if ($configActions.Count -eq 0) {
    Write-Output "  Config       : no deployed arcgl.cfg reference found"
} else {
    foreach ($line in $configActions) { Write-Output "  Config       : $line" }
}

# --- 4. Optional lab removal -----------------------------------------------------
if ($RemoveLab) {
    if ($labExists) {
        Assert-ArcglLabDirSafe -LabDir $ctx.LabDir -Context $ctx
        Write-Output "  Remove lab   : delete $($ctx.LabDir)"
    } else {
        Write-Output "  Remove lab   : $($ctx.LabDir) already absent"
    }
}

if ($DryRun) {
    Write-Output "Dry run: no files were modified or deleted."
    exit 0
}

# --- Apply -----------------------------------------------------------------------
if ($cfgAction -eq 'restore') {
    Copy-Item -LiteralPath $pristineBackup.InstanceCfg -Destination $cfgPath -Force
} elseif ($cfgAction -eq 'strip') {
    Write-ArcglTextFile -Path $cfgPath -Text $cfgUpdatedText
}
foreach ($jar in $modJars) {
    Remove-Item -LiteralPath $jar.FullName -Force
}
foreach ($op in $configRemovals) {
    if ($op.Kind -eq 'restore') {
        Copy-Item -LiteralPath $op.Source -Destination $op.Target -Force
    } else {
        Remove-Item -LiteralPath $op.Target -Force
    }
}
if ($RemoveLab -and $labExists) {
    Assert-ArcglLabDirSafe -LabDir $ctx.LabDir -Context $ctx
    $expected = [System.IO.Path]::GetFullPath($ctx.LabDir).TrimEnd('\')
    $full = [System.IO.Path]::GetFullPath($ctx.LabDir).TrimEnd('\')
    if (-not [string]::Equals($expected, $full, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to delete unexpected path: $full"
    }
    if (-not $full.StartsWith($ctx.InstancesDir.TrimEnd('\') + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to delete path outside Prism instances directory: $full"
    }
    Remove-Item -LiteralPath $full -Recurse -Force
    Write-Output "Removed lab instance directory: $full"
}

Write-Output "Uninstall complete. Original Prism instances (including 'Everything Voxy') were not touched."
