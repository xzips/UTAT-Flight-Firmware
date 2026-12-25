# Verify EPB to/from FMC CAN communication by reading the EPB's FDCAN1 registers
# and message RAM via SWD.
#
# STM32G0B1 addresses:
#   FDCAN1     = 0x40006400
#     CCCR    +0x18      INIT bit must be 0 (peripheral running)
#     ECR     +0x40      TEC[7:0] - transmit-error counter
#     PSR     +0x44      LEC[2:0] last error, ACT[4:3], BO bit 7
#     RXF0S   +0x90      F0FL[6:0]  = RX FIFO 0 fill level
#     TXFQS   +0xC4      put/get indexes + free slots
#   SRAMCAN   = 0x4000B400  RX FIFO 0 elements live here
#                            (layout: 2-word header + 0..2 data words per element)
#   GPIOA    = 0x50000000  IDR=+0x10 (PA11=RX, PA12=TX)
#   GPIOB    = 0x50000400  IDR=+0x10 (PB6=DEBUG_LED maybe)
#
# What proves FMC-to-EPB comms:
#   - EPB PSR.LEC = 0 and ACT not syncing means bus healthy, EPB transmitting
#   - EPB ECR.TEC small/0 (under 8) means FMC is ACKing EPB TXs
#   - EPB RXF0S.F0FL > 0 means FMC's heartbeats are landing in EPB's RX FIFO
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$ErrorActionPreference = "Continue"
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/epb.cfg") -replace '\\', '/'

$preArgs = @()
if ($env:RT_PROBE_SERIAL) { $preArgs += @('-c', "adapter serial $($env:RT_PROBE_SERIAL)") }
& openocd @preArgs -f $ocdCfg `
    -c "init" `
    -c "reset run" `
    -c "sleep 2500" `
    -c "halt" `
    -c "echo {== FDCAN1 CCCR (INIT bit 0 should be 0) ==}" `
    -c "mdw 0x40006418 1" `
    -c "echo {== FDCAN1 PSR (LEC ACT EP EW BO) ==}" `
    -c "mdw 0x40006444 1" `
    -c "echo {== FDCAN1 ECR (TEC byte 0 should be small / 0) ==}" `
    -c "mdw 0x40006440 1" `
    -c "echo {== FDCAN1 TXFQS (free level top byte; put/get below) ==}" `
    -c "mdw 0x400064C4 1" `
    -c "echo {== FDCAN1 RXF0S (F0FL bits 6:0 = pending RX frames) ==}" `
    -c "mdw 0x40006490 1" `
    -c "echo {== SRAMCAN RX FIFO 0 first 32 words (frame headers + data) ==}" `
    -c "mdw 0x4000B400 32" `
    -c "echo {== GPIOA IDR (PA11 RX bit11, PA12 TX bit12) ==}" `
    -c "mdw 0x50000010 1" `
    -c "echo {== GPIOA MODER (PA11/PA12 should be 10=AF) ==}" `
    -c "mdw 0x50000000 1" `
    -c "echo {== GPIOA AFR1 (PA11/PA12 AF nibbles, bits 19:16 and 15:12 should be 3) ==}" `
    -c "mdw 0x50000024 1" `
    -c "resume" `
    -c "exit"
