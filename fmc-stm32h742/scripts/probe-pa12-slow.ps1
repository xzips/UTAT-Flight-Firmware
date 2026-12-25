# Sample PB13 (= CAN_TX) state every ~400 ms over a 3-second window.
# Firmware drives PB13 at 1 Hz (1 s high, 1 s low), so we should see both states.
# GPIOB base = 0x58020400.  MODER=+0x00, OTYPER=+0x04, ODR=+0x14, IDR=+0x10
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/fmc.cfg") -replace '\\', '/'

$readCmds = @()
1..8 | ForEach-Object {
    $readCmds += "halt"
    $readCmds += "echo {S$_ B.MODER B.ODR B.IDR D.ODR}"
    $readCmds += "mdw 0x58020400 1"
    $readCmds += "mdw 0x58020414 1"
    $readCmds += "mdw 0x58020410 1"
    $readCmds += "mdw 0x58020c14 1"
    $readCmds += "resume"
    $readCmds += "sleep 400"
}

$args = @("-f", $ocdCfg, "-c", "init", "-c", "reset run", "-c", "sleep 200")
foreach ($c in $readCmds) { $args += "-c"; $args += $c }
$args += "-c"; $args += "exit"

& openocd @args
