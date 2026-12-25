# FMC flash (host-side OpenOCD)
# Flashes build/firmware.elf onto the FMC via an ST-Link connected to this PC.
# Build is done in Docker; this step talks to USB directly so it runs on host.
#
# Bootstrap: scripts/install-host-tools.ps1  (one-time)
$ErrorActionPreference = "Stop"

$here    = Split-Path -Parent $MyInvocation.MyCommand.Path
$board   = Split-Path -Parent $here
$elf     = Join-Path $board "build/firmware.elf"
$ocdCfg  = Join-Path $board "openocd/fmc.cfg"

if (-not (Test-Path $elf)) {
    Write-Error "ELF not found at $elf. Run scripts/build.ps1 first."
}

$openocd = (Get-Command openocd -ErrorAction SilentlyContinue).Source
if (-not $openocd) {
    Write-Error "openocd not in PATH. Run scripts/install-host-tools.ps1."
}

# OpenOCD's command parser is TCL: backslashes in a quoted path become
# escape sequences (\a, \f, \b, \U all eat characters). Pass forward slashes.
$elfTcl = $elf -replace '\\', '/'
$cfgTcl = $ocdCfg -replace '\\', '/'

Push-Location $board
try {
    & $openocd -f $cfgTcl -c "program `"$elfTcl`" verify reset exit"
} finally {
    Pop-Location
}
