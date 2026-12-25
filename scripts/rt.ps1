# Gigafloss FAS top-level firmware harness
#
# Detects connected ST-Link probes, classifies each by chip family
# (H7 = FMC, G0 = EPB/IMC/RAB), and routes operations to the right probe.
#
# Usage:
#   .\scripts\rt.ps1 detect
#   .\scripts\rt.ps1 build <fmc|epb|pmb|imc|rab>
#   .\scripts\rt.ps1 flash <fmc|epb|pmb|imc|rab>
#   .\scripts\rt.ps1 debug <fmc|epb|pmb|imc|rab>
#   .\scripts\rt.ps1 probe <fmc|epb>             (runs the live CAN/ADS probe)
#
# Multi-probe rules:
#   - "flash fmc"  picks the ST-Link whose attached chip is an H7. If
#                  multiple H7s are attached, errors out (we only have one
#                  FMC).
#   - "flash epb"  (or imc/rab) picks the ST-Link whose attached chip is a
#                  G0. If multiple G0s are attached, errors out and asks
#                  you to set $env:RT_PROBE_SERIAL to disambiguate. (G0
#                  boards are indistinguishable from chip IDCODE alone.)
[CmdletBinding()]
param(
    [Parameter(Mandatory, Position=0)]
    [ValidateSet('detect','build','flash','debug','probe')]
    [string]$Cmd,

    [Parameter(Position=1)]
    [ValidateSet('fmc','epb','imc','rab','pmb')]
    [string]$Board
)

$ErrorActionPreference = 'Stop'

# Refresh PATH from the registry (VS Code terminals miss new installs).
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")

$RepoRoot = Split-Path -Parent $PSScriptRoot

# board name to metadata
$BoardMap = [ordered]@{
    'fmc' = @{
        Dir       = 'fmc-stm32h742'
        Family    = 'H7'
        OcdTarget = 'target/stm32h7x.cfg'
        ProbeName = 'probe-live.ps1'
    }
    'epb' = @{
        Dir       = 'epb-stm32g0b1'
        Family    = 'G0'
        OcdTarget = 'target/stm32g0x.cfg'
        ProbeName = 'probe-canlink.ps1'
    }
    'imc' = @{
        Dir       = 'imc-stm32g0b1'
        Family    = 'G0'
        OcdTarget = 'target/stm32g0x.cfg'
        ProbeName = $null
    }
    'rab' = @{
        Dir       = 'rab-stm32g0b1'
        Family    = 'G0'
        OcdTarget = 'target/stm32g0x.cfg'
        ProbeName = $null
    }
    'pmb' = @{
        Dir       = 'pmb-stm32g0b1'
        Family    = 'G0'
        OcdTarget = 'target/stm32g0x.cfg'
        ProbeName = $null
    }
}

# helpers
function Get-StlinkSerials {
    # Match only the USB *composite-device parent* of an ST-Link probe.
    # PnpDevice gives us many entries per probe (child class drivers, COM
    # ports, etc.). The parent is the one with Class='USB' and an InstanceId
    # of the form  USB\VID_0483&PID_NNNN\<serial>  with no MI_xx subkey.
    #
    # We only treat probes with Status='OK' as connected. 'Unknown' here
    # usually means the probe has been previously seen but isn't currently
    # enumerated (no target attached, USB cable unplugged, etc.).
    $stlinkPidRegex = "VID_0483&PID_(374[48ABEF]|375[2345])"
    Get-PnpDevice -Class USB -ErrorAction SilentlyContinue |
        Where-Object {
            $_.Status     -eq 'OK'                  `
            -and $_.HardwareID -match $stlinkPidRegex   `
            -and $_.InstanceId -match '^USB\\VID_[0-9A-Fa-f]+&PID_[0-9A-Fa-f]+\\[0-9A-Za-z]+$'
        } |
        ForEach-Object {
            ($_.InstanceId -split '\\')[-1]
        } |
        Select-Object -Unique
}

function Test-ProbeChipFamily {
    # Returns 'H7', 'G0', or $null based on the SWD DP IDCODE that the chip
    # reports during init. Distinct per family:
    #   STM32H7 DPIDR = 0x6ba02477  (Cortex-M7 with single AP)
    #   STM32G0 DPIDR = 0x0bc11477  (Cortex-M0+)
    # Note: "init" alone can succeed against the wrong target cfg (the SWD
    # handshake completes before chip-specific checks), so just looking at
    # exit code isn't enough; we need to inspect the DPIDR line.
    param([Parameter(Mandatory)][string]$Serial)

    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        # Use the H7 cfg for the probe: DPIDR is printed during init
        # regardless of whether examination of the rest of the chip succeeds.
        $out = & openocd `
            -c "adapter serial $Serial" `
            -f "interface/stlink.cfg" `
            -f "target/stm32h7x.cfg" `
            -c "init" -c "exit" 2>&1 | Out-String

        if ($out -match '0x6ba02477') { return 'H7' }
        if ($out -match '0x0bc11477') { return 'G0' }
        return $null
    } finally {
        $ErrorActionPreference = $prev
    }
}

function Discover-Probes {
    $serials = Get-StlinkSerials
    $probes  = @()
    foreach ($s in $serials) {
        Write-Host "  classifying probe $s ..." -ForegroundColor DarkGray
        $fam = Test-ProbeChipFamily -Serial $s
        $probes += [pscustomobject]@{
            Serial = $s
            Family = if ($fam) { $fam } else { 'unknown' }
        }
    }
    return ,$probes
}

function Resolve-SerialForBoard {
    param([string]$BoardKey)
    $expected = $BoardMap[$BoardKey].Family

    if ($env:RT_PROBE_SERIAL) {
        Write-Host "Using explicit serial: $($env:RT_PROBE_SERIAL)" -ForegroundColor Cyan
        return $env:RT_PROBE_SERIAL
    }

    $probes = Discover-Probes
    $matching = @($probes | Where-Object { $_.Family -eq $expected })
    if ($matching.Count -eq 0) {
        throw "No connected ST-Link is talking to an $expected chip. Plug in the $BoardKey board's ST-Link."
    }
    if ($matching.Count -gt 1) {
        if ($expected -eq 'H7') {
            throw "More than one H7 is connected (you should only have one FMC). Set `$env:RT_PROBE_SERIAL to pick one of:`n$($matching.Serial -join "`n")"
        }
        throw @"
More than one G0 is connected, chip IDCODE can't distinguish EPB / IMC / RAB.
Set `$env:RT_PROBE_SERIAL to the desired probe's serial. Candidates:
$($matching.Serial -join "`n")
"@
    }
    return $matching[0].Serial
}

function Invoke-Openocd {
    # Run openocd against a specific serial + target cfg.
    param(
        [Parameter(Mandatory)][string]$Serial,
        [Parameter(Mandatory)][string]$OcdTargetCfg,
        [Parameter(Mandatory)][string[]]$ExtraCommands
    )
    $args = @(
        '-c', "adapter serial $Serial",
        '-f', 'interface/stlink.cfg',
        '-f', $OcdTargetCfg
    )
    foreach ($c in $ExtraCommands) { $args += '-c'; $args += $c }
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & openocd @args 2>&1
    } finally {
        $ErrorActionPreference = $prev
    }
}

# commands
function Cmd-Detect {
    Write-Host "Enumerating ST-Link probes..." -ForegroundColor Cyan
    $probes = Discover-Probes
    if ($probes.Count -eq 0) {
        Write-Host "No ST-Link probes detected." -ForegroundColor Yellow
        return
    }
    $probes | ForEach-Object {
        $likely = switch ($_.Family) {
            'H7'    { 'FMC' }
            'G0'    { 'EPB / PMB / IMC / RAB' }
            default { '?' }
        }
        [pscustomobject]@{
            Serial      = $_.Serial
            Family      = $_.Family
            'Likely board' = $likely
        }
    } | Format-Table -AutoSize | Out-Host
}

function Cmd-Build {
    if (-not $Board) { throw "rt.ps1 build requires <board>" }
    $boardDir = Join-Path $RepoRoot $BoardMap[$Board].Dir
    Write-Host "Building $Board firmware (Docker)..." -ForegroundColor Cyan
    bash (Join-Path $boardDir 'scripts/build.sh')
    if ($LASTEXITCODE -ne 0) { throw "Build failed for $Board" }
}

function Cmd-Flash {
    if (-not $Board) { throw "rt.ps1 flash requires <board>" }
    $boardDir = Join-Path $RepoRoot $BoardMap[$Board].Dir
    $elf      = (Join-Path $boardDir 'build/firmware.elf') -replace '\\','/'
    if (-not (Test-Path $elf)) {
        Write-Host "ELF missing. Running build first..." -ForegroundColor Yellow
        Cmd-Build
    }
    $serial = Resolve-SerialForBoard $Board
    Write-Host "Flashing $Board onto probe $serial..." -ForegroundColor Cyan
    Invoke-Openocd -Serial $serial -OcdTargetCfg $BoardMap[$Board].OcdTarget `
        -ExtraCommands @(
            "program `"$elf`" verify reset exit"
        ) | Out-String | Write-Host
}

function Cmd-Debug {
    if (-not $Board) { throw "rt.ps1 debug requires <board>" }
    $boardDir = Join-Path $RepoRoot $BoardMap[$Board].Dir
    $elf      = Join-Path $boardDir 'build/firmware.elf'
    if (-not (Test-Path $elf)) { throw "Run build first." }
    $serial = Resolve-SerialForBoard $Board

    $ocdJob = Start-Process -FilePath 'openocd' `
        -ArgumentList @(
            '-c', "adapter serial $serial",
            '-f', 'interface/stlink.cfg',
            '-f', $BoardMap[$Board].OcdTarget
        ) -PassThru -WindowStyle Hidden `
          -RedirectStandardOutput (Join-Path $boardDir 'build/openocd.out') `
          -RedirectStandardError  (Join-Path $boardDir 'build/openocd.err')
    Start-Sleep -Milliseconds 800
    try {
        & arm-none-eabi-gdb $elf `
            -ex "target remote :3333" `
            -ex "monitor reset halt" `
            -ex "load" `
            -ex "monitor reset init"
    } finally {
        if (-not $ocdJob.HasExited) {
            try { Stop-Process -Id $ocdJob.Id -Force -ErrorAction SilentlyContinue } catch {}
        }
    }
}

function Cmd-Probe {
    if (-not $Board) { throw "rt.ps1 probe requires <board>" }
    $info = $BoardMap[$Board]
    if (-not $info.ProbeName) { throw "No SWD probe script defined for $Board yet." }
    $serial = Resolve-SerialForBoard $Board
    $env:RT_PROBE_SERIAL = $serial
    $boardDir = Join-Path $RepoRoot $info.Dir
    & (Join-Path $boardDir "scripts/$($info.ProbeName)")
    Remove-Item env:RT_PROBE_SERIAL -ErrorAction SilentlyContinue
}

# dispatch
switch ($Cmd) {
    'detect' { Cmd-Detect }
    'build'  { Cmd-Build }
    'flash'  { Cmd-Flash }
    'debug'  { Cmd-Debug }
    'probe'  { Cmd-Probe }
}
