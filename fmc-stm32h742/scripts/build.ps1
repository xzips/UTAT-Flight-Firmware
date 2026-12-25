# Build the FMC firmware inside the toolchain Docker container.
$ErrorActionPreference = "Stop"

$here  = Split-Path -Parent $MyInvocation.MyCommand.Path
$board = Split-Path -Parent $here
$repo  = Split-Path -Parent $board
$image = "utat-rt-firmware-toolchain:latest"

if (-not (docker image inspect $image 2>$null)) {
    Write-Host "Toolchain image not found, building it now..."
    docker build -t $image (Join-Path $repo "toolchain")
}

New-Item -ItemType Directory -Force (Join-Path $board "build") | Out-Null

$env:MSYS_NO_PATHCONV = "1"
docker run --rm `
    -v "${repo}:/workspace" `
    -w /workspace/fmc-stm32h742 `
    $image bash -c "cmake -G Ninja -S firmware -B build -DCMAKE_TOOLCHAIN_FILE=`$(pwd)/cmake/toolchain-arm-gcc.cmake -DCMAKE_BUILD_TYPE=Debug && cmake --build build -j"
