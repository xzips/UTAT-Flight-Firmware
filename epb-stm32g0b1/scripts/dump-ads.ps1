# Snapshot ADS131 debug globals from the EPB via SWD.
# Addresses come from `arm-none-eabi-nm` against the latest build.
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
    -c "echo {init_step (should be 7 = done):}" -c "mdb 0x200000fc 1" `
    -c "echo {init_miso_idle (1 = MISO floats high through pull-up):}" -c "mdb 0x200000fd 1" `
    -c "echo {wreg_resp (CLOCK WREG ack, expect 0x4180):}" -c "mdh 0x20000102 1" `
    -c "echo {id_reg (expect 0x44XX):}" -c "mdh 0x200000f6 1" `
    -c "echo {clock_readback (expect 0x0F16 after our write):}" -c "mdh 0x200000fe 1" `
    -c "echo {status_readback (expect 0x05XX, RESET bit set):}" -c "mdh 0x20000100 1" `
    -c "echo {drdy_seen_low (1 = chip has ever pulled DRDY low):}" -c "mdb 0x20000104 1" `
    -c "echo {drdy_now (current PB7 level):}" -c "mdb 0x20000105 1" `
    -c "echo {drdy_low_count:}" -c "mdw 0x20000108 1" `
    -c "echo {miso_samples (PB4 before CS-low, after CS-low, after CS-high):}" -c "mdb 0x2000010c 3" `
    -c "echo {frame_count:}" -c "mdw 0x200000f8 1" `
    -c "echo {last_raw[0..17]:}" -c "mdb 0x200000e4 18" `
    -c "resume" `
    -c "exit"
