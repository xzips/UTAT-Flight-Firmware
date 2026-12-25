#!/usr/bin/env bash
# Build the EPB firmware inside the toolchain Docker container.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
BOARD_DIR="$(dirname "$HERE")"
BUILD_DIR="${BOARD_DIR}/build"
IMAGE="utat-rt-firmware-toolchain:latest"

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) MOUNT_DIR="$(cd "$BOARD_DIR/.." && pwd -W)" ;;
    *)                    MOUNT_DIR="$(cd "$BOARD_DIR/.." && pwd)"   ;;
esac

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    echo "Toolchain image not found. Build it:" >&2
    echo "  docker build -t $IMAGE $(cd "$BOARD_DIR/.." && pwd)/toolchain" >&2
    exit 1
fi

mkdir -p "$BUILD_DIR"

MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*' \
docker run --rm \
    -v "${MOUNT_DIR}":/workspace \
    -w /workspace/imc-stm32g0b1 \
    "$IMAGE" bash -c '
set -e
cmake -G Ninja -S firmware -B build \
      -DCMAKE_TOOLCHAIN_FILE=$(pwd)/cmake/toolchain-arm-gcc.cmake \
      -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
'
