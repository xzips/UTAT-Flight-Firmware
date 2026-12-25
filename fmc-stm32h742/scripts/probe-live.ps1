# Multi-sample live probe for FDCAN2 (PB12/PB13).
# Reads PC + GPIOB IDR + PD13 ODR + FDCAN2 PSR/ECR/TXFQS at three 1-second
# intervals so we can see whether TX is succeeding, accumulating, or erroring.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
# OpenOCD writes info banner to stderr; don't let PS treat that as fatal.
$ErrorActionPreference = "Continue"

$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/fmc.cfg") -replace '\\', '/'

# STM32H7 base addresses:
#   FDCAN2 = 0x4000A400  (ECR=+0x40, PSR=+0x44, TXFQS=+0xC4)
#   GPIOB  = 0x58020400
#   GPIOD  = 0x58020C00  (ODR=+0x14)
$preArgs = @()
if ($env:RT_PROBE_SERIAL) { $preArgs += @('-c', "adapter serial $($env:RT_PROBE_SERIAL)") }
& openocd @preArgs -f $ocdCfg `
    -c "init" `
    -c "reset run" `
    -c "echo {SAMPLE_1_t=1.2s}" `
    -c "sleep 1200" `
    -c "halt" `
    -c "echo {PC GPIOB_IDR PD13 PSR ECR TXFQS}" `
    -c "reg pc" `
    -c "mdw 0x58020410 1" `
    -c "mdw 0x58020c14 1" `
    -c "mdw 0x4000A444 1" `
    -c "mdw 0x4000A440 1" `
    -c "mdw 0x4000A4C4 1" `
    -c "resume" `
    -c "echo {SAMPLE_2_t=2.2s}" `
    -c "sleep 1000" `
    -c "halt" `
    -c "reg pc" `
    -c "mdw 0x58020410 1" `
    -c "mdw 0x58020c14 1" `
    -c "mdw 0x4000A444 1" `
    -c "mdw 0x4000A440 1" `
    -c "mdw 0x4000A4C4 1" `
    -c "resume" `
    -c "echo {SAMPLE_3_t=3.2s}" `
    -c "sleep 1000" `
    -c "halt" `
    -c "reg pc" `
    -c "mdw 0x58020410 1" `
    -c "mdw 0x58020c14 1" `
    -c "mdw 0x4000A444 1" `
    -c "mdw 0x4000A440 1" `
    -c "mdw 0x4000A4C4 1" `
    -c "resume" `
    -c "exit"
