# Inspect ADS131 SPI / GPIO state on the EPB.
#
# G0B1 register bases:
#   GPIOB = 0x50000400  (MODER +0x00, OTYPER +0x04, IDR +0x10, AFR[0] +0x20)
#   SPI1  = 0x40013000  (CR1 +0x00, CR2 +0x04, SR +0x08)
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$ErrorActionPreference = "Continue"
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/epb.cfg") -replace '\\','/'
$preArgs = @()
if ($env:RT_PROBE_SERIAL) { $preArgs += @('-c', "adapter serial $($env:RT_PROBE_SERIAL)") }

& openocd @preArgs -f $ocdCfg `
    -c "init" `
    -c "halt" `
    -c "echo {GPIOB MODER (expected 0x77FD1ABF: PB3/4/5=AF, PB6=out, PB7=in, PB8=out, PB13/15=out):}" `
    -c "mdw 0x50000400 1" `
    -c "echo {GPIOB AFR[0] (expected 0x00 nibble for PB3-PB7=AF0):}" `
    -c "mdw 0x50000420 1" `
    -c "echo {GPIOB IDR (bit 7 = DRDY, bit 8 = RST, bit 6 = CS):}" `
    -c "mdw 0x50000410 1" `
    -c "echo {GPIOB ODR (bit 6 = CS state, bit 8 = RST state):}" `
    -c "mdw 0x50000414 1" `
    -c "echo {SPI1 CR1 (bit 6 SPE, bit 2 MSTR, bit 0 CPHA, bit 1 CPOL, bits 5:3 BR):}" `
    -c "mdw 0x40013000 1" `
    -c "echo {SPI1 CR2:}" `
    -c "mdw 0x40013004 1" `
    -c "echo {SPI1 SR (bit 0 RXNE, bit 1 TXE, bit 7 BSY):}" `
    -c "mdw 0x40013008 1" `
    -c "echo {RCC APBENR2 (bit 12 = SPI1EN):}" `
    -c "mdw 0x4002103C 1" `
    -c "resume" `
    -c "exit"
