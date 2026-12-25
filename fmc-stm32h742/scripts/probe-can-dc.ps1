# Force FDCAN1 TXD line to a continuous DC state (dominant or recessive)
# so you can multimeter / scope every node in the chain:
#
#       PA12 (IC1 pin 52) drives U1.1 (MCP2562FD TXD) drives U1.7 CANH / U1.6 CANL
#
#  In DOMINANT mode (default below), the expected DC levels on a healthy
#  board are:
#       PA12             ≈ 0 V        (peripheral driving low)
#       U1.1 (TXD)       ≈ 0 V        (same wire as PA12)
#       U1.7 (CANH)      ≈ 3.5 V      (transceiver driving high half of pair)
#       U1.6 (CANL)      ≈ 1.5 V      (transceiver driving low half of pair)
#       CANH - CANL diff ≈ +2.0 V     (dominant)
#
#  In RECESSIVE mode:  CANH and CANL both float to ~2.5 V, diff ≈ 0 V.
#
#  How to read this:
#     - If PA12 stays HIGH (≈3.3 V) in DOMINANT mode, the FDCAN TEST writes
#       didn't take effect (or the chip is busted).
#     - If PA12 = 0 V but CANH/CANL show no diff in DOMINANT mode, the
#       MCP2562FD is in standby (STBY not actually low), or not powered.
#     - If everything looks right but the firmware still goes BUS_OFF,
#       it's only the lack-of-ACK + missing 2nd terminator.
#
#  Sets bits in FDCAN_TEST: TX[6:5] = 10 = "drive dominant".
#  Restore by resetting the target or rebuilding TEST=0.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")

$mode = if ($args.Count -gt 0) { $args[0] } else { "dominant" }
# TX field encoding: 01 = sample-point monitor, 10 = drive dominant, 11 = drive recessive
$txField = switch ($mode) {
    "dominant"  { 0x2 }
    "recessive" { 0x3 }
    default     { Write-Error "Usage: probe-can-dc.ps1 [dominant|recessive]"; exit 1 }
}
$testReg = $txField -shl 5   # bits 6:5

$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/fmc.cfg") -replace '\\', '/'

# FDCAN1 base 0x4000A000:  CCCR=+0x18, TEST=+0x14
# CCCR layout: bit0=INIT, bit1=CCE, bit7=TEST, bit12=PXHD
# Correct sequence: must have CCCR.TEST=1 + CCE=1 + INIT=1 BEFORE writing TEST.
$ccrInit  = 0x1083    # INIT + CCE + TEST + PXHD
$ccrRun   = 0x1080    # TEST + PXHD (out of init)
& openocd -f $ocdCfg `
    -c "init" `
    -c "halt" `
    -c "echo {Forcing TXD: $mode}" `
    -c "mww 0x4000A018 $ccrInit" `
    -c "mww 0x4000A014 $testReg" `
    -c "mww 0x4000A018 $ccrRun" `
    -c "sleep 50" `
    -c "echo {CCCR :}" -c "mdw 0x4000A018 1" `
    -c "echo {TEST :}" -c "mdw 0x4000A014 1" `
    -c "echo {GPIOA IDR  (bit 12 PA12 should be 0=dom 1=rec):}" `
    -c "mdw 0x58020010 1" `
    -c "echo {GPIOA MODER (PA12 bits 25:24 should be 10=AF):}" `
    -c "mdw 0x58020000 1" `
    -c "echo {GPIOA AFR1 (PA12 bits 19:16 should be 9=FDCAN1):}" `
    -c "mdw 0x58020024 1" `
    -c "exit"
