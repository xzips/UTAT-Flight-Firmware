# Inspect TIM1 + GPIOA state on the EPB so we can tell whether the
# servo channels are actually being driven.
#
# TIM1 base = 0x40012C00:
#   CR1   +0x00   bit 0 = CEN (counter enable)
#   SR    +0x10
#   CCMR1 +0x18   OC1M[6:4] should be 0b110 for PWM mode 1
#   CCMR2 +0x1C   OC3M[6:4] same
#   CCER  +0x20   CC1E bit 0, CC3E bit 8
#   CNT   +0x24
#   PSC   +0x28   should be 7 (8 MHz / 8 = 1 MHz tick)
#   ARR   +0x2C   should be 19999 (20 ms = 50 Hz)
#   CCR2  +0x38   pulse for channel 2 (CH 0 / PWM_1 / PA9)
#   CCR3  +0x3C   pulse for channel 3 (CH 1 / PWM_2 / PA10)
#   BDTR  +0x44   bit 15 = MOE (Master Output Enable) MUST be 1
#
# GPIOA base = 0x50000000:
#   MODER +0x00   PA9 bits 19:18, PA10 bits 21:20 , should be 10 (AF)
#   AFR0  +0x20
#   AFR1  +0x24   PA9 bits 7:4 = 2, PA10 bits 11:8 = 2 (= TIM1)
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
    -c "echo {TIM1 CR1 (bit 0 = CEN counter enable):}" -c "mdw 0x40012C00 1" `
    -c "echo {TIM1 BDTR (bit 15 = MOE main output enable):}" -c "mdw 0x40012C44 1" `
    -c "echo {TIM1 CCER (bit 0 = CC1E, bit 8 = CC3E):}" -c "mdw 0x40012C20 1" `
    -c "echo {TIM1 CCMR1 (OC2M bits 14:12 should be 0b110 = PWM mode 1 for PWM_1/CH2):}" -c "mdw 0x40012C18 1" `
    -c "echo {TIM1 CCMR2 (OC3M bits 6:4 should be 0b110 for PWM_2/CH3):}" -c "mdw 0x40012C1C 1" `
    -c "echo {TIM1 PSC (should be 15 = 0x0F at 16 MHz):}" -c "mdw 0x40012C28 1" `
    -c "echo {TIM1 ARR (should be 19999 = 0x4E1F):}" -c "mdw 0x40012C2C 1" `
    -c "echo {TIM1 CNT:}" -c "mdw 0x40012C24 1" `
    -c "echo {TIM1 CCR2 (PWM_1 / PA9 / channel 0 pulse, default 1500 = 0x5DC):}" -c "mdw 0x40012C38 1" `
    -c "echo {TIM1 CCR3 (PWM_2 / PA10 / channel 1 pulse, default 1500 = 0x5DC):}" -c "mdw 0x40012C3C 1" `
    -c "echo {GPIOA MODER (PA9 bits 19:18, PA10 bits 21:20 should be 10):}" -c "mdw 0x50000000 1" `
    -c "echo {GPIOA AFR1 (PA9 nib1 = 2, PA10 nib2 = 2 = TIM1):}" -c "mdw 0x50000024 1" `
    -c "echo {RCC APBENR2 (bit 11 = TIM1EN):}" -c "mdw 0x4002103C 1" `
    -c "resume" `
    -c "exit"
