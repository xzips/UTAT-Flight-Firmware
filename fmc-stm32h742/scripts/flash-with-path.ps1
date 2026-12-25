# Thin wrapper that refreshes PATH from registry, then runs flash.ps1.
# For flashing from a fresh shell without env baggage.
$env:Path = [Environment]::GetEnvironmentVariable("Path","Machine") + ";" `
          + [Environment]::GetEnvironmentVariable("Path","User")
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
& (Join-Path $here "flash.ps1")
