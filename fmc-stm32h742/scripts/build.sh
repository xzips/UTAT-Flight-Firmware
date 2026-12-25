#!/usr/bin/env bash
# Build the FMC firmware inside the toolchain Docker container.
# Run from the repo root or from fmc-stm32h742/; both are supported.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
BOARD_DIR="$(dirname "$HERE")"            # .../fmc-stm32h742
BUILD_DIR="${BOARD_DIR}/build"
IMAGE="utat-rt-firmware-toolchain:latest"

# Resolve a path Docker can mount. On Windows/MSYS, convert /c/... to C:/...
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) MOUNT_DIR="$(cd "$BOARD_DIR/.." && pwd -W)" ;;
    *)                    MOUNT_DIR="$(cd "$BOARD_DIR/.." && pwd)"   ;;
esac

# Pre-flight
if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    echo "Toolchain image '$IMAGE' not found. Run:" >&2
    echo "  docker build -t $IMAGE $(cd "$BOARD_DIR/.." && pwd)/toolchain" >&2
    exit 1
fi

mkdir -p "$BUILD_DIR"

MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*' \
docker run --rm \
    -v "${MOUNT_DIR}":/workspace \
    -w /workspace/fmc-stm32h742 \
    "$IMAGE" bash -c '
set -e
cmake -G Ninja -S firmware -B build \
      -DCMAKE_TOOLCHAIN_FILE=$(pwd)/cmake/toolchain-arm-gcc.cmake \
      -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
'
