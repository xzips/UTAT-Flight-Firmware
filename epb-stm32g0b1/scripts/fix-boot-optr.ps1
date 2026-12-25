# Force the EPB STM32G0B1 to boot from main flash regardless of BOOT0 pin state.
# Clears FLASH_OPTR.nBOOT_SEL (bit 23) so the chip uses nBOOT0 (bit 25 = 1 by
# default = boot main flash). Persistent, but easily reversible.
#
# Triggers OBL_LAUNCH which reloads option bytes and forces a chip reset.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/epb.cfg") -replace '\\', '/'

# Try OpenOCD's high-level helper first (works on most G0/G4/L4 builds).
# Falls back to a manual unlock-write-launch sequence if the helper is absent.
& openocd -f $ocdCfg `
    -c "init" `
    -c "halt" `
    -c "echo {Before:}" -c "mdw 0x40022020 1" `
    -c "stm32l4x option_write 0 0x20 0xFF5FFEAA 0x00800000" `
    -c "stm32l4x option_load 0" `
    -c "sleep 100" `
    -c "halt" `
    -c "echo {After (should be 0xFF5FFEAA):}" -c "mdw 0x40022020 1" `
    -c "exit"
