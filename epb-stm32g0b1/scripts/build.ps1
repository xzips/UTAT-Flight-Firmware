[CmdletBinding()]
param(
    # Hard-code the board ID at build time (0..7). Default -1 = use strap pins.
    # Used for benches where strap resistors aren't fitted (e.g. force EPB-B to 1).
    [int]$ForceBoardId = -1
)
$ErrorActionPreference = "Stop"
$here  = Split-Path -Parent $MyInvocation.MyCommand.Path
$board = Split-Path -Parent $here
$repo  = Split-Path -Parent $board
$image = "utat-rt-firmware-toolchain:latest"
if (-not (docker image inspect $image 2>$null)) {
    Write-Host "Toolchain image not found, building it now..."
    docker build -t $image (Join-Path $repo "toolchain")
}
if ($ForceBoardId -ge 0) {
    Write-Host "Building with board_id hard-coded to $ForceBoardId (strap pins overridden)" -ForegroundColor Yellow
}
New-Item -ItemType Directory -Force (Join-Path $board "build") | Out-Null
$env:MSYS_NO_PATHCONV = "1"
docker run --rm `
    -v "${repo}:/workspace" `
    -w /workspace/epb-stm32g0b1 `
    $image bash -c "cmake -G Ninja -S firmware -B build -DCMAKE_TOOLCHAIN_FILE=`$(pwd)/cmake/toolchain-arm-gcc.cmake -DCMAKE_BUILD_TYPE=Debug -DEPB_FORCE_BOARD_ID=$ForceBoardId && cmake --build build -j"
