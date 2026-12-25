# Read live GPIO + RCC + FDCAN state from the FMC to verify the firmware
# brought the peripheral up correctly. Halts target briefly, prints, then
# resumes.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")

$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/fmc.cfg") -replace '\\', '/'

# Addresses (STM32H742 reference manual RM0433):
#   GPIOA  : 0x58020000   MODER=+0x00 OTYPER=+0x04 OSPEEDR=+0x08 PUPDR=+0x0C
#                          IDR=+0x10 ODR=+0x14 AFR[0]=+0x20 AFR[1]=+0x24
#   GPIOD  : 0x58020C00
#   RCC    : 0x58024400   AHB4ENR=+0xE0 APB1HENR=+0xEC APB1LENR=+0xE8 D2CCIP1R=+0x50
#   FDCAN1 : 0x4000A000   CCCR=+0x18 NBTP=+0x1C TEST=+0x40 PSR=+0x44
# AHB4ENR: bit 0=GPIOAEN, bit 3=GPIODEN, bit 28=BKPRAMEN; care about bits 0..7
# APB1HENR: bit 8 = FDCAN1EN
& openocd -f $ocdCfg `
    -c "init" `
    -c "reset run" `
    -c "sleep 200" `
    -c "halt" `
    -c "echo {== RCC clocks ==}" `
    -c "mdw 0x58024400 16" `
    -c "echo {== RCC->AHB4ENR (GPIOA-K) ==}" `
    -c "mdw 0x580244E0 1" `
    -c "echo {== RCC->APB1HENR (FDCAN1EN bit 8) ==}" `
    -c "mdw 0x580244EC 1" `
    -c "echo {== RCC->D2CCIP1R (FDCANSEL bits 9:8) ==}" `
    -c "mdw 0x58024450 1" `
    -c "echo {== GPIOA MODER OTYPER OSPEEDR PUPDR IDR ODR ==}" `
    -c "mdw 0x58020000 6" `
    -c "echo {== GPIOA AFR[0] AFR[1] ==}" `
    -c "mdw 0x58020020 2" `
    -c "echo {== GPIOD MODER + IDR + ODR ==}" `
    -c "mdw 0x58020C00 1" `
    -c "mdw 0x58020C10 1" `
    -c "mdw 0x58020C14 1" `
    -c "echo {== FDCAN1 CCCR NBTP PSR ==}" `
    -c "mdw 0x4000A018 1" `
    -c "mdw 0x4000A01C 1" `
    -c "mdw 0x4000A044 1" `
    -c "resume" `
    -c "exit"
