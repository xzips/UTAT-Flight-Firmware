# Rapidly sample GPIOA IDR while the EPB runs so we can statistically
# observe whether PA9 (channel 0 PWM / PWM_1) actually toggles. With
# CCR2 = 1500 at ARR = 19999, the pin should be high about 7.5 % of the time.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$ErrorActionPreference = "Continue"
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$board  = Split-Path -Parent $here
$ocdCfg = (Join-Path $board "openocd/epb.cfg") -replace '\\','/'
$preArgs = @()
if ($env:RT_PROBE_SERIAL) { $preArgs += @('-c', "adapter serial $($env:RT_PROBE_SERIAL)") }

# Build a list of 40 mdw commands to read IDR rapidly. SWD reads on G0
# are a few hundred microseconds each; over 40 samples we'll cover a
# few PWM periods.
$cmds = @('-c', 'init')
1..40 | ForEach-Object { $cmds += @('-c', 'mdw 0x50000010 1') }
$cmds += @('-c', 'exit')

& openocd @preArgs -f $ocdCfg @cmds 2>&1 |
    Where-Object { $_ -match '^0x50000010:' } |
    ForEach-Object {
        # parse "0x50000010: 00003800"
        $val = [Convert]::ToInt64(($_ -replace '^0x50000010: *(\w+).*','$1'), 16)
        $pa9  = if ($val -band 0x200)  {1} else {0}
        $pa10 = if ($val -band 0x400)  {1} else {0}
        Write-Output ("PA9={0}  PA10={1}  IDR=0x{2:X8}" -f $pa9, $pa10, $val)
    }
