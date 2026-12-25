$ErrorActionPreference = "Stop"
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$elf    = Join-Path $board "build/firmware.elf"
$ocdCfg = Join-Path $board "openocd/imc.cfg"
if (-not (Test-Path $elf)) { Write-Error "Run scripts/build.ps1 first." }
$openocd = (Get-Command openocd -ErrorAction SilentlyContinue).Source
if (-not $openocd) { Write-Error "openocd not in PATH. Run ../fmc-stm32h742/scripts/install-host-tools.ps1." }
Push-Location $board; try { & $openocd -f $ocdCfg -c "program `"$elf`" verify reset exit" } finally { Pop-Location }
