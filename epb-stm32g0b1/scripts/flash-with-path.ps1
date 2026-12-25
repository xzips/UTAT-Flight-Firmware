# PATH-refresh wrapper around scripts/flash.ps1 for this board.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
& (Join-Path $here "flash.ps1")
