# FMC debug session (host-side OpenOCD + arm-none-eabi-gdb)
# Starts OpenOCD as a GDB server, then launches gdb connected to it and
# loads the ELF.  Closing gdb tears down the OpenOCD process.
$ErrorActionPreference = "Stop"

$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$elf    = Join-Path $board "build/firmware.elf"
$ocdCfg = Join-Path $board "openocd/fmc.cfg"

if (-not (Test-Path $elf)) { Write-Error "Run scripts/build.ps1 first." }

$openocd = (Get-Command openocd -ErrorAction SilentlyContinue).Source
$gdb     = (Get-Command arm-none-eabi-gdb -ErrorAction SilentlyContinue).Source
if (-not $openocd) { Write-Error "openocd not in PATH." }
if (-not $gdb)     { Write-Error "arm-none-eabi-gdb not in PATH." }

$cfgTcl = $ocdCfg -replace '\\', '/'

# Start OpenOCD in background
$ocdJob = Start-Process -FilePath $openocd `
    -ArgumentList @("-f", $cfgTcl) `
    -PassThru -WindowStyle Hidden `
    -RedirectStandardOutput "$board\build\openocd.out" `
    -RedirectStandardError  "$board\build\openocd.err"

# Give the GDB server a moment to come up
Start-Sleep -Milliseconds 800

try {
    & $gdb $elf `
        -ex "target remote :3333" `
        -ex "monitor reset halt" `
        -ex "load" `
        -ex "monitor reset init"
}
finally {
    if (-not $ocdJob.HasExited) {
        try { Stop-Process -Id $ocdJob.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
}
