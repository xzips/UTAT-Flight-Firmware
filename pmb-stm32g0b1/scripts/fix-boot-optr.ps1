# Force the PMB STM32G0B1 to boot from main flash regardless of the BOOT0 pin.
#
# Same issue/fix as the EPB: BOOT0 (PB9, pin 1) is not connected on the PCB and
# floats high, and the factory default FLASH_OPTR.nBOOT_SEL = 1 makes the chip
# pick its boot source from that floating pin to it lands in the system
# bootloader instead of our application flash.
#
# This clears FLASH_OPTR.nBOOT_SEL (bit 23, mask 0x00800000) so the chip uses
# the nBOOT0 option bit (bit 26 = 1 by default = boot main flash). Persistent,
# one-time, and reversible (set bit 23 back to 1 to restore pin-controlled boot).
#
# NOTE: `option_load` triggers OBL_LAUNCH, which reloads the option bytes and
# FORCES A CHIP RESET. After that reset the PMB boots our firmware, which
# enables the 8V4 then 24V converters ~60 ms later. Only run this when you are
# ready for the rails to come up.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/pmb.cfg") -replace '\\', '/'

& openocd -f $ocdCfg `
    -c "init" `
    -c "halt" `
    -c "echo {Before (nBOOT_SEL = bit23 set):}" -c "mdw 0x40022020 1" `
    -c "stm32l4x option_write 0 0x20 0xFF5FFEAA 0x00800000" `
    -c "stm32l4x option_load 0" `
    -c "sleep 100" `
    -c "halt" `
    -c "echo {After (bit23 cleared to ...5F...):}" -c "mdw 0x40022020 1" `
    -c "exit"
