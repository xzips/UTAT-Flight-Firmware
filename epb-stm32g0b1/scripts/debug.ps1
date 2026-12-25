$ErrorActionPreference = "Stop"
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$elf    = Join-Path $board "build/firmware.elf"
$ocdCfg = Join-Path $board "openocd/epb.cfg"
if (-not (Test-Path $elf)) { Write-Error "Run scripts/build.ps1 first." }
$openocd = (Get-Command openocd -ErrorAction SilentlyContinue).Source
$gdb     = (Get-Command arm-none-eabi-gdb -ErrorAction SilentlyContinue).Source
if (-not $openocd) { Write-Error "openocd not in PATH." }
if (-not $gdb)     { Write-Error "arm-none-eabi-gdb not in PATH." }
$ocdJob = Start-Process -FilePath $openocd `
    -ArgumentList @("-f", "`"$ocdCfg`"") `
    -PassThru -WindowStyle Hidden `
    -RedirectStandardOutput "$board\build\openocd.out" `
    -RedirectStandardError  "$board\build\openocd.err"
Start-Sleep -Milliseconds 800
try {
    & $gdb $elf `
        -ex "target remote :3333" `
        -ex "monitor reset halt" `
        -ex "load" `
        -ex "monitor reset init"
} finally {
    if (-not $ocdJob.HasExited) { try { Stop-Process -Id $ocdJob.Id -Force -ErrorAction SilentlyContinue } catch {} }
}
