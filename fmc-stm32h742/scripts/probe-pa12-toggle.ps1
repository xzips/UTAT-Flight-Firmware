# Sample PA12 IDR many times while the toggle-test firmware is running.
# Expect to see bit 12 flip between 0 and 1 across samples.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/fmc.cfg") -replace '\\', '/'

& openocd -f $ocdCfg `
    -c "init" `
    -c "reset run" `
    -c "sleep 100" `
    -c "halt" `
    -c "echo {-- 8 samples of PA12 (GPIOA IDR bit 12) --}" `
    -c "echo {MODER (PA12 25:24 should be 01=output):}" -c "mdw 0x58020000 1" `
    -c "echo {ODR   (bit 12 reflects drive):}"            -c "mdw 0x58020014 1" `
    -c "echo {IDR samples (bit 12 should flip):}" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" -c "sleep 1" -c "halt" -c "mdw 0x58020010 1" `
    -c "resume" `
    -c "exit"
