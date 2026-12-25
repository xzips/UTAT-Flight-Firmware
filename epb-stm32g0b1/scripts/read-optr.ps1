# Read STM32G0B1 FLASH_OPTR (option-byte mirror) to see current boot config.
# OPTR @ 0x40022020:
#   bit 23 = nBOOT_SEL  (0 = use nBOOT0 option bit; 1 = use BOOT0 pin)
#   bit 25 = nBOOT0      (when nBOOT_SEL=0: 1 = main flash, 0 = bootloader)
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/epb.cfg") -replace '\\', '/'

& openocd -f $ocdCfg `
    -c "init" `
    -c "halt" `
    -c "echo {FLASH_OPTR (bit 23 nBOOT_SEL, bit 25 nBOOT0):}" `
    -c "mdw 0x40022020 1" `
    -c "exit"
