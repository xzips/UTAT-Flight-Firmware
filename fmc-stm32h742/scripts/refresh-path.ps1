# Re-read user + machine PATH from the registry into this PowerShell session.
# Required after install-host-tools.ps1 in any shell that was already open
# (VS Code's terminals, in particular, capture VS Code's launch-time PATH).
#
# Usage, dot-source from the current shell:
#     . .\fmc-stm32h742\scripts\refresh-path.ps1
#
# (The leading "." is important: running without it would refresh only the
#  script's child process and immediately throw it away.)
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") `
          + ";" + [Environment]::GetEnvironmentVariable("Path","User")
Write-Host "PATH refreshed. openocd : $((Get-Command openocd -ErrorAction SilentlyContinue).Source)"
Write-Host "                arm-none-eabi-gdb : $((Get-Command arm-none-eabi-gdb -ErrorAction SilentlyContinue).Source)"
