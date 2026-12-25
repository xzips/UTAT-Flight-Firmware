# Install host-side flash/debug tools on Windows.
# Downloads xpack OpenOCD directly (winget has no reliable OpenOCD package)
# and ensures the existing Arm GNU Toolchain bin dir is on PATH.
#
# Idempotent: safe to re-run.
$ErrorActionPreference = "Stop"

function Have($cmd) { [bool](Get-Command $cmd -ErrorAction SilentlyContinue) }

function Add-ToUserPath($dir) {
    if (-not (Test-Path $dir)) {
        Write-Host "[skip] $dir does not exist."
        return $false
    }
    $current = [Environment]::GetEnvironmentVariable("Path", "User")
    if ($current -split ";" -contains $dir) {
        Write-Host "[ok ] $dir is already on user PATH."
        return $true
    }
    [Environment]::SetEnvironmentVariable("Path", "$current;$dir", "User")
    $env:Path = "$env:Path;$dir"        # also for the current session
    Write-Host "[add] $dir to user PATH."
    return $true
}

# OpenOCD via xpack GitHub release
if (Have openocd) {
    Write-Host "[ok ] openocd already on PATH."
} else {
    $installRoot = Join-Path $env:LOCALAPPDATA "Programs\openocd-xpack"
    $binDir      = Join-Path $installRoot "bin"

    if (Test-Path $binDir) {
        Write-Host "[ok ] OpenOCD already extracted at $installRoot."
    } else {
        Write-Host "Fetching the latest xpack OpenOCD release..."
        $api = "https://api.github.com/repos/xpack-dev-tools/openocd-xpack/releases/latest"
        $rel = Invoke-RestMethod -Uri $api -Headers @{ "User-Agent" = "utat-rt-installer" }
        $asset = $rel.assets | Where-Object {
            $_.name -like "*win32-x64*.zip" -and $_.name -notlike "*sha*"
        } | Select-Object -First 1
        if (-not $asset) {
            throw "Could not find a win32-x64 zip asset in the latest xpack OpenOCD release."
        }
        Write-Host "Downloading $($asset.name) (~6 MB)..."
        New-Item -ItemType Directory -Force $installRoot | Out-Null
        $zip = Join-Path $env:TEMP $asset.name
        Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zip -UseBasicParsing
        Write-Host "Extracting..."
        Expand-Archive -Path $zip -DestinationPath $installRoot -Force
        Remove-Item $zip
        # xpack zips extract to a top-level dir like xpack-openocd-0.12.0-6/
        $top = Get-ChildItem $installRoot -Directory | Select-Object -First 1
        if ($top -and -not (Test-Path $binDir)) {
            Get-ChildItem $top.FullName | Move-Item -Destination $installRoot
            Remove-Item $top.FullName
        }
    }
    if (Add-ToUserPath $binDir) {
        Write-Host "OpenOCD installed at: $installRoot"
    }
}

# Arm GNU Toolchain: install via winget if missing, then ensure PATH
if (-not (Have arm-none-eabi-gdb)) {
    if (Have winget) {
        $check = winget list --id Arm.GnuArmEmbeddedToolchain 2>$null
        if (-not ($check -match "Arm")) {
            Write-Host "Installing Arm GNU Toolchain via winget..."
            winget install --silent --accept-source-agreements --accept-package-agreements `
                --id Arm.GnuArmEmbeddedToolchain
        }
    }
}

# Find the install root regardless of how it was installed.
$gccRoots = @(
    "C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi",
    "C:\Program Files\Arm GNU Toolchain arm-none-eabi"
)
$gccBin = $null
foreach ($r in $gccRoots) {
    if (Test-Path $r) {
        $latest = Get-ChildItem $r -Directory -ErrorAction SilentlyContinue |
                  Sort-Object Name -Descending | Select-Object -First 1
        if ($latest) {
            $candidate = Join-Path $latest.FullName "bin"
            if (Test-Path (Join-Path $candidate "arm-none-eabi-gdb.exe")) {
                $gccBin = $candidate
                break
            }
        }
    }
}
if ($gccBin) {
    Add-ToUserPath $gccBin | Out-Null
} else {
    Write-Host "[!! ] arm-none-eabi-gdb.exe not found under the standard install roots."
    Write-Host "       Locate it with:"
    Write-Host "         Get-ChildItem 'C:\Program Files (x86)','C:\Program Files' -Recurse -Filter arm-none-eabi-gdb.exe -ErrorAction SilentlyContinue"
    Write-Host "       and add its parent directory to your user PATH manually."
}

Write-Host ""
Write-Host "Done.  Open a NEW PowerShell window, then verify:"
Write-Host "  openocd --version"
Write-Host "  arm-none-eabi-gdb --version"

# ST-Link USB driver: Windows ships the STLink WinUSB driver since Win10 1809.
# If openocd cannot open the device, install ST-Link drivers from
# https://www.st.com/en/development-tools/stsw-link009.html
