#!/usr/bin/env bash
# FMC debug session: host OpenOCD + arm-none-eabi-gdb.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
BOARD="$(dirname "$HERE")"
ELF="${BOARD}/build/firmware.elf"
CFG="${BOARD}/openocd/fmc.cfg"

[ -f "$ELF" ] || { echo "Run scripts/build.sh first" >&2; exit 1; }
command -v openocd >/dev/null && command -v arm-none-eabi-gdb >/dev/null \
    || { echo "Need openocd and arm-none-eabi-gdb in PATH" >&2; exit 1; }

cd "$BOARD"
openocd -f "$CFG" >build/openocd.out 2>build/openocd.err &
OCD=$!
trap 'kill $OCD 2>/dev/null || true' EXIT
sleep 0.8

arm-none-eabi-gdb "$ELF" \
    -ex "target remote :3333" \
    -ex "monitor reset halt" \
    -ex "load" \
    -ex "monitor reset init"
