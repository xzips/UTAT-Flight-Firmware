# Read TIM1 CNT several times in quick succession to confirm it's
# actually counting. Also dumps GPIOA OTYPER/OSPEEDR for PA8/PA10.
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
    -c "echo {RUNNING - CNT samples without halting:}" `
    -c "mdw 0x40012C24 1" `
    -c "mdw 0x40012C24 1" `
    -c "mdw 0x40012C24 1" `
    -c "mdw 0x40012C24 1" `
    -c "mdw 0x40012C24 1" `
    -c "halt" `
    -c "echo {GPIOA OTYPER (PA8 bit 8, PA10 bit 10 should be 0 = push-pull):}" `
    -c "mdw 0x50000004 1" `
    -c "echo {GPIOA OSPEEDR (PA8 bits 17:16, PA10 bits 21:20):}" `
    -c "mdw 0x50000008 1" `
    -c "echo {GPIOA PUPDR (PA8 bits 17:16, PA10 bits 21:20):}" `
    -c "mdw 0x5000000C 1" `
    -c "echo {GPIOA IDR (bit 8 PA8 state, bit 10 PA10 state):}" `
    -c "mdw 0x50000010 1" `
    -c "echo {TIM1 SR (bits show UIF, CC events):}" -c "mdw 0x40012C10 1" `
    -c "echo {TIM1 RCR repetition counter:}" -c "mdw 0x40012C30 1" `
    -c "resume" `
    -c "exit"
