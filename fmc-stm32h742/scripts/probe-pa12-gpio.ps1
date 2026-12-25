# Force PA12 to a plain GPIO push-pull output and drive it LOW/HIGH.
# Bypasses FDCAN entirely. If PA12 still won't go low here, the H7 pin or
# the trace to U1 pin 1 is physically broken; otherwise the H7 can drive it
# and the issue is FDCAN config or the transceiver.
#
# Default: drive low. Pass "high" as arg to drive high instead.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")

$drive = if ($args.Count -gt 0) { $args[0] } else { "low" }
# We'll set GPIOA->BSRR: bit 12 to set high, bit 28 to set low (BSRR upper half = reset)
$bsrrWord = if ($drive -eq "high") { 0x00001000 } else { 0x10000000 }

$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/fmc.cfg") -replace '\\', '/'

# GPIOA  base 0x58020000:  MODER=+0x00 OTYPER=+0x04 PUPDR=+0x0C ODR=+0x14 BSRR=+0x18 AFR1=+0x24
# Current MODER = 0xAABFFFFF (PA12 bits 25:24 = 10 = AF). We need 01 = output.
# So replace bits 25:24 from 10 to 01: AND with NOT(0x0030_0000 shifted),
# but easier: new MODER = (current & ~0x03000000) | 0x01000000 = 0xA9BFFFFF
& openocd -f $ocdCfg `
    -c "init" `
    -c "halt" `
    -c "echo {Forcing PA12 to GPIO output, drive: $drive}" `
    -c "mww 0x58020024 0x00090000" `
    -c "mww 0x58020000 0xa9bfffff" `
    -c "mww 0x58020018 $bsrrWord" `
    -c "sleep 50" `
    -c "echo {GPIOA MODER  (PA12 bits 25:24 = 01 = output):}" `
    -c "mdw 0x58020000 1" `
    -c "echo {GPIOA OTYPER (bit 12 = 0 = push-pull):}" `
    -c "mdw 0x58020004 1" `
    -c "echo {GPIOA ODR    (bit 12 reflects drive level):}" `
    -c "mdw 0x58020014 1" `
    -c "echo {GPIOA IDR    (bit 12 = actual pin reading):}" `
    -c "mdw 0x58020010 1" `
    -c "exit"
